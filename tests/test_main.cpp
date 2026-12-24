// samp-qris host tests: unit (crypto, status machine, idempotency,
// provider parsing vs fixtures) + integration against a local mock
// gateway (charge -> webhook -> exactly-once paid, duplicate webhook,
// bad signature, amount mismatch, polling fallback).
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "config.hpp"
#include "crypto.hpp"
#include "http_client.hpp"
#include "manager.hpp"
#include "providers.hpp"
#include "qr_matrix.hpp"
#include "qris_core.hpp"
#include <utility>
std::pair<int,int> RunPaymentTests(const std::string& fixtures);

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

// ---- tiny mock gateway ----
struct MockGateway {
    std::atomic<bool> running{false};
    std::thread thread;
    int sock = -1;
    int port = 0;
    std::atomic<int> status_calls{0};
    std::string last_charge_body;
    std::string status_response; // body for GET status

    bool Start() {
        sock = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = 0;
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (bind(sock, (sockaddr*)&addr, sizeof(addr)) != 0) return false;
        listen(sock, 8);
        sockaddr_in bound{};
        socklen_t len = sizeof(bound);
        getsockname(sock, (sockaddr*)&bound, &len);
        port = ntohs(bound.sin_port);
        running.store(true);
        thread = std::thread([this]() { Loop(); });
        return true;
    }
    void Stop() {
        running.store(false);
        shutdown(sock, SHUT_RDWR);
        close(sock);
        if (thread.joinable()) thread.join();
    }
    void Loop() {
        while (running.load()) {
            int c = accept(sock, nullptr, nullptr);
            if (c < 0) break;
            std::thread([this, c]() { Handle(c); }).detach();
        }
    }
    void Handle(int c) {
        std::string raw;
        char buf[4096];
        size_t header_end = std::string::npos;
        size_t content_length = 0;
        while (header_end == std::string::npos) {
            int n = recv(c, buf, sizeof(buf), 0);
            if (n <= 0) { close(c); return; }
            raw.append(buf, n);
            header_end = raw.find("\r\n\r\n");
        }
        std::string head = raw.substr(0, header_end);
        std::string body = raw.substr(header_end + 4);
        size_t cl = head.find("Content-Length:");
        if (cl != std::string::npos) content_length = std::stoul(head.substr(cl + 15));
        while (body.size() < content_length) {
            int n = recv(c, buf, sizeof(buf), 0);
            if (n <= 0) break;
            body.append(buf, n);
        }
        std::string response_body;
        if (head.find("POST /v2/charge") != std::string::npos) {
            last_charge_body = body;
            response_body =
                R"({"status_code":"201","transaction_id":"mock-tx-1","order_id":"x","gross_amount":"50000.00","payment_type":"qris","transaction_status":"pending","qr_string":"000201010212MOCKQR","actions":[{"name":"generate-qr-code","method":"GET","url":"https://example.invalid/qr.png"}]})";
        } else if (head.find("/status") != std::string::npos) {
            ++status_calls;
            response_body = status_response;
        } else if (head.find("POST /v3/payment_requests") != std::string::npos) {
            last_charge_body = body;
            response_body =
                R"({"payment_request_id":"pr-mock1","reference_id":"x","status":"REQUIRES_ACTION","request_amount":50000,"currency":"IDR","actions":[{"type":"PRESENT_TO_CUSTOMER","descriptor":"QR_STRING","value":"000201010212XENDITQR"}],"channel_properties":{"expires_at":"2099-01-01T00:00:00Z"}})";
        } else if (head.find("GET /v3/payment_requests/") != std::string::npos) {
            ++status_calls;
            response_body = status_response;
        } else {
            response_body = R"({"status_code":"404","status_message":"not found"})";
        }
        std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                           "Content-Length: " + std::to_string(response_body.size()) +
                           "\r\nConnection: close\r\n\r\n" + response_body;
        send(c, resp.data(), resp.size(), 0);
        close(c);
    }
};

