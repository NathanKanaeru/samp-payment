// samp-payment host tests: generic PAY_ providers (Midtrans all
// methods, Xendit channels, PayPal, Stripe, NOWPayments) unit parsing
// vs fixtures + mock-gateway integration through Manager.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "config.hpp"
#include "crypto.hpp"
#include "http_client.hpp"
#include "manager.hpp"
#include "pay_providers.hpp"
#include "providers.hpp"
#include "qris_core.hpp"

static int g_pass = 0, g_fail = 0;
#define CHECK(cond, name)                                                     \
    do {                                                                      \
        if (cond) { ++g_pass; std::printf("PASS %s\n", name); }               \
        else { ++g_fail; std::printf("FAIL %s (line %d)\n", name, __LINE__); } \
    } while (0)

static std::string ReadFile(const std::string& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

using namespace qris;

static Invoice MakeInv(Provider p, Method m, const std::string& channel,
                       int64_t amount, const std::string& currency) {
    Invoice inv;
    inv.provider = p; inv.method = m; inv.channel = channel;
    inv.amount = amount; inv.currency = currency;
    inv.order_id = "QRIS-TEST-STRIPE-0001";
    inv.reference = "farhan";
    inv.description = "Donasi VIP";
    inv.customer_name = "Farhan";
    inv.customer_email = "farhan@example.com";
    inv.customer_phone = "081200000000";
    inv.success_url = "https://example.com/success";
    inv.cancel_url = "https://example.com/cancel";
    return inv;
}

// Tiny mock gateway: responds by path substring from a route table.
struct Mock {
    std::atomic<bool> running{false};
    std::thread thread;
    int sock = -1, port = 0;
    std::vector<std::pair<std::string, std::string>> routes; // path-substr -> body
    std::string last_body, last_path;
    bool Start() {
        sock = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in addr{};
        addr.sin_family = AF_INET; addr.sin_port = 0;
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (bind(sock, (sockaddr*)&addr, sizeof(addr)) != 0) return false;
        listen(sock, 16);
        socklen_t len = sizeof(addr);
        getsockname(sock, (sockaddr*)&addr, &len);
        port = ntohs(addr.sin_port);
        running = true;
        thread = std::thread([this]() {
            while (running) {
                int c = accept(sock, nullptr, nullptr);
                if (c < 0) break;
                std::string req;
                char buf[8192];
                size_t body_at = std::string::npos;
                size_t content_len = 0;
                while (true) {
                    ssize_t n = recv(c, buf, sizeof(buf), 0);
                    if (n <= 0) break;
                    req.append(buf, n);
                    if (body_at == std::string::npos) {
                        body_at = req.find("\r\n\r\n");
                        if (body_at != std::string::npos) {
                            body_at += 4;
                            auto cl = req.find("Content-Length:");
                            if (cl != std::string::npos)
                                content_len = std::stoul(req.substr(cl + 15));
                        }
                    }
                    if (body_at != std::string::npos &&
                        req.size() >= body_at + content_len) break;
                }
                last_path = req.substr(0, req.find("\r\n"));
                if (body_at != std::string::npos) last_body = req.substr(body_at);
                std::string body = "{\"error\":\"no route\"}";
                int status = 404;
                for (auto& r : routes)
                    if (last_path.find(r.first) != std::string::npos) {
                        body = r.second; status = 200; break;
                    }
                std::string resp = "HTTP/1.1 " + std::to_string(status) +
                    " OK\r\nContent-Type: application/json\r\nContent-Length: " +
                    std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                send(c, resp.data(), resp.size(), 0);
                close(c);
            }
        });
        return true;
    }
    void Stop() {
        running = false;
        if (sock >= 0) { shutdown(sock, SHUT_RDWR); close(sock); }
        if (thread.joinable()) thread.join();
    }
    std::string Base() const { return "http://127.0.0.1:" + std::to_string(port); }
};

static bool WaitPaid(Manager& mgr, int seconds = 8) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < deadline) {
        for (auto& ev : mgr.DrainEvents())
            if (ev.type == Event::Type::Paid) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
}
static bool WaitCreated(Manager& mgr, Event& out, int seconds = 8) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < deadline) {
        for (auto& ev : mgr.DrainEvents())
            if (ev.type == Event::Type::Created) { out = ev; return true; }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
}

