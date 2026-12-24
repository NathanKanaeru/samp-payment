#include "http_client.hpp"
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#endif

namespace qris {
namespace {

struct Url {
    bool https = false;
    std::string host;
    int port = 0;
    std::string path = "/";
};

bool ParseUrl(const std::string& url, Url& u) {
    size_t pos;
    if (url.rfind("https://", 0) == 0) { u.https = true; pos = 8; u.port = 443; }
    else if (url.rfind("http://", 0) == 0) { u.https = false; pos = 7; u.port = 80; }
    else return false;
    size_t slash = url.find('/', pos);
    std::string authority = url.substr(pos, slash == std::string::npos
                                                ? std::string::npos : slash - pos);
    if (slash != std::string::npos) u.path = url.substr(slash);
    size_t colon = authority.rfind(':');
    if (colon != std::string::npos) {
        u.host = authority.substr(0, colon);
        try { u.port = std::stoi(authority.substr(colon + 1)); } catch (...) { return false; }
    } else {
        u.host = authority;
    }
    return !u.host.empty();
}

#ifdef _WIN32
std::wstring Widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
#endif

} // namespace

HttpResponse HttpRequest(const std::string& method, const std::string& url,
                         const Headers& headers, const std::string& body,
                         int timeout_seconds) {
    HttpResponse resp;
    Url u;
    if (!ParseUrl(url, u)) { resp.error = "bad url"; return resp; }

#ifdef _WIN32
    HINTERNET session = WinHttpOpen(L"samp-qris/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { resp.error = "WinHttpOpen failed"; return resp; }
    DWORD ms = static_cast<DWORD>(timeout_seconds * 1000);
    WinHttpSetTimeouts(session, ms, ms, ms, ms);
    HINTERNET conn = WinHttpConnect(session, Widen(u.host).c_str(),
                                    static_cast<INTERNET_PORT>(u.port), 0);
    if (!conn) { resp.error = "WinHttpConnect failed"; WinHttpCloseHandle(session); return resp; }
    DWORD flags = u.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(conn, Widen(method).c_str(), Widen(u.path).c_str(),
                                       nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) {
        resp.error = "WinHttpOpenRequest failed";
        WinHttpCloseHandle(conn); WinHttpCloseHandle(session);
        return resp;
    }
    std::wstring hdr;
    for (auto& h : headers) hdr += Widen(h.first + ": " + h.second + "\r\n");
    BOOL sent = WinHttpSendRequest(
        req, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(),
        hdr.empty() ? 0 : static_cast<DWORD>(-1),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
    if (!sent || !WinHttpReceiveResponse(req, nullptr)) {
        resp.error = "WinHTTP send/receive failed";
    } else {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        resp.status = static_cast<int>(status);
        char buf[8192];
        DWORD read = 0;
        while (WinHttpReadData(req, buf, sizeof(buf), &read) && read > 0) {
            resp.body.append(buf, read);
            if (resp.body.size() > (1u << 20)) break; // 1 MiB cap
        }
    }
    WinHttpCloseHandle(req); WinHttpCloseHandle(conn); WinHttpCloseHandle(session);
    return resp;
#else
    // Resolve + connect (IPv4; gateway APIs publish A records).
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    std::string port_str = std::to_string(u.port);
    if (getaddrinfo(u.host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        resp.error = "dns failed";
        return resp;
    }
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    timeval tv{timeout_seconds, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (sock < 0 || connect(sock, res->ai_addr, res->ai_addrlen) != 0) {
        resp.error = "connect failed";
        if (sock >= 0) close(sock);
        freeaddrinfo(res);
        return resp;
    }
    freeaddrinfo(res);

    SSL_CTX* ctx = nullptr;
    SSL* ssl = nullptr;
    if (u.https) {
        ctx = SSL_CTX_new(TLS_client_method());
        if (!ctx) { resp.error = "ssl ctx failed"; close(sock); return resp; }
        SSL_CTX_set_default_verify_paths(ctx);
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
        ssl = SSL_new(ctx);
        SSL_set_fd(ssl, sock);
        SSL_set_tlsext_host_name(ssl, u.host.c_str()); // SNI
        if (SSL_connect(ssl) != 1) {
            resp.error = "tls handshake failed";
            SSL_free(ssl); SSL_CTX_free(ctx); close(sock);
            return resp;
        }
    }
    auto write_all = [&](const std::string& data) -> bool {
        size_t off = 0;
        while (off < data.size()) {
            int n = ssl ? SSL_write(ssl, data.data() + off, (int)(data.size() - off))
                        : (int)send(sock, data.data() + off, data.size() - off, 0);
            if (n <= 0) return false;
            off += static_cast<size_t>(n);
        }
        return true;
    };

    std::string req = method + " " + u.path + " HTTP/1.1\r\n";
    req += "Host: " + u.host + "\r\n";
    req += "User-Agent: samp-qris/0.1\r\n";
    req += "Accept: application/json\r\n";
    req += "Connection: close\r\n";
    for (auto& h : headers) req += h.first + ": " + h.second + "\r\n";
    if (!body.empty() || method == "POST" || method == "PATCH")
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    req += "\r\n" + body;

    std::string raw;
    if (write_all(req)) {
        char buf[8192];
        for (;;) {
            int n = ssl ? SSL_read(ssl, buf, sizeof(buf))
                        : (int)recv(sock, buf, sizeof(buf), 0);
            if (n <= 0) break;
            raw.append(buf, static_cast<size_t>(n));
            if (raw.size() > (2u << 20)) break;
        }
    } else {
        resp.error = "send failed";
    }
    if (ssl) { SSL_shutdown(ssl); SSL_free(ssl); }
    if (ctx) SSL_CTX_free(ctx);
    close(sock);
    if (raw.empty()) {
        if (resp.error.empty()) resp.error = "empty response";
        return resp;
    }
    // Status line
    if (raw.rfind("HTTP/", 0) != 0) { resp.error = "bad http response"; return resp; }
    size_t sp = raw.find(' ');
    if (sp != std::string::npos) {
        try { resp.status = std::stoi(raw.substr(sp + 1, 3)); } catch (...) {}
    }
    size_t hdr_end = raw.find("\r\n\r\n");
    std::string resp_headers = hdr_end == std::string::npos ? "" : raw.substr(0, hdr_end);
    std::string resp_body = hdr_end == std::string::npos ? "" : raw.substr(hdr_end + 4);
    // Chunked transfer decoding
    std::string lower = resp_headers;
    for (char& ch : lower) ch = static_cast<char>(tolower((unsigned char)ch));
    if (lower.find("transfer-encoding: chunked") != std::string::npos) {
        std::string decoded;
        size_t pos = 0;
        while (pos < resp_body.size()) {
            size_t eol = resp_body.find("\r\n", pos);
            if (eol == std::string::npos) break;
            long chunk = 0;
            try { chunk = std::stol(resp_body.substr(pos, eol - pos), nullptr, 16); }
            catch (...) { break; }
            if (chunk <= 0) break;
            decoded.append(resp_body, eol + 2, static_cast<size_t>(chunk));
            pos = eol + 2 + static_cast<size_t>(chunk) + 2;
        }
        resp_body = decoded;
    }
    resp.body = resp_body;
    return resp;
#endif
}

} // namespace qris
