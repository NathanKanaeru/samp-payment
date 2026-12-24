#include "manager.hpp"
#include <chrono>
#include <ctime>
#include "providers.hpp"
#include "pay_providers.hpp"

namespace qris {

Manager::Manager(Config cfg, LogFn log) : cfg_(std::move(cfg)), log_(std::move(log)) {}
Manager::~Manager() { Stop(); }

void Manager::Log(const std::string& msg) {
    if (log_) log_("[qris] " + msg);
}

bool Manager::Start(std::string& error) {
    if (!server_.Start(cfg_,
                       [this](const WebhookRequest& req) { return HandleWebhook(req); },
                       error)) {
        return false;
    }
    running_.store(true);
    poll_thread_ = std::thread(&Manager::PollLoop, this);
    Log("webhook listening on " + cfg_.webhook_bind + ":" +
        std::to_string(server_.Port()) + cfg_.webhook_path_midtrans + " / " +
        cfg_.webhook_path_xendit + " / " + cfg_.webhook_path_paypal + " / " + cfg_.webhook_path_stripe + " / " + cfg_.webhook_path_nowpayments);
    return true;
}

void Manager::Stop() {
    if (!running_.exchange(false)) {
        server_.Stop();
        return;
    }
    server_.Stop();
    if (poll_thread_.joinable()) poll_thread_.join();
}

void Manager::PushEvent(Event ev) {
    std::lock_guard<std::mutex> lock(event_mutex_);
    events_.push(std::move(ev));
}

void Manager::PushEvents(const std::vector<Event>& evs) {
    std::lock_guard<std::mutex> lock(event_mutex_);
    for (const auto& ev : evs) events_.push(ev);
}

std::vector<Event> Manager::DrainEvents() {
    std::vector<Event> out;
    std::lock_guard<std::mutex> lock(event_mutex_);
    while (!events_.empty()) {
        out.push_back(events_.front());
        events_.pop();
    }
    return out;
}

bool Manager::SeenEvent(const std::string& event_id) {
    if (event_id.empty()) return false;
    std::lock_guard<std::mutex> lock(seen_mutex_);
    if (seen_events_.count(event_id)) return true;
    if (seen_events_.size() > 10000) seen_events_.clear();
    seen_events_.insert(event_id);
    return false;
}

void Manager::ApplyGatewayStatus(const Invoice& inv, Status status, int64_t amount,
                                 const char* source, const std::string& currency) {
    if (!currency.empty() && currency != inv.currency) {
        Log(std::string(source) + " REJECTED currency mismatch for " + inv.order_id);
        return;
    }
    std::vector<Event> evs;
    std::string reject;
    if (store_.ApplyStatus(inv.id, status, amount, evs, reject)) {
        Log(std::string(source) + " invoice " + std::to_string(inv.id) + " (" +
            inv.order_id + ") -> " + StatusName(status));
        PushEvents(evs);
    } else if (reject == "amount mismatch") {
        Log(std::string(source) + " REJECTED amount mismatch for " + inv.order_id);
    }
    // "transition ignored" = duplicate webhook / out-of-order: silent.
}

int Manager::CreateInvoice(int playerid, int64_t amount, const std::string& reference,
                           const std::string& description, int expiry_seconds,
                           Provider provider) {
    if (!ValidAmount(amount)) return 0;
    if (!cfg_.ProviderReady(provider)) return 0;
    if (expiry_seconds <= 0) expiry_seconds = cfg_.default_expiry_seconds;

    Invoice inv;
    inv.playerid = playerid;
    inv.provider = provider;
    inv.amount = amount;
    inv.reference = reference;
    inv.description = description;
    inv.order_id = MakeOrderId(cfg_.order_prefix);
    inv.created_at = static_cast<int64_t>(std::time(nullptr));
    inv.expires_at = inv.created_at + expiry_seconds;
    int id = store_.Add(inv);
    inv.id = id;

    std::thread([this, inv, expiry_seconds]() {
        CreateResult r;
        switch (inv.provider) {
            case Provider::Midtrans:
                r = inv.method == Method::Qris && inv.channel.empty()
                        ? MidtransCreate(cfg_, inv, expiry_seconds)
                        : MidtransCreateGeneric(cfg_, inv, expiry_seconds);
                break;
            case Provider::Xendit:
                r = inv.method == Method::Qris && inv.channel.empty()
                        ? XenditCreate(cfg_, inv, expiry_seconds)
                        : XenditCreateGeneric(cfg_, inv, expiry_seconds);
                break;
            case Provider::PayPal: r = PayPalCreate(cfg_, inv); break;
            case Provider::Stripe: r = StripeCreate(cfg_, inv); break;
            case Provider::NowPayments: r = NowPaymentsCreate(cfg_, inv); break;
        }
        Event ev;
        ev.type = Event::Type::Created;
        ev.invoice_id = inv.id;
        ev.playerid = inv.playerid;
        ev.amount = inv.amount;
        ev.order_id = inv.order_id;
        ev.reference = inv.reference;
        if (r.success) {
            store_.UpdateFields(inv.id, r.provider_ref, r.qr_string, r.qr_url,
                                r.expires_at);
            store_.UpdateInstruction(inv.id, r.instruction_type, r.instruction_value,
                                     r.instruction_label, r.checkout_url, r.capture_id);
            std::vector<Event> evs;
            std::string reject;
            store_.ApplyStatus(inv.id, Status::Pending, -1, evs, reject);
            ev.success = true;
            ev.qr_string = r.qr_string;
            ev.qr_url = r.qr_url;
            ev.provider = inv.provider; ev.method = inv.method;
            ev.channel = inv.channel; ev.currency = inv.currency;
            ev.instruction_type = r.instruction_type;
            ev.instruction_value = r.instruction_value;
            ev.instruction_label = r.instruction_label;
            ev.checkout_url = r.checkout_url;
            Log("invoice " + std::to_string(inv.id) + " created " + inv.order_id +
                " " + inv.currency + " " + FormatMinor(inv.amount, inv.currency) +
                " via " + ProviderName(inv.provider));
        } else {
            std::vector<Event> evs;
            std::string reject;
            store_.ApplyStatus(inv.id, Status::Failed, -1, evs, reject);
            ev.success = false;
            ev.reason = r.error;
            Log("invoice " + std::to_string(inv.id) + " create FAILED: " + r.error);
        }
        PushEvent(ev);
    }).detach();
    return id;
}

int Manager::CreatePayment(int playerid, int64_t amount_minor,
                           const std::string& currency, Provider provider,
                           Method method, const std::string& channel,
                           const std::string& reference,
                           const std::string& description, int expiry_seconds,
                           const std::string& customer_name,
                           const std::string& customer_email,
                           const std::string& customer_phone,
                           const std::string& token_id) {
    if (amount_minor <= 0 || CurrencyExponent(currency) < 0) return 0;
    if (!cfg_.ProviderReady(provider)) return 0;
    // QRIS through the generic API keeps the IDR bounds of the old API.
    if (method == Method::Qris && currency == "IDR" && !ValidAmount(amount_minor))
        return 0;
    if (expiry_seconds <= 0) expiry_seconds = cfg_.default_expiry_seconds;
    Invoice inv;
    inv.playerid = playerid;
    inv.provider = provider;
    inv.method = method;
    inv.channel = channel;
    inv.currency = currency;
    inv.amount = amount_minor;
    inv.reference = reference;
    inv.description = description;
    inv.customer_name = customer_name;
    inv.customer_email = customer_email;
    inv.customer_phone = customer_phone;
    inv.token_id = token_id;
    inv.success_url = cfg_.checkout_success_url;
    inv.cancel_url = cfg_.checkout_cancel_url;
    inv.order_id = MakeOrderId(cfg_.order_prefix);
    inv.created_at = static_cast<int64_t>(std::time(nullptr));
    inv.expires_at = inv.created_at + expiry_seconds;
    int id = store_.Add(inv);
    inv.id = id;
    // Reuse the async create path by simulating a CreateInvoice thread:
    // simplest correct route is the same lambda via a detached thread.
    std::thread([this, inv, expiry_seconds]() {
        CreateResult r;
        switch (inv.provider) {
            case Provider::Midtrans: r = MidtransCreateGeneric(cfg_, inv, expiry_seconds); break;
            case Provider::Xendit: r = XenditCreateGeneric(cfg_, inv, expiry_seconds); break;
            case Provider::PayPal: r = PayPalCreate(cfg_, inv); break;
            case Provider::Stripe: r = StripeCreate(cfg_, inv); break;
            case Provider::NowPayments: r = NowPaymentsCreate(cfg_, inv); break;
        }
        Event ev;
        ev.type = Event::Type::Created;
        ev.invoice_id = inv.id; ev.playerid = inv.playerid;
        ev.amount = inv.amount; ev.order_id = inv.order_id;
        ev.reference = inv.reference; ev.provider = inv.provider;
        ev.method = inv.method; ev.channel = inv.channel;
        ev.currency = inv.currency;
        if (r.success) {
            store_.UpdateFields(inv.id, r.provider_ref, r.qr_string, r.qr_url, r.expires_at);
            store_.UpdateInstruction(inv.id, r.instruction_type, r.instruction_value,
                                     r.instruction_label, r.checkout_url, r.capture_id);
            std::vector<Event> evs; std::string reject;
            store_.ApplyStatus(inv.id, Status::Pending, -1, evs, reject);
            ev.success = true; ev.qr_string = r.qr_string; ev.qr_url = r.qr_url;
            ev.instruction_type = r.instruction_type;
            ev.instruction_value = r.instruction_value;
            ev.instruction_label = r.instruction_label;
            ev.checkout_url = r.checkout_url;
            Log("payment " + std::to_string(inv.id) + " created " + inv.order_id + " " +
                inv.currency + " " + FormatMinor(inv.amount, inv.currency) + " via " +
                ProviderName(inv.provider));
        } else {
            std::vector<Event> evs; std::string reject;
            store_.ApplyStatus(inv.id, Status::Failed, -1, evs, reject);
            ev.success = false; ev.reason = r.error;
            Log("payment " + std::to_string(inv.id) + " create FAILED: " + r.error);
        }
        PushEvent(ev);
    }).detach();
    return id;
}

StatusResult Manager::FetchStatus(const Invoice& inv) {
    StatusResult r;
    switch (inv.provider) {
        case Provider::Midtrans: r = MidtransGetStatus(cfg_, inv.order_id); break;
        case Provider::Xendit: r = XenditGetStatus(cfg_, inv.provider_ref, inv.method == Method::HostedCheckout); break;
        case Provider::PayPal: r = PayPalGetStatus(cfg_, inv); break;
        case Provider::Stripe: r = StripeGetStatus(cfg_, inv); break;
        case Provider::NowPayments: r = NowPaymentsGetStatus(cfg_, inv); break;
    }
    // Persist gateway ids learned from polling (e.g. Stripe
    // payment_intent only exists after checkout completes) so refund
    // works on the polling path, not only via webhooks.
    if (r.success) {
        store_.SetPaymentId(inv.id, r.payment_id);
        store_.UpdateInstruction(inv.id, InstructionType::None, "", "", "",
                                 r.capture_id);
    }
    return r;
}

void Manager::MaybeCapture(const Invoice& inv) {
    if (inv.provider != Provider::PayPal) return;
    std::thread([this, inv]() {
        StatusResult out; std::string error;
        if (PayPalCapture(cfg_, inv, out, error)) {
            Invoice cur; if (store_.Get(inv.id, cur)) {
                store_.UpdateInstruction(inv.id, InstructionType::None, "", "", "",
                                         out.capture_id);
                ApplyGatewayStatus(cur, out.status, out.amount, "paypal-capture",
                                   out.currency);
            }
        } else {
            Log("paypal capture failed for " + inv.order_id + ": " + error);
        }
    }).detach();
}

bool Manager::CancelInvoice(int invoice_id) {
    Invoice inv;
    if (!store_.Get(invoice_id, inv) || inv.status != Status::Pending) return false;
    std::thread([this, inv]() {
        std::string error;
        bool ok = false;
        switch (inv.provider) {
            case Provider::Midtrans: ok = MidtransCancel(cfg_, inv.order_id, error); break;
            case Provider::Xendit: ok = XenditCancel(cfg_, inv.provider_ref, error, inv.method == Method::HostedCheckout); break;
            case Provider::Stripe: ok = StripeCancel(cfg_, inv, error); break;
            case Provider::PayPal:
            case Provider::NowPayments:
                // No cancel API: local cancel, gateway order lapses unpaid.
                ok = true; break;
        }
        if (ok) {
            ApplyGatewayStatus(inv, Status::Cancelled, -1, "cancel");
        } else {
            // Gateway may refuse (already paid/expired): reconcile by polling.
            Log("cancel failed for " + inv.order_id + ": " + error);
            CheckStatus(inv.id);
        }
    }).detach();
    return true;
}

bool Manager::CheckStatus(int invoice_id) {
    Invoice inv;
    if (!store_.Get(invoice_id, inv)) return false;
    if (IsTerminal(inv.status) || inv.status == Status::Paid) return true;
    std::thread([this, inv]() {
        StatusResult r = FetchStatus(inv);
        if (r.success) {
            store_.SetPaymentId(inv.id, r.payment_id);
            if (r.needs_capture) MaybeCapture(inv);
            else ApplyGatewayStatus(inv, r.status, r.amount, "poll", r.currency);
        }
    }).detach();
    return true;
}

bool Manager::RefundInvoice(int invoice_id, int64_t amount, const std::string& reason) {
    Invoice inv;
    if (!store_.Get(invoice_id, inv) || inv.status != Status::Paid) return false;
    if (amount < 0 || amount > inv.amount) return false;
    if (amount == 0) amount = inv.amount; // 0 = full refund (PAY_ API)
    std::thread([this, inv, amount, reason]() mutable {
        std::string error;
        bool ok = false;
        // Stripe refund needs the payment_intent, which may not have
        // been stored yet (e.g. paid detected before this build):
        // refresh it from the gateway before giving up.
        if (inv.provider == Provider::Stripe && inv.capture_id.empty()) {
            FetchStatus(inv);
            Invoice cur;
            if (store_.Get(inv.id, cur)) inv = cur;
        }
        switch (inv.provider) {
            case Provider::Midtrans:
                ok = MidtransRefund(cfg_, inv.order_id, amount, reason, error); break;
            case Provider::Xendit:
                ok = XenditRefund(cfg_, inv.payment_id, amount, reason, error); break;
            case Provider::PayPal: ok = PayPalRefund(cfg_, inv, amount, error); break;
            case Provider::Stripe: ok = StripeRefund(cfg_, inv, amount, error); break;
            case Provider::NowPayments:
                error = "nowpayments refunds are manual via dashboard"; break;
        }
        if (ok) {
            ApplyGatewayStatus(inv, Status::Refunded, -1, "refund");
        } else {
            Log("refund failed for " + inv.order_id + ": " + error);
        }
    }).detach();
    return true;
}

int Manager::HandleWebhook(const WebhookRequest& req) {
    WebhookResult r;
    Provider provider;
    if (req.path == cfg_.webhook_path_midtrans) {
        provider = Provider::Midtrans;
        r = ParseMidtransWebhook(req.body, cfg_.midtrans_server_key);
    } else if (req.path == cfg_.webhook_path_xendit) {
        provider = Provider::Xendit;
        r = ParseXenditWebhook(req.body, req.Header("x-callback-token"),
                               cfg_.xendit_callback_token);
    } else if (req.path == cfg_.webhook_path_paypal) {
        provider = Provider::PayPal;
        std::string error;
        if (!PayPalVerifyWebhook(cfg_, req, error)) {
            Log("webhook REJECTED (paypal): " + error);
            return 401;
        }
        r = ParsePayPalWebhookEvent(req.body);
        r.verified = true;
    } else if (req.path == cfg_.webhook_path_stripe) {
        provider = Provider::Stripe;
        std::string error;
        if (!VerifyStripeSignature(req.body, req.Header("stripe-signature"),
                                   cfg_.stripe_webhook_secret,
                                   static_cast<int64_t>(std::time(nullptr)), error)) {
            Log("webhook REJECTED (stripe): " + error);
            return 401;
        }
        r = ParseStripeWebhookEvent(req.body);
        r.verified = true;
    } else if (req.path == cfg_.webhook_path_nowpayments) {
        provider = Provider::NowPayments;
        if (!VerifyNowPaymentsSignature(req.body, req.Header("x-nowpayments-sig"),
                                        cfg_.nowpayments_ipn_secret)) {
            Log("webhook REJECTED (nowpayments): bad signature");
            return 401;
        }
        r = ParseNowPaymentsWebhook(req.body);
        r.verified = true;
    } else {
        return 404;
    }
    if (!r.verified) {
        Log("webhook REJECTED (" + req.path + "): " + r.error);
        return 401;
    }
    if (SeenEvent(r.event_id)) return 200; // replay: ack, no double fire
    Invoice inv;
    bool found = (!r.order_id.empty() && store_.FindByOrderId(r.order_id, inv)) ||
                 (!r.provider_ref.empty() && store_.FindByProviderRef(r.provider_ref, inv));
    if (!found) {
        Log("webhook for unknown invoice " + r.order_id + " acked, ignored");
        return 200;
    }
    if (inv.provider != provider) {
        Log("webhook provider mismatch for " + inv.order_id + " REJECTED");
        return 401;
    }
    store_.SetPaymentId(inv.id, r.payment_id);
    store_.UpdateInstruction(inv.id, InstructionType::None, "", "", "", r.capture_id);
    if (r.needs_capture) {
        MaybeCapture(inv);
    } else if (r.status != Status::None) {
        ApplyGatewayStatus(inv, r.status, r.amount, "webhook", r.currency);
    }
    return 200;
}

void Manager::PollLoop() {
    while (running_.load()) {
        for (int i = 0; i < cfg_.poll_interval_seconds * 10 && running_.load(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!running_.load()) break;
        int64_t now = static_cast<int64_t>(std::time(nullptr));
        for (const Invoice& inv : store_.PendingInvoices()) {
            if (!running_.load()) break;
            // Local expiry first: if gateway never told us, mark expired
            // after a grace period past expires_at and one final poll.
            if (inv.expires_at > 0 && now > inv.expires_at + 120) {
                StatusResult r = FetchStatus(inv);
                if (r.success && r.needs_capture) {
                    MaybeCapture(inv);
                } else if (r.success && r.status != Status::Pending) {
                    ApplyGatewayStatus(inv, r.status, r.amount, "poll", r.currency);
                } else if (r.success) {
                    ApplyGatewayStatus(inv, Status::Expired, -1, "local-expiry");
                }
                continue;
            }
            StatusResult r = FetchStatus(inv);
            if (r.success && r.needs_capture) MaybeCapture(inv);
            else if (r.success) ApplyGatewayStatus(inv, r.status, r.amount, "poll", r.currency);
        }
    }
}

} // namespace qris