static bool WaitForEvent(qris::Manager& mgr, qris::Event::Type type,
                         std::vector<qris::Event>& collected, int timeout_ms = 5000) {
    auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        for (auto& ev : mgr.DrainEvents()) {
            collected.push_back(ev);
            if (ev.type == type) return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

static int CountType(const std::vector<qris::Event>& evs, qris::Event::Type t) {
    int n = 0;
    for (auto& e : evs) if (e.type == t) ++n;
    return n;
}

int main(int argc, char** argv) {
    std::string fixtures = argc > 1 ? argv[1] : "tests/fixtures";

    // ---- unit: crypto known vector ----
    // SHA512("abc") FIPS 180-4 example
    CHECK(qris::Sha512Hex("abc") ==
              "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
              "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
          "sha512 known vector");
    CHECK(qris::ConstantTimeEqual("secret", "secret"), "ct-equal same");
    CHECK(!qris::ConstantTimeEqual("secret", "secrex"), "ct-equal diff");
    CHECK(!qris::ConstantTimeEqual("secret", "secret2"), "ct-equal length");
    CHECK(qris::Base64Encode("SB-Mid-server-x:") == "U0ItTWlkLXNlcnZlci14Og==",
          "base64 auth");

    // ---- unit: amount validation ----
    CHECK(!qris::ValidAmount(1499), "amount below min rejected");
    CHECK(qris::ValidAmount(1500), "amount min ok");
    CHECK(qris::ValidAmount(10000000), "amount max ok");
    CHECK(!qris::ValidAmount(10000001), "amount above max rejected");
    int64_t parsed = 0;
    CHECK(qris::ParseGrossAmount("50000.00", parsed) && parsed == 50000,
          "gross_amount parse");
    CHECK(!qris::ParseGrossAmount("50000.50", parsed), "gross_amount sen rejected");
    CHECK(!qris::ParseGrossAmount("abc", parsed), "gross_amount junk rejected");

    // ---- unit: status machine + idempotency ----
    {
        qris::InvoiceStore store;
        qris::Invoice inv;
        inv.amount = 50000;
        inv.order_id = "QRIS-test-1";
        int id = store.Add(inv);
        std::vector<qris::Event> evs;
        std::string reject;
        CHECK(store.ApplyStatus(id, qris::Status::Pending, -1, evs, reject),
              "none->pending");
        evs.clear();
        CHECK(store.ApplyStatus(id, qris::Status::Paid, 50000, evs, reject),
              "pending->paid");
        CHECK(CountType(evs, qris::Event::Type::Paid) == 1, "paid event once");
        evs.clear();
        CHECK(!store.ApplyStatus(id, qris::Status::Paid, 50000, evs, reject),
              "duplicate paid ignored");
        CHECK(evs.empty(), "duplicate paid no events");
        CHECK(!store.ApplyStatus(id, qris::Status::Expired, -1, evs, reject),
              "paid cannot go back to expired");
        CHECK(store.ApplyStatus(id, qris::Status::Refunded, -1, evs, reject),
              "paid->refunded");
        CHECK(!store.ApplyStatus(id, qris::Status::Paid, 50000, evs, reject),
              "refunded is final");
    }
    {
        qris::InvoiceStore store;
        qris::Invoice inv;
        inv.amount = 20000;
        inv.order_id = "QRIS-test-2";
        int id = store.Add(inv);
        std::vector<qris::Event> evs;
        std::string reject;
        store.ApplyStatus(id, qris::Status::Pending, -1, evs, reject);
        evs.clear();
        CHECK(!store.ApplyStatus(id, qris::Status::Paid, 19999, evs, reject) &&
                  reject == "amount mismatch",
              "amount mismatch rejected");
        qris::Invoice after;
        store.Get(id, after);
        CHECK(after.status == qris::Status::Pending,
              "amount mismatch leaves pending");
    }

    // ---- unit: provider parsing vs fixtures ----
    {
        std::string body = ReadFile(fixtures + "/midtrans_charge_ok.json");
        if (!body.empty()) {
            auto r = qris::ParseMidtransCharge(body);
            CHECK(r.success && !r.qr_string.empty() && !r.qr_url.empty(),
                  "fixture midtrans charge");
        }
        body = ReadFile(fixtures + "/midtrans_status_settlement.json");
        if (!body.empty()) {
            auto r = qris::ParseMidtransStatus(body);
            CHECK(r.success && r.status == qris::Status::Paid && r.amount > 0,
                  "fixture midtrans settlement");
        }
        body = ReadFile(fixtures + "/midtrans_webhook_settlement.json");
        if (!body.empty()) {
            auto r = qris::ParseMidtransWebhook(body, "SB-Mid-server-testkey");
            CHECK(r.verified && r.status == qris::Status::Paid,
                  "fixture midtrans webhook signature");
            auto bad = qris::ParseMidtransWebhook(body, "wrong-key");
            CHECK(!bad.verified, "fixture midtrans webhook wrong key rejected");
        }
        body = ReadFile(fixtures + "/xendit_create_ok.json");
        if (!body.empty()) {
            auto r = qris::ParseXenditCreate(body);
            CHECK(r.success && !r.qr_string.empty(), "fixture xendit create");
        }
        body = ReadFile(fixtures + "/xendit_webhook_succeeded.json");
        if (!body.empty()) {
            auto r = qris::ParseXenditWebhook(body, "test-callback-token",
                                              "test-callback-token");
            CHECK(r.verified && r.status == qris::Status::Paid,
                  "fixture xendit webhook");
            auto bad = qris::ParseXenditWebhook(body, "nope", "test-callback-token");
            CHECK(!bad.verified, "fixture xendit webhook bad token rejected");
        }
    }

    // ---- unit: QR module matrix (qr_matrix) ----
    {
        // "HELLO WORLD" is alphanumeric-mode, version 1 at ECC L.
        CHECK(qris::QrMatrixSize("HELLO WORLD") == 21,
              "qr HELLO WORLD size 21 (v1, ECC L)");

        // Example EMV QRIS payload, 217 chars, alphanumeric charset:
        // version 7 / 45 modules at ECC L.
        const std::string payload =
            "00020101021226670016COM.GO-JEK.WWW01189360091432012345670210"
            "G1234567890303UME51440014ID.CO.QRIS.WWW0215ID20200123456780303"
            "UME5204541453033605405100005802ID5914TOKO%20CONTOH%20ABC6007"
            "JAKARTA61051011062070703A016304ABCD";
        CHECK(payload.size() == 217, "qr EMV payload is 217 chars");
        int size = qris::QrMatrixSize(payload);
        CHECK(size == 45, "qr EMV payload size 45 (v7, ECC L)");

        // Whole-matrix reference hash from an independent encoder:
        // segno 1.6.6, segno.make(payload, error='l', boost_error=False,
        // micro=False).matrix (version 7, mask 4, alphanumeric mode).
        // FNV-1a 64-bit (offset basis 14695981039346656037, prime
        // 1099511628211) over the matrix in row-major order, one byte
        // per module: 1 for dark, 0 for light. Any change in segment
        // mode, ECC level/boosting, mask choice or module placement
        // changes this hash.
        uint64_t hash = 14695981039346656037ULL;
        bool rows_well_formed = true;
        for (int row = 0; row < size; ++row) {
            std::string line = qris::QrMatrixRow(payload, row);
            if (static_cast<int>(line.size()) != size) rows_well_formed = false;
            for (char c : line) {
                if (c != 'I' && c != ' ') rows_well_formed = false;
                hash ^= (c == 'I') ? 1ULL : 0ULL;
                hash *= 1099511628211ULL;
            }
        }
        CHECK(rows_well_formed, "qr rows are size-long, only 'I'/' '");
        CHECK(hash == 0xb07cff1ddc424a8dULL,
              "qr EMV matrix FNV-1a matches segno reference");

        // Finder pattern, top-left corner (plus its light separator):
        // 7 dark, then the ring, the 3x3 core, and the separator row.
        CHECK(qris::QrMatrixRow(payload, 0).substr(0, 8) == "IIIIIII ",
              "qr finder row 0");
        CHECK(qris::QrMatrixRow(payload, 1).substr(0, 8) == "I     I ",
              "qr finder row 1");
        CHECK(qris::QrMatrixRow(payload, 2).substr(0, 8) == "I III I ",
              "qr finder row 2");
        CHECK(qris::QrMatrixRow(payload, 6).substr(0, 8) == "IIIIIII ",
              "qr finder row 6");
        CHECK(qris::QrMatrixRow(payload, 7).substr(0, 8) == "        ",
              "qr finder separator row 7");
        // Top-right and bottom-left finders start/end with 7 dark too.
        CHECK(qris::QrMatrixRow(payload, 0).substr(size - 7) == "IIIIIII",
              "qr finder top-right row 0");
        CHECK(qris::QrMatrixRow(payload, size - 1).substr(0, 7) == "IIIIIII",
              "qr finder bottom-left last row");

        // Invalid input / row range.
        CHECK(qris::QrMatrixSize("") == 0, "qr empty text size 0");
        CHECK(qris::QrMatrixRow("", 0).empty(), "qr empty text row empty");
        CHECK(qris::QrMatrixRow(payload, -1).empty(), "qr negative row empty");
        CHECK(qris::QrMatrixRow(payload, size).empty(),
              "qr row == size empty");
        CHECK(qris::QrMatrixRow(payload, size + 100).empty(),
              "qr row beyond size empty");
        CHECK(qris::QrMatrixSize(std::string(5000, 'a')) == 0,
              "qr over-long text size 0");

        // 245-char payload (EMV example padded with 'X', still
        // alphanumeric): version 8 / 49 modules, so a row string is 49
        // chars - comfortably inside a 255-cell Pawn string.
        std::string payload245 = payload + std::string(245 - payload.size(), 'X');
        CHECK(payload245.size() == 245, "qr padded payload is 245 chars");
        CHECK(qris::QrMatrixSize(payload245) == 49,
              "qr 245-char payload size 49 (v8, ECC L)");
        CHECK(qris::QrMatrixRow(payload245, 0).size() == 49,
              "qr 245-char payload row length 49");
        CHECK(qris::QrMatrixRow(payload245, 48).size() == 49,
              "qr 245-char payload last row length 49");
    }

    // ---- integration: mock gateway, Midtrans flow ----
    MockGateway mock;
    CHECK(mock.Start(), "mock gateway start");
    {
        qris::Config cfg;
        cfg.midtrans_server_key = "SB-Mid-server-testkey";
        cfg.midtrans_base_url = "http://127.0.0.1:" + std::to_string(mock.port);
        cfg.webhook_port = 0;
        cfg.poll_interval_seconds = 5;
        qris::Manager mgr(cfg);
        std::string error;
        CHECK(mgr.Start(error), "manager start (webhook+poll)");
        int webhook_port = mgr.WebhookPort();
        CHECK(webhook_port > 0, "webhook port bound");

        int inv_id = mgr.CreateInvoice(7, 50000, "Budi_RP", "Donasi VIP", 900,
                                       qris::Provider::Midtrans);
        CHECK(inv_id > 0, "create invoice returns id");
        CHECK(mgr.CreateInvoice(7, 100, "x", "", 900, qris::Provider::Midtrans) == 0,
              "create invoice amount validation");
        std::vector<qris::Event> evs;
        CHECK(WaitForEvent(mgr, qris::Event::Type::Created, evs),
              "OnQRISCreated event");
        qris::Invoice inv;
        mgr.store().Get(inv_id, inv);
        CHECK(inv.status == qris::Status::Pending && !inv.qr_string.empty(),
              "invoice pending with qr_string");
        CHECK(mock.last_charge_body.find("\"payment_type\":\"qris\"") !=
                  std::string::npos,
              "charge body payment_type qris");

        auto post_webhook = [&](const std::string& body) {
            return qris::HttpRequest(
                "POST", "http://127.0.0.1:" + std::to_string(webhook_port) +
                            "/qris/midtrans",
                {{"Content-Type", "application/json"}}, body);
        };
        std::string gross = "50000.00";
        std::string sig = qris::Sha512Hex(inv.order_id + "200" + gross +
                                          "SB-Mid-server-testkey");
        std::string webhook =
            "{\"order_id\":\"" + inv.order_id +
            "\",\"status_code\":\"200\",\"gross_amount\":\"" + gross +
            "\",\"transaction_status\":\"settlement\",\"transaction_id\":\"mock-tx-1\""
            ",\"signature_key\":\"" + sig + "\"}";

        // Bad signature first: must be rejected, still pending.
        std::string bad = webhook;
        bad.replace(bad.find(sig), sig.size(), std::string(128, '0'));
        auto resp = post_webhook(bad);
        CHECK(resp.status == 401, "webhook bad signature 401");
        mgr.store().Get(inv_id, inv);
        CHECK(inv.status == qris::Status::Pending, "bad signature stays pending");

        // Amount mismatch with valid signature for that amount: rejected
        // by binding check, acked 200, no paid event.
        std::string gross2 = "49000.00";
        std::string sig2 = qris::Sha512Hex(inv.order_id + "200" + gross2 +
                                           "SB-Mid-server-testkey");
        std::string webhook2 =
            "{\"order_id\":\"" + inv.order_id +
            "\",\"status_code\":\"200\",\"gross_amount\":\"" + gross2 +
            "\",\"transaction_status\":\"settlement\",\"signature_key\":\"" + sig2 +
            "\"}";
        resp = post_webhook(webhook2);
        CHECK(resp.status == 200, "webhook amount mismatch acked");
        mgr.store().Get(inv_id, inv);
        CHECK(inv.status == qris::Status::Pending, "amount mismatch stays pending");

        // Correct webhook: paid exactly once even when delivered twice.
        resp = post_webhook(webhook);
        CHECK(resp.status == 200, "webhook settlement 200");
        resp = post_webhook(webhook);
        CHECK(resp.status == 200, "webhook duplicate 200");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        for (auto& ev : mgr.DrainEvents()) evs.push_back(ev);
        CHECK(CountType(evs, qris::Event::Type::Paid) == 1,
              "paid callback exactly once");
        mgr.store().Get(inv_id, inv);
        CHECK(inv.status == qris::Status::Paid, "invoice paid");

        // Unknown path 404.
        resp = qris::HttpRequest("POST",
            "http://127.0.0.1:" + std::to_string(webhook_port) + "/nope",
            {{"Content-Type", "application/json"}}, "{}");
        CHECK(resp.status == 404, "webhook unknown path 404");
        mgr.Stop();
    }

    // ---- integration: polling fallback detects payment ----
    {
        mock.status_response =
            R"({"status_code":"200","transaction_status":"settlement","gross_amount":"50000.00","order_id":"x"})";
        qris::Config cfg;
        cfg.midtrans_server_key = "SB-Mid-server-testkey";
        cfg.midtrans_base_url = "http://127.0.0.1:" + std::to_string(mock.port);
        cfg.webhook_port = 0;
        cfg.poll_interval_seconds = 5;
        qris::Manager mgr(cfg);
        std::string error;
        mgr.Start(error);
        int inv_id = mgr.CreateInvoice(3, 50000, "Sari", "Donasi", 900,
                                       qris::Provider::Midtrans);
        std::vector<qris::Event> evs;
        WaitForEvent(mgr, qris::Event::Type::Created, evs);
        // No webhook: manual check + poll loop must find settlement.
        mgr.CheckStatus(inv_id);
        CHECK(WaitForEvent(mgr, qris::Event::Type::Paid, evs),
              "polling fallback paid event");
        mgr.Stop();
    }

    // ---- integration: Xendit flow ----
    {
        qris::Config cfg;
        cfg.xendit_secret_key = "xnd_public_test";
        cfg.xendit_callback_token = "test-callback-token";
        cfg.xendit_base_url = "http://127.0.0.1:" + std::to_string(mock.port);
        cfg.webhook_port = 0;
        cfg.poll_interval_seconds = 5;
        qris::Manager mgr(cfg);
        std::string error;
        mgr.Start(error);
        int inv_id = mgr.CreateInvoice(9, 50000, "Andi", "Donasi", 900,
                                       qris::Provider::Xendit);
        std::vector<qris::Event> evs;
        CHECK(WaitForEvent(mgr, qris::Event::Type::Created, evs),
              "xendit OnQRISCreated");
        qris::Invoice inv;
        mgr.store().Get(inv_id, inv);
        CHECK(inv.provider_ref == "pr-mock1" && !inv.qr_string.empty(),
              "xendit invoice pending with qr");
        std::string webhook =
            "{\"event\":\"payment.capture\",\"data\":{\"payment_id\":\"py-mock1\",\"payment_request_id\":\"pr-mock1\""
            ",\"reference_id\":\"" + inv.order_id +
            "\",\"status\":\"SUCCEEDED\",\"request_amount\":50000}}";
        auto resp = qris::HttpRequest(
            "POST", "http://127.0.0.1:" + std::to_string(mgr.WebhookPort()) +
                        "/qris/xendit",
            {{"Content-Type", "application/json"},
             {"x-callback-token", "wrong"}},
            webhook);
        CHECK(resp.status == 401, "xendit webhook bad token 401");
        resp = qris::HttpRequest(
            "POST", "http://127.0.0.1:" + std::to_string(mgr.WebhookPort()) +
                        "/qris/xendit",
            {{"Content-Type", "application/json"},
             {"x-callback-token", "test-callback-token"}},
            webhook);
        CHECK(resp.status == 200, "xendit webhook ok 200");
        CHECK(WaitForEvent(mgr, qris::Event::Type::Paid, evs),
              "xendit paid event");
        mgr.Stop();
    }

    mock.Stop();
    auto pay = RunPaymentTests(fixtures);
    g_pass += pay.first; g_fail += pay.second;
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
