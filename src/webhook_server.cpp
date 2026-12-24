#include "webhook_server.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
using socklen_t = int;
static void CloseSock(int s) { closesocket(static_cast<SOCKET>(s)); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
static void CloseSock(int s) { close(s); }
#endif

namespace qris {

struct WebhookServer::Impl {
    std::mutex mutex;
    // ip -> timestamps (epoch sec) of recent requests
    std::map<std::string, std::vector<int64_t>> hits;
};

namespace {
constexpr size_t kMaxHeaderBytes = 16 * 1024;
constexpr size_t kMaxBodyBytes = 64 * 1024;
constexpr int kRateLimitPerMinute = 120;

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower((unsigned char)c));
    return s;
}
std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}
const char* StatusText(int code) {
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 429: return "Too Many Requests";
        default: return "Internal Server Error";
    }
}
} // namespace

WebhookServer::~WebhookServer() { Stop(); delete impl_; }

bool WebhookServer::RateLimited(const std::string& ip) {
    int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                      std::chrono::system_clock::now().time_since_epoch()).count();
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto& v = impl_->hits[ip];
    v.erase(std::remove_if(v.begin(), v.end(),
                           [&](int64_t t) { return now - t >= 60; }),
            v.end());
    if (static_cast<int>(v.size()) >= kRateLimitPerMinute) return true;
    v.push_back(now);
    return false;
}

bool WebhookServer::Start(const Config& cfg, WebhookHandler handler, std::string& error) {
    cfg_ = cfg;
    handler_ = std::move(handler);
    if (!impl_) impl_ = new Impl();
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    int sock = static_cast<int>(socket(AF_INET, SOCK_STREAM, 0));
    if (sock < 0) { error = "socket() failed"; return false; }
    int one = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(cfg.webhook_port));
    if (inet_pton(AF_INET, cfg.webhook_bind.c_str(), &addr.sin_addr) != 1) {
        error = "bad webhook_bind address";
        CloseSock(sock);
        return false;
    }
    if (bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        error = "bind failed on " + cfg.webhook_bind + ":" +
                std::to_string(cfg.webhook_port);
        CloseSock(sock);
        return false;
    }
    if (listen(sock, 16) != 0) {
        error = "listen failed";
        CloseSock(sock);
        return false;
    }
    // Resolve actual port (supports port 0 in tests).
    sockaddr_in bound{};
    socklen_t len = sizeof(bound);
    if (getsockname(sock, reinterpret_cast<sockaddr*>(&bound), &len) == 0)
        port_ = ntohs(bound.sin_port);
    else
        port_ = cfg.webhook_port;
    listen_sock_ = sock;
    running_.store(true);
    thread_ = std::thread(&WebhookServer::AcceptLoop, this);
    return true;
}

void WebhookServer::Stop() {
    if (!running_.exchange(false)) return;
    if (listen_sock_ >= 0) {
        // shutdown wakes accept() on both platforms.
#ifdef _WIN32
        shutdown(static_cast<SOCKET>(listen_sock_), SD_BOTH);
#else
        shutdown(listen_sock_, SHUT_RDWR);
#endif
        CloseSock(listen_sock_);
        listen_sock_ = -1;
    }
    if (thread_.joinable()) thread_.join();
}

void WebhookServer::AcceptLoop() {
    while (running_.load()) {
        sockaddr_in peer{};
        socklen_t len = sizeof(peer);
        int client = static_cast<int>(
            accept(listen_sock_, reinterpret_cast<sockaddr*>(&peer), &len));
        if (client < 0) {
            if (!running_.load()) break;
            continue;
        }
        char ip[64] = "?";
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
        // One thread per connection; webhooks are low volume and the
        // rate limiter + timeouts bound abuse.
        std::thread(&WebhookServer::HandleClient, this, client, std::string(ip))
            .detach();
    }
}

void WebhookServer::HandleClient(int sock, const std::string& peer_ip) {
    auto respond = [&](int code) {
        std::string body = code == 200 ? "{\"ok\":true}" : "{\"ok\":false}";
        std::string resp = "HTTP/1.1 " + std::to_string(code) + " " +
                           StatusText(code) +
                           "\r\nContent-Type: application/json\r\n"
                           "Content-Length: " + std::to_string(body.size()) +
                           "\r\nConnection: close\r\n\r\n" + body;
        send(sock, resp.data(), static_cast<int>(resp.size()), 0);
        CloseSock(sock);
    };
    if (RateLimited(peer_ip)) { respond(429); return; }
#ifdef _WIN32
    DWORD tv = 5000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    timeval tv{5, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
    std::string raw;
    char buf[4096];
    size_t header_end = std::string::npos;
    while (header_end == std::string::npos) {
        int n = static_cast<int>(recv(sock, buf, sizeof(buf), 0));
        if (n <= 0) { CloseSock(sock); return; }
        raw.append(buf, static_cast<size_t>(n));
        if (raw.size() > kMaxHeaderBytes) { respond(413); return; }
        header_end = raw.find("\r\n\r\n");
    }
    std::string head = raw.substr(0, header_end);
    std::string body = raw.substr(header_end + 4);

    // Request line
    size_t line_end = head.find("\r\n");
    std::string request_line = head.substr(0, line_end);
    std::string method, path;
    {
        size_t sp1 = request_line.find(' ');
        size_t sp2 = request_line.find(' ', sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos) { respond(400); return; }
        method = request_line.substr(0, sp1);
        path = request_line.substr(sp1 + 1, sp2 - sp1 - 1);
    }
    if (method != "POST") { respond(405); return; }
    size_t q = path.find('?');
    if (q != std::string::npos) path = path.substr(0, q);
    if (path != cfg_.webhook_path_midtrans && path != cfg_.webhook_path_xendit &&
        path != cfg_.webhook_path_paypal && path != cfg_.webhook_path_stripe &&
        path != cfg_.webhook_path_nowpayments) {
        respond(404);
        return;
    }
    WebhookRequest req;
    req.path = path;
    size_t content_length = 0;
    size_t pos = line_end + 2;
    while (pos < head.size()) {
        size_t eol = head.find("\r\n", pos);
        std::string line = head.substr(pos, eol == std::string::npos
                                                ? std::string::npos : eol - pos);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = Lower(Trim(line.substr(0, colon)));
            std::string value = Trim(line.substr(colon + 1));
            req.headers.push_back({name, value});
            if (name == "content-length") {
                try { content_length = std::stoul(value); } catch (...) {}
            }
        }
        if (eol == std::string::npos) break;
        pos = eol + 2;
    }
    if (content_length > kMaxBodyBytes) { respond(413); return; }
    while (body.size() < content_length) {
        int n = static_cast<int>(recv(sock, buf, sizeof(buf), 0));
        if (n <= 0) break;
        body.append(buf, static_cast<size_t>(n));
        if (body.size() > kMaxBodyBytes) { respond(413); return; }
    }
    req.body = body.substr(0, content_length);
    int code = 500;
    try { code = handler_(req); } catch (...) { code = 500; }
    respond(code);
}

} // namespace qris