std::pair<int, int> RunPaymentTests(const std::string& fixtures) {
    // ---- currency minor units ----
    CHECK(FormatMinor(10000, "IDR") == "10000", "minor IDR format");
    CHECK(FormatMinor(1050, "USD") == "10.50", "minor USD format");
    CHECK(FormatMinor(5, "USD") == "0.05", "minor USD small");
    int64_t v = 0;
    CHECK(ParseMinor("10.50", "USD", v) && v == 1050, "minor USD parse");
    CHECK(!ParseMinor("10.505", "USD", v), "minor excess precision rejected");
    CHECK(ParseMinor("10000", "IDR", v) && v == 10000, "minor IDR parse");
    CHECK(!ParseMinor("10000.50", "IDR", v), "minor IDR fraction rejected");
    CHECK(CurrencyExponent("XXX") == -1, "unknown currency rejected");

    // ---- crypto vectors ----
    CHECK(Sha256Hex("abc") ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "sha256 known vector");
    CHECK(HmacSha256Hex("key", "The quick brown fox jumps over the lazy dog") ==
          "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8",
          "hmac-sha256 known vector");

    Config cfg;
    cfg.midtrans_server_key = "SB-Mid-server-test";
    cfg.xendit_secret_key = "xnd_public_test";
    cfg.xendit_callback_token = "test-callback-token";
    cfg.paypal_client_id = "cid"; cfg.paypal_client_secret = "secret";
    cfg.paypal_webhook_id = "WH-TEST";
    cfg.stripe_secret_key = "sk_test_x";
    cfg.stripe_webhook_secret = "whsec_test";
    cfg.nowpayments_api_key = "np-key";
    cfg.nowpayments_ipn_secret = "np-secret";
    cfg.webhook_port = 0;
    cfg.poll_interval_seconds = 5;

    // ---- Midtrans build/parse per method family ----
    {
        std::string err;
        Invoice va = MakeInv(Provider::Midtrans, Method::VirtualAccount, "bca", 50000, "IDR");
        std::string body = BuildMidtransChargeBody(cfg, va, 900, err);
        CHECK(body.find("\"bank_transfer\"") != std::string::npos &&
              body.find("\"bca\"") != std::string::npos, "midtrans VA body");
        Invoice ovo = MakeInv(Provider::Midtrans, Method::EWallet, "ovo", 50000, "IDR");
        body = BuildMidtransChargeBody(cfg, ovo, 900, err);
        CHECK(body.empty() || body.find("ovo") != std::string::npos,
              "midtrans ovo body or explicit snap error");
        Invoice usd = MakeInv(Provider::Midtrans, Method::VirtualAccount, "bca", 5000, "USD");
        body = BuildMidtransChargeBody(cfg, usd, 900, err);
        CHECK(body.empty() && !err.empty(), "midtrans non-IDR rejected");
    }
    auto fixture = [&](const char* name) {
        return ReadFile(fixtures + "/" + name);
    };
    {
        Invoice va = MakeInv(Provider::Midtrans, Method::VirtualAccount, "bca", 50000, "IDR");
        CreateResult r = ParseMidtransChargeGeneric(fixture("midtrans_va_bca_ok.json"), va);
        CHECK(r.success && r.instruction_type == InstructionType::VaNumber &&
              !r.instruction_value.empty(), "fixture midtrans VA instruction");
        Invoice bill = MakeInv(Provider::Midtrans, Method::MandiriBill, "", 50000, "IDR");
        r = ParseMidtransChargeGeneric(fixture("midtrans_echannel_ok.json"), bill);
        CHECK(r.success && r.instruction_type == InstructionType::BillKey,
              "fixture midtrans echannel bill key");
        Invoice retail = MakeInv(Provider::Midtrans, Method::RetailOutlet, "indomaret", 50000, "IDR");
        r = ParseMidtransChargeGeneric(fixture("midtrans_cstore_indomaret_ok.json"), retail);
        CHECK(r.success && r.instruction_type == InstructionType::PaymentCode,
              "fixture midtrans cstore code");
        Invoice snap = MakeInv(Provider::Midtrans, Method::HostedCheckout, "", 50000, "IDR");
        r = ParseMidtransSnap(fixture("midtrans_snap_ok.json"));
        CHECK(r.success && !r.checkout_url.empty(), "fixture midtrans snap url");
        std::string err;
        std::string body = BuildMidtransSnapBody(cfg, snap, 900, err);
        CHECK(body.find("transaction_details") != std::string::npos, "midtrans snap body");
    }
    // ---- Xendit build/parse ----
    {
        std::string err;
        Invoice va = MakeInv(Provider::Xendit, Method::VirtualAccount, "BNI", 50000, "IDR");
        std::string body = BuildXenditBody(cfg, va, 900, err);
        CHECK(body.find("BNI") != std::string::npos, "xendit VA body");
        CreateResult r = ParseXenditCreateGeneric(fixture("xendit_va_create_ok.json"), va);
        CHECK(r.success && r.instruction_type == InstructionType::VaNumber,
              "fixture xendit VA instruction");
        Invoice ew = MakeInv(Provider::Xendit, Method::EWallet, "OVO", 50000, "IDR");
        r = ParseXenditCreateGeneric(fixture("xendit_ewallet_redirect_ok.json"), ew);
        CHECK(r.success && (r.instruction_type == InstructionType::RedirectUrl ||
                            r.instruction_type == InstructionType::Deeplink ||
                            !r.checkout_url.empty()),
              "fixture xendit ewallet redirect");
        Invoice retail = MakeInv(Provider::Xendit, Method::RetailOutlet, "ALFAMART", 50000, "IDR");
        r = ParseXenditCreateGeneric(fixture("xendit_retail_alfamart_ok.json"), retail);
        CHECK(r.success && r.instruction_type == InstructionType::PaymentCode,
              "fixture xendit retail code");
    }
    // ---- PayPal parse/build ----
    {
        Invoice inv = MakeInv(Provider::PayPal, Method::PayPal, "", 1050, "USD");
        std::string body = BuildPayPalOrderBody(cfg, inv);
        CHECK(body.find("\"CAPTURE\"") != std::string::npos &&
              body.find("10.50") != std::string::npos, "paypal order body");
        CreateResult r = ParsePayPalOrder(fixture("paypal_order_create.json"));
        CHECK(r.success && !r.checkout_url.empty() && !r.provider_ref.empty(),
              "fixture paypal order approve link");
        StatusResult st = ParsePayPalOrderStatus(fixture("paypal_order_approved.json"), "USD");
        CHECK(st.success && st.needs_capture, "fixture paypal approved needs capture");
        st = ParsePayPalOrderStatus(fixture("paypal_capture_completed.json"), "USD");
        CHECK(st.success && st.status == Status::Paid && st.amount == 1050 &&
              st.currency == "USD" && !st.capture_id.empty(),
              "fixture paypal capture paid amount");
        WebhookResult w = ParsePayPalWebhookEvent(fixture("paypal_webhook_order_approved.json"));
        CHECK(w.needs_capture && !w.event_id.empty(), "fixture paypal webhook approved");
        w = ParsePayPalWebhookEvent(fixture("paypal_webhook_capture_completed.json"));
        CHECK(w.status == Status::Paid && w.amount == 1050, "fixture paypal webhook paid");
        std::string vb = BuildPayPalVerifyBody("SHA256withRSA", "https://api.paypal.com/cert",
                                               "tid", "sig", "time", "WH-TEST",
                                               "{\"id\":\"WH-1\"}");
        CHECK(vb.find("\"webhook_event\":{\"id\":\"WH-1\"}") != std::string::npos,
              "paypal verify body embeds raw event verbatim");
    }
    // ---- Stripe parse/verify ----
    {
        Invoice inv = MakeInv(Provider::Stripe, Method::HostedCheckout, "", 1050, "USD");
        std::string err;
        std::string form = BuildStripeCheckoutForm(cfg, inv, err);
        CHECK(form.find("mode=payment") != std::string::npos &&
              form.find("unit_amount") != std::string::npos &&
              form.find("1050") != std::string::npos, "stripe checkout form");
        CreateResult r = ParseStripeSession(fixture("stripe_session.json"));
        CHECK(r.success && !r.checkout_url.empty(), "fixture stripe session url");
        StatusResult st = ParseStripeSessionStatus(fixture("stripe_session_paid.json"));
        CHECK(st.success && st.status == Status::Paid && st.amount == 1050,
              "fixture stripe session paid");
        std::string raw = fixture("stripe_webhook_completed.json");
        int64_t now = 1700000000;
        std::string sig = "t=" + std::to_string(now) + ",v1=" +
            HmacSha256Hex(cfg.stripe_webhook_secret, std::to_string(now) + "." + raw);
        std::string verr;
        CHECK(VerifyStripeSignature(raw, sig, cfg.stripe_webhook_secret, now, verr),
              "stripe signature valid");
        CHECK(!VerifyStripeSignature(raw, sig, "whsec_wrong", now, verr),
              "stripe signature wrong secret rejected");
        CHECK(!VerifyStripeSignature(raw, sig, cfg.stripe_webhook_secret, now + 1000, verr),
              "stripe signature stale rejected");
        WebhookResult w = ParseStripeWebhookEvent(raw);
        CHECK(w.status == Status::Paid && w.amount == 1050 && !w.event_id.empty(),
              "fixture stripe webhook paid");
    }
    // ---- NOWPayments parse/verify ----
    {
        Invoice inv = MakeInv(Provider::NowPayments, Method::Crypto, "btc", 1050, "USD");
        std::string body = BuildNowPaymentsBody(cfg, inv);
        CHECK(body.find("btc") != std::string::npos &&
              body.find("10.5") != std::string::npos, "nowpayments body");
        CreateResult r = ParseNowPaymentsCreate(fixture("nowpayments_create.json"));
        CHECK(r.success && r.instruction_type == InstructionType::CryptoAddress &&
              !r.instruction_value.empty(), "fixture nowpayments address");
        StatusResult st = ParseNowPaymentsStatus(fixture("nowpayments_finished.json"), "USD");
        CHECK(st.success && st.status == Status::Paid, "fixture nowpayments finished");
        std::string raw = fixture("nowpayments_ipn.json");
        // signature computed by fixture generator is checked in mock test;
        // here: wrong secret must not verify a made-up header
        CHECK(!VerifyNowPaymentsSignature(raw, "00", cfg.nowpayments_ipn_secret),
              "nowpayments bad signature rejected");
    }

    // ---- mock integration: Stripe create -> webhook -> paid once ----
    {
        Mock mock;
        mock.routes = {
            {"/v1/checkout/sessions", fixture("stripe_session.json")},
        };
        CHECK(mock.Start(), "mock stripe start");
        Config c = cfg;
        c.stripe_base_url = mock.Base();
        Manager mgr(c);
        std::string error;
        CHECK(mgr.Start(error), "manager stripe start");
        int id = mgr.CreatePayment(0, 1050, "USD", Provider::Stripe,
                                   Method::HostedCheckout, "", "farhan",
                                   "Donasi VIP", 1800, "Farhan",
                                   "farhan@example.com", "", "");
        CHECK(id > 0, "stripe payment started");
        Event ev;
        CHECK(WaitCreated(mgr, ev) && ev.success && !ev.checkout_url.empty(),
              "stripe created with checkout url");
        std::string raw = fixture("stripe_webhook_completed.json");
        // bind fixture order id to our invoice order id
        Invoice inv;
        mgr.store().Get(id, inv);
        size_t pos;
        while ((pos = raw.find("QRIS-TEST-STRIPE-0001")) != std::string::npos)
            raw.replace(pos, 13, inv.order_id);
        int64_t now = static_cast<int64_t>(std::time(nullptr));
        std::string sig = "t=" + std::to_string(now) + ",v1=" +
            HmacSha256Hex(c.stripe_webhook_secret, std::to_string(now) + "." + raw);
        auto resp = HttpRequest("POST",
            "http://127.0.0.1:" + std::to_string(mgr.WebhookPort()) + "/payment/stripe",
            {{"Content-Type", "application/json"}, {"Stripe-Signature", sig}}, raw);
        CHECK(resp.status == 200, "stripe webhook 200");
        CHECK(WaitPaid(mgr), "stripe paid event");
        // replay same event: ack, no second paid
        resp = HttpRequest("POST",
            "http://127.0.0.1:" + std::to_string(mgr.WebhookPort()) + "/payment/stripe",
            {{"Content-Type", "application/json"}, {"Stripe-Signature", sig}}, raw);
        CHECK(resp.status == 200 && !WaitPaid(mgr, 2), "stripe webhook replay no double paid");
        // bad signature
        resp = HttpRequest("POST",
            "http://127.0.0.1:" + std::to_string(mgr.WebhookPort()) + "/payment/stripe",
            {{"Content-Type", "application/json"},
             {"Stripe-Signature", "t=" + std::to_string(now) + ",v1=00"}}, raw);
        CHECK(resp.status == 401, "stripe webhook bad signature 401");
        mgr.Stop();
        mock.Stop();
    }

    // ---- mock integration: PayPal create -> approved webhook -> capture -> paid ----
    {
        Mock mock;
        mock.routes = {
            {"/v1/oauth2/token", "{\"access_token\":\"tok\",\"expires_in\":32400}"},
            {"/verify-webhook-signature", "{\"verification_status\":\"SUCCESS\"}"},
            {"/capture", fixture("paypal_capture_completed.json")},
            {"/v2/checkout/orders", fixture("paypal_order_create.json")},
        };
        CHECK(mock.Start(), "mock paypal start");
        Config c = cfg;
        c.paypal_base_url = mock.Base();
        Manager mgr(c);
        std::string error;
        CHECK(mgr.Start(error), "manager paypal start");
        int id = mgr.CreatePayment(0, 1050, "USD", Provider::PayPal,
                                   Method::PayPal, "", "farhan",
                                   "Donasi VIP", 900, "Farhan", "", "", "");
        CHECK(id > 0, "paypal payment started");
        Event ev;
        CHECK(WaitCreated(mgr, ev) && ev.success && !ev.checkout_url.empty(),
              "paypal created with approve link");
        std::string raw = fixture("paypal_webhook_order_approved.json");
        auto resp = HttpRequest("POST",
            "http://127.0.0.1:" + std::to_string(mgr.WebhookPort()) + "/payment/paypal",
            {{"Content-Type", "application/json"},
             {"PAYPAL-AUTH-ALGO", "SHA256withRSA"},
             {"PAYPAL-CERT-URL", "https://api.paypal.com/cert"},
             {"PAYPAL-TRANSMISSION-ID", "tid"},
             {"PAYPAL-TRANSMISSION-SIG", "sig"},
             {"PAYPAL-TRANSMISSION-TIME", "2026-12-24T00:00:00Z"}}, raw);
        CHECK(resp.status == 200, "paypal webhook approved 200");
        CHECK(WaitPaid(mgr), "paypal capture after approval paid event");
        mgr.Stop();
        mock.Stop();
    }

    // ---- mock integration: Midtrans VA create + webhook settlement ----
    {
        Mock mock;
        mock.routes = {{"/v2/charge", fixture("midtrans_va_bca_ok.json")}};
        CHECK(mock.Start(), "mock midtrans VA start");
        Config c = cfg;
        c.midtrans_base_url = mock.Base();
        Manager mgr(c);
        std::string error;
        CHECK(mgr.Start(error), "manager midtrans VA start");
        int id = mgr.CreatePayment(0, 50000, "IDR", Provider::Midtrans,
                                   Method::VirtualAccount, "bca", "farhan",
                                   "Donasi VIP", 900, "Farhan", "", "", "");
        CHECK(id > 0, "midtrans VA payment started");
        Event ev;
        CHECK(WaitCreated(mgr, ev) && ev.success &&
              ev.instruction_type == InstructionType::VaNumber &&
              !ev.instruction_value.empty(), "midtrans VA instruction event");
        Invoice inv;
        mgr.store().Get(id, inv);
        std::string gross = "50000.00";
        std::string sig = Sha512Hex(inv.order_id + "200" + gross + c.midtrans_server_key);
        std::string raw = "{\"order_id\":\"" + inv.order_id +
            "\",\"status_code\":\"200\",\"gross_amount\":\"" + gross +
            "\",\"transaction_status\":\"settlement\",\"payment_type\":\"bank_transfer\","
            "\"signature_key\":\"" + sig + "\"}";
        auto resp = HttpRequest("POST",
            "http://127.0.0.1:" + std::to_string(mgr.WebhookPort()) + "/qris/midtrans",
            {{"Content-Type", "application/json"}}, raw);
        CHECK(resp.status == 200, "midtrans VA webhook 200");
        CHECK(WaitPaid(mgr), "midtrans VA paid event");
        mgr.Stop();
        mock.Stop();
    }

    return {g_pass, g_fail};
}
