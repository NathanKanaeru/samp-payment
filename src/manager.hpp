// Invoice manager: async gateway calls on worker threads, webhook
// handling, polling fallback, event queue drained by ProcessTick.
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include "config.hpp"
#include "qris_core.hpp"
#include "webhook_server.hpp"

namespace qris {

using LogFn = std::function<void(const std::string&)>;

class Manager {
public:
    explicit Manager(Config cfg, LogFn log = nullptr);
    ~Manager();

    bool Start(std::string& error); // webhook server + polling thread
    void Stop();

    const Config& cfg() const { return cfg_; }
    InvoiceStore& store() { return store_; }

    // Returns invoice id >0, or 0 on validation/config failure.
    // Gateway call is async; result arrives as Event::Created.
    int CreateInvoice(int playerid, int64_t amount, const std::string& reference,
                      const std::string& description, int expiry_seconds,
                      Provider provider);
    bool CancelInvoice(int invoice_id);
    bool CheckStatus(int invoice_id);
    bool RefundInvoice(int invoice_id, int64_t amount, const std::string& reason);

    // Webhook entry (also directly callable from tests).
    int HandleWebhook(const WebhookRequest& req);

    // Drain pending pawn events (called from ProcessTick, main thread).
    std::vector<Event> DrainEvents();

    int WebhookPort() const { return server_.Port(); }

private:
    void PushEvent(Event ev);
    void PushEvents(const std::vector<Event>& evs);
    void ApplyGatewayStatus(const Invoice& inv, Status status, int64_t amount,
                            const char* source);
    void PollLoop();
    void Log(const std::string& msg);

    Config cfg_;
    LogFn log_;
    InvoiceStore store_;
    WebhookServer server_;
    std::mutex event_mutex_;
    std::queue<Event> events_;
    std::atomic<bool> running_{false};
    std::thread poll_thread_;
};

} // namespace qris
