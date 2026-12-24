#include "manager.hpp"
#include <chrono>
#include <ctime>
#include "providers.hpp"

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
        cfg_.webhook_path_xendit);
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

void Manager::ApplyGatewayStatus(const Invoice& inv, Status status, int64_t amount,
                                 const char* source) {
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
        CreateResult r = inv.provider == Provider::Midtrans
                             ? MidtransCreate(cfg_, inv, expiry_seconds)
                             : XenditCreate(cfg_, inv, expiry_seconds);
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
            std::vector<Event> evs;
            std::string reject;
            store_.ApplyStatus(inv.id, Status::Pending, -1, evs, reject);
            ev.success = true;
            ev.qr_string = r.qr_string;
            ev.qr_url = r.qr_url;
            Log("invoice " + std::to_string(inv.id) + " created " + inv.order_id +
                " Rp" + std::to_string(inv.amount));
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

bool Manager::CancelInvoice(int invoice_id) {
    Invoice inv;
    if (!store_.Get(invoice_id, inv) || inv.status != Status::Pending) return false;
    std::thread([this, inv]() {
        std::string error;
        bool ok = inv.provider == Provider::Midtrans
                      ? MidtransCancel(cfg_, inv.order_id, error)
                      : XenditCancel(cfg_, inv.provider_ref, error);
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
        StatusResult r = inv.provider == Provider::Midtrans
                             ? MidtransGetStatus(cfg_, inv.order_id)
                             : XenditGetStatus(cfg_, inv.provider_ref);
        if (r.success) {
            store_.SetPaymentId(inv.id, r.payment_id);
            ApplyGatewayStatus(inv, r.status, r.amount, "poll");
        }
    }).detach();
    return true;
}

bool Manager::RefundInvoice(int invoice_id, int64_t amount, const std::string& reason) {
    Invoice inv;
    if (!store_.Get(invoice_id, inv) || inv.status != Status::Paid) return false;
    if (amount <= 0 || amount > inv.amount) return false;
    std::thread([this, inv, amount, reason]() {
        std::string error;
        bool ok = inv.provider == Provider::Midtrans
                      ? MidtransRefund(cfg_, inv.order_id, amount, reason, error)
                      : XenditRefund(cfg_, inv.payment_id, amount, reason, error);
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
    } else {
        return 404;
    }
    if (!r.verified) {
        Log("webhook REJECTED (" + req.path + "): " + r.error);
        return 401;
    }
    Invoice inv;
    bool found = (!r.order_id.empty() && store_.FindByOrderId(r.order_id, inv)) ||
                 (!r.provider_ref.empty() && store_.FindByProviderRef(r.provider_ref, inv));
    if (!found) {
        // Verified but unknown (e.g. created before restart): ack so the
        // gateway stops retrying, but never fire callbacks for it.
        Log("webhook for unknown invoice " + r.order_id + " acked, ignored");
        return 200;
    }
    if (inv.provider != provider) {
        Log("webhook provider mismatch for " + inv.order_id + " REJECTED");
        return 401;
    }
    store_.SetPaymentId(inv.id, r.payment_id);
    ApplyGatewayStatus(inv, r.status, r.amount, "webhook");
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
                StatusResult r = inv.provider == Provider::Midtrans
                                     ? MidtransGetStatus(cfg_, inv.order_id)
                                     : XenditGetStatus(cfg_, inv.provider_ref);
                if (r.success && r.status != Status::Pending) {
                    ApplyGatewayStatus(inv, r.status, r.amount, "poll");
                } else if (r.success) {
                    ApplyGatewayStatus(inv, Status::Expired, -1, "local-expiry");
                }
                continue;
            }
            StatusResult r = inv.provider == Provider::Midtrans
                                 ? MidtransGetStatus(cfg_, inv.order_id)
                                 : XenditGetStatus(cfg_, inv.provider_ref);
            if (r.success) ApplyGatewayStatus(inv, r.status, r.amount, "poll");
        }
    }
}

} // namespace qris
