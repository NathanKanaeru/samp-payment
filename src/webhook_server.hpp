// Embedded webhook HTTP server. Plain HTTP by design: terminate HTTPS
// in a reverse proxy (nginx/Caddy) in front of it, as documented.
// Defenses: bind 127.0.0.1 by default, body size cap, header cap,
// per-IP rate limit, read timeout, only configured paths accepted.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "config.hpp"

namespace qris {

struct WebhookRequest {
    std::string path;
    std::vector<std::pair<std::string, std::string>> headers; // lowercased names
    std::string body;
    std::string Header(const std::string& name) const {
        for (auto& h : headers) if (h.first == name) return h.second;
        return "";
    }
};

// Return HTTP status to send back (200 ack, 400/401 reject).
using WebhookHandler = std::function<int(const WebhookRequest&)>;

class WebhookServer {
public:
    ~WebhookServer();
    bool Start(const Config& cfg, WebhookHandler handler, std::string& error);
    void Stop();
    bool Running() const { return running_.load(); }
    int Port() const { return port_; }

private:
    void AcceptLoop();
    void HandleClient(int sock, const std::string& peer_ip);
    bool RateLimited(const std::string& ip);

    Config cfg_;
    WebhookHandler handler_;
    std::atomic<bool> running_{false};
    std::thread thread_;
    int listen_sock_ = -1;
    int port_ = 0;
    // rate limit state guarded by its own mutex in .cpp
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace qris
