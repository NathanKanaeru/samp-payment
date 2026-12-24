// Minimal synchronous HTTP(S) client for gateway APIs.
// Linux: OpenSSL. Windows: WinHTTP. Plain http:// supported for local
// mock-gateway tests; production gateway URLs are always https.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace qris {

struct HttpResponse {
    int status = 0;          // 0 = transport failure
    std::string body;
    std::string error;
    bool ok() const { return status >= 200 && status < 300; }
};

using Headers = std::vector<std::pair<std::string, std::string>>;

// method: "GET"/"POST"/"PATCH". timeout_seconds applies to connect+IO.
HttpResponse HttpRequest(const std::string& method, const std::string& url,
                         const Headers& headers, const std::string& body,
                         int timeout_seconds = 15);

} // namespace qris
