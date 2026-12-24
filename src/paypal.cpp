// PayPal Orders API v2 adapter (samp-payment).
// Pure parse/build functions are host-testable against docs fixtures;
// network functions block and must run on worker threads.
// Docs: https://developer.paypal.com/docs/api/orders/v2/
//       https://developer.paypal.com/docs/api/webhooks/v1/
#include "webhook_server.hpp" // WebhookRequest (pay_providers.hpp needs it)
#include "pay_providers.hpp"
#include <chrono>
#include <mutex>
#include "http_client.hpp"
#include "json.hpp"

using nlohmann::json;
// nlohmann/json 3.5 (vendored) has no contains()
static bool Has(const json& j, const char* k) {
    return j.is_object() && j.find(k) != j.end();
}

namespace qris {
namespace {

std::string JsonStr(const json& j, const char* key) {
    if (!j.is_object()) return "";
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

// PayPal error shape: {name, message, details:[{issue, description}]}
// OAuth error shape:  {error, error_description}
std::string ErrorFromBody(const std::string& body, int http_status) {
    try {
        json j = json::parse(body);
        std::string msg = JsonStr(j, "message");
        std::string name = JsonStr(j, "name");
        std::string detail;
        if (Has(j, "details") && j["details"].is_array() &&
            !j["details"].empty()) {
            const json& d = j["details"][0];
            detail = JsonStr(d, "issue");
            std::string desc = JsonStr(d, "description");
            if (!desc.empty()) detail += (detail.empty() ? "" : ": ") + desc;
        }
        if (msg.empty()) msg = JsonStr(j, "error_description");
        if (name.empty()) name = JsonStr(j, "error");
        std::string out = name;
        if (!msg.empty()) out += (out.empty() ? "" : ": ") + msg;
        if (!detail.empty()) out += (out.empty() ? "" : " (") + detail +
                                     (out.empty() ? "" : ")");
        if (!out.empty())
            return out + " [paypal HTTP " + std::to_string(http_status) + "]";
    } catch (...) {}
    return "paypal HTTP " + std::to_string(http_status);
}

bool HasIssue(const std::string& body, const std::string& issue) {
    try {
        json j = json::parse(body);
        if (Has(j, "details") && j["details"].is_array())
            for (const auto& d : j["details"])
                if (JsonStr(d, "issue") == issue) return true;
    } catch (...) {}
    return false;
}

std::string UrlEncodePath(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                          c == '_' || c == '~';
        if (unreserved) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// Parse a PayPal money object {currency_code, value} into minor units.
// Falls back to fallback_currency when the object omits currency_code.
// Returns false when absent/unparseable; amount/currency left untouched.
bool ParseMoney(const json& money, const std::string& fallback_currency,
                int64_t& amount, std::string& currency) {
    if (!money.is_object()) return false;
    std::string cur = JsonStr(money, "currency_code");
    if (cur.empty()) cur = fallback_currency;
    std::string value = JsonStr(money, "value");
    if (cur.empty() || value.empty()) return false;
    int64_t minor = -1;
    if (!ParseMinor(value, cur, minor)) return false;
    amount = minor;
    currency = cur;
    return true;
}

// First capture object of purchase_units[0].payments.captures, or null json.
json FirstCapture(const json& order) {
    if (Has(order, "purchase_units") && order["purchase_units"].is_array() &&
        !order["purchase_units"].empty()) {
        const json& pu = order["purchase_units"][0];
        if (Has(pu, "payments") && pu["payments"].is_object() &&
            Has(pu["payments"], "captures") &&
            pu["payments"]["captures"].is_array() &&
            !pu["payments"]["captures"].empty())
            return pu["payments"]["captures"][0];
    }
    return json();
}

json FirstPurchaseUnit(const json& order) {
    if (Has(order, "purchase_units") && order["purchase_units"].is_array() &&
        !order["purchase_units"].empty())
        return order["purchase_units"][0];
    return json();
}

// ---------------- OAuth token cache ----------------

struct TokenCache {
    std::mutex mutex;
    std::string key;    // base_url + client_id the token belongs to
    std::string token;
    int64_t expires_at = 0; // epoch seconds, already minus safety margin
};

TokenCache& Cache() {
    static TokenCache c;
    return c;
}

int64_t NowEpoch() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// Fetch (or reuse) an access token. force_refresh bypasses the cache
// (used once after a 401).
bool GetAccessToken(const Config& cfg, bool force_refresh, std::string& token,
                    std::string& error) {
    if (cfg.paypal_client_id.empty() || cfg.paypal_client_secret.empty()) {
        error = "paypal client id/secret not configured";
        return false;
    }
    std::string key = cfg.PayPalBaseUrl() + "|" + cfg.paypal_client_id;
    TokenCache& cache = Cache();
    std::lock_guard<std::mutex> lock(cache.mutex);
    if (!force_refresh && cache.key == key && !cache.token.empty() &&
        NowEpoch() < cache.expires_at) {
        token = cache.token;
        return true;
    }
    Headers headers = {
        {"Authorization", "Basic " + Base64Encode(cfg.paypal_client_id + ":" +
                                                  cfg.paypal_client_secret)},
        {"Content-Type", "application/x-www-form-urlencoded"},
        {"Accept", "application/json"}};
    HttpResponse resp = HttpRequest("POST", cfg.PayPalBaseUrl() + "/v1/oauth2/token",
                                    headers, "grant_type=client_credentials");
    if (!resp.ok()) {
        error = resp.status == 0 ? "paypal oauth transport: " + resp.error
                                 : ErrorFromBody(resp.body, resp.status);
        return false;
    }
    try {
        json j = json::parse(resp.body);
        token = JsonStr(j, "access_token");
        int64_t expires_in = 0;
        if (Has(j, "expires_in") && j["expires_in"].is_number())
            expires_in = j["expires_in"].get<int64_t>();
        if (token.empty()) {
            error = "paypal oauth response missing access_token";
            return false;
        }
        // Refresh 60s before nominal expiry; never cache a dead token.
        int64_t ttl = expires_in > 60 ? expires_in - 60 : 0;
        cache.key = key;
        cache.token = token;
        cache.expires_at = NowEpoch() + ttl;
        return true;
    } catch (const std::exception& e) {
        error = std::string("paypal oauth parse: ") + e.what();
        return false;
    }
}

// Authenticated request; on 401 refresh the token once and retry.
HttpResponse PayPalRequest(const Config& cfg, const std::string& method,
                           const std::string& path, const Headers& extra,
                           const std::string& body, std::string& error) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::string token;
        if (!GetAccessToken(cfg, attempt > 0, token, error)) return HttpResponse{};
        Headers headers = {{"Authorization", "Bearer " + token},
                           {"Content-Type", "application/json"},
                           {"Accept", "application/json"}};
        headers.insert(headers.end(), extra.begin(), extra.end());
        HttpResponse resp =
            HttpRequest(method, cfg.PayPalBaseUrl() + path, headers, body);
        if (resp.status == 401 && attempt == 0) continue; // stale token
        return resp;
    }
    return HttpResponse{}; // unreachable
}

std::string TransportOrBodyError(const HttpResponse& resp) {
    return resp.status == 0 ? "paypal transport: " + resp.error
                            : ErrorFromBody(resp.body, resp.status);
}

} // namespace

// ---------------- pure build/parse ----------------

std::string BuildPayPalOrderBody(const Config& cfg, const Invoice& inv) {
    json pu;
    pu["reference_id"] = inv.order_id;
    if (!inv.reference.empty())
        pu["custom_id"] = inv.reference.substr(0, 127);
    if (!inv.description.empty())
        pu["description"] = inv.description.substr(0, 127);
    pu["amount"] = {{"currency_code", inv.currency},
                    {"value", FormatMinor(inv.amount, inv.currency)}};

    std::string return_url =
        inv.success_url.empty() ? cfg.checkout_success_url : inv.success_url;
    std::string cancel_url =
        inv.cancel_url.empty() ? cfg.checkout_cancel_url : inv.cancel_url;

    json body;
    body["intent"] = "CAPTURE";
    body["purchase_units"] = json::array({pu});
    body["payment_source"] = {
        {"paypal",
         {{"experience_context",
           {{"return_url", return_url},
            {"cancel_url", cancel_url},
            {"user_action", "PAY_NOW"},
            {"shipping_preference", "NO_SHIPPING"}}}}}};
    return body.dump();
}

CreateResult ParsePayPalOrder(const std::string& json_body) {
    CreateResult r;
    try {
        json j = json::parse(json_body);
        r.provider_ref = JsonStr(j, "id");
        std::string approve_url, payer_action_url;
        if (Has(j, "links") && j["links"].is_array()) {
            for (const auto& link : j["links"]) {
                std::string rel = JsonStr(link, "rel");
                if (rel == "payer-action") payer_action_url = JsonStr(link, "href");
                else if (rel == "approve") approve_url = JsonStr(link, "href");
            }
        }
        // Orders v2 with payment_source returns rel=payer-action;
        // older shape returns rel=approve. Either is the checkout URL.
        r.checkout_url = !payer_action_url.empty() ? payer_action_url : approve_url;
        std::string status = JsonStr(j, "status");
        if (r.provider_ref.empty() || r.checkout_url.empty()) {
            r.error = ErrorFromBody(json_body, 0);
            if (r.error == "paypal HTTP 0")
                r.error = "paypal order missing id/approve link (status " +
                          (status.empty() ? std::string("?") : status) + ")";
            return r;
        }
        r.instruction_type = InstructionType::RedirectUrl;
        r.instruction_value = r.checkout_url;
        r.instruction_label = "PayPal";
        r.success = true;
    } catch (const std::exception& e) {
        r.error = std::string("paypal order parse: ") + e.what();
    }
    return r;
}

StatusResult ParsePayPalOrderStatus(const std::string& json_body,
                                    const std::string& currency) {
    StatusResult r;
    try {
        json j = json::parse(json_body);
        std::string status = JsonStr(j, "status");
        json capture = FirstCapture(j);
        std::string capture_status = JsonStr(capture, "status");
        if (!JsonStr(capture, "id").empty()) r.capture_id = JsonStr(capture, "id");

        // Amount: capture money wins (what actually moved), else the
        // purchase unit amount.
        if (Has(capture, "amount"))
            ParseMoney(capture["amount"], currency, r.amount, r.currency);
        if (r.amount < 0) {
            json pu = FirstPurchaseUnit(j);
            if (Has(pu, "amount"))
                ParseMoney(pu["amount"], currency, r.amount, r.currency);
        }

        if (status == "VOIDED") {
            r.status = Status::Cancelled;
        } else if (capture_status == "COMPLETED") {
            r.status = Status::Paid;
        } else if (capture_status == "DECLINED") {
            r.status = Status::Failed;
        } else if (capture_status == "REFUNDED" ||
                   capture_status == "PARTIALLY_REFUNDED") {
            r.status = Status::Refunded;
        } else if (capture_status == "PENDING") {
            r.status = Status::Pending; // capture placed, needs_capture stays false
        } else if (status == "COMPLETED") {
            r.status = Status::Paid;
        } else if (status == "APPROVED") {
            r.status = Status::Pending;
            r.needs_capture = true;
        } else if (status == "CREATED" || status == "PAYER_ACTION_REQUIRED" ||
                   status == "SAVED") {
            r.status = Status::Pending;
        }
        r.success = r.status != Status::None;
        if (!r.success) {
            r.error = ErrorFromBody(json_body, 0);
            if (r.error == "paypal HTTP 0")
                r.error = "unknown paypal order status: " +
                          (status.empty() ? std::string("(missing)") : status);
        }
    } catch (const std::exception& e) {
        r.error = std::string("paypal status parse: ") + e.what();
    }
    return r;
}

std::string BuildPayPalVerifyBody(const std::string& auth_algo,
                                  const std::string& cert_url,
                                  const std::string& transmission_id,
                                  const std::string& transmission_sig,
                                  const std::string& transmission_time,
                                  const std::string& webhook_id,
                                  const std::string& raw_body) {
    // webhook_event must be the exact event JSON PayPal sent; embed the
    // raw body verbatim instead of parse+reserialize (key order/number
    // formatting changes would break signature verification).
    auto quoted = [](const std::string& s) { return json(s).dump(); };
    std::string out = "{";
    out += "\"auth_algo\":" + quoted(auth_algo);
    out += ",\"cert_url\":" + quoted(cert_url);
    out += ",\"transmission_id\":" + quoted(transmission_id);
    out += ",\"transmission_sig\":" + quoted(transmission_sig);
    out += ",\"transmission_time\":" + quoted(transmission_time);
    out += ",\"webhook_id\":" + quoted(webhook_id);
    out += ",\"webhook_event\":";
    out += raw_body.empty() ? "{}" : raw_body;
    out += "}";
    return out;
}

WebhookResult ParsePayPalWebhookEvent(const std::string& json_body) {
    WebhookResult r;
    // verified stays false here: PayPalVerifyWebhook (network call to
    // PayPal) is the verification step; this only parses the event.
    try {
        json j = json::parse(json_body);
        r.event_id = JsonStr(j, "id");
        std::string event_type = JsonStr(j, "event_type");
        json resource = Has(j, "resource") ? j["resource"] : json();
        std::string resource_id = JsonStr(resource, "id");

        // Capture/refund events carry the PayPal order id under
        // supplementary_data.related_ids.order_id (our provider_ref).
        std::string related_order_id, related_capture_id;
        if (Has(resource, "supplementary_data") &&
            resource["supplementary_data"].is_object() &&
            Has(resource["supplementary_data"], "related_ids")) {
            const json& rel = resource["supplementary_data"]["related_ids"];
            related_order_id = JsonStr(rel, "order_id");
            related_capture_id = JsonStr(rel, "capture_id");
        }

        if (event_type == "CHECKOUT.ORDER.APPROVED" ||
            event_type == "CHECKOUT.ORDER.COMPLETED") {
            r.provider_ref = resource_id;
            json pu = FirstPurchaseUnit(resource);
            r.order_id = JsonStr(pu, "reference_id");
            if (Has(pu, "amount"))
                ParseMoney(pu["amount"], "", r.amount, r.currency);
            if (event_type == "CHECKOUT.ORDER.APPROVED") {
                r.status = Status::Pending;
                r.needs_capture = true;
            } else {
                json capture = FirstCapture(resource);
                r.capture_id = JsonStr(capture, "id");
                if (Has(capture, "amount"))
                    ParseMoney(capture["amount"], r.currency, r.amount, r.currency);
                r.status = Status::Paid;
            }
        } else if (event_type == "PAYMENT.CAPTURE.COMPLETED" ||
                   event_type == "PAYMENT.CAPTURE.DENIED" ||
                   event_type == "PAYMENT.CAPTURE.DECLINED" ||
                   event_type == "PAYMENT.CAPTURE.PENDING") {
            r.capture_id = resource_id;
            r.provider_ref = related_order_id;
            // invoice_id echoes our order id only if one was set on the
            // purchase unit; otherwise binding is via provider_ref.
            r.order_id = JsonStr(resource, "invoice_id");
            if (Has(resource, "amount"))
                ParseMoney(resource["amount"], "", r.amount, r.currency);
            if (event_type == "PAYMENT.CAPTURE.COMPLETED")
                r.status = Status::Paid;
            else if (event_type == "PAYMENT.CAPTURE.PENDING")
                r.status = Status::Pending;
            else
                r.status = Status::Failed;
        } else if (event_type == "PAYMENT.CAPTURE.REFUNDED" ||
                   event_type == "PAYMENT.CAPTURE.REVERSED") {
            // Resource is the refund object; capture id (when present)
            // is under related_ids, the refund's own id is not a capture.
            r.capture_id = related_capture_id;
            r.provider_ref = related_order_id;
            r.order_id = JsonStr(resource, "invoice_id");
            if (Has(resource, "amount"))
                ParseMoney(resource["amount"], "", r.amount, r.currency);
            r.status = Status::Refunded;
        }
        // Unknown event types: status None, no error — manager acks and
        // ignores so PayPal does not retry events we don't subscribe to.
    } catch (const std::exception& e) {
        r.error = std::string("paypal webhook parse: ") + e.what();
    }
    return r;
}

// ---------------- network operations ----------------

CreateResult PayPalCreate(const Config& cfg, const Invoice& inv) {
    CreateResult r;
    std::string error;
    Headers extra = {{"PayPal-Request-Id", inv.order_id},
                     {"Prefer", "return=representation"}};
    HttpResponse resp = PayPalRequest(cfg, "POST", "/v2/checkout/orders", extra,
                                      BuildPayPalOrderBody(cfg, inv), error);
    if (!error.empty()) { r.error = error; return r; }
    if (!resp.ok()) { r.error = TransportOrBodyError(resp); return r; }
    return ParsePayPalOrder(resp.body);
}

StatusResult PayPalGetStatus(const Config& cfg, const Invoice& inv) {
    StatusResult r;
    if (inv.provider_ref.empty()) {
        r.error = "paypal order id (provider_ref) missing";
        return r;
    }
    std::string error;
    HttpResponse resp = PayPalRequest(
        cfg, "GET", "/v2/checkout/orders/" + UrlEncodePath(inv.provider_ref),
        {}, "", error);
    if (!error.empty()) { r.error = error; return r; }
    if (!resp.ok()) { r.error = TransportOrBodyError(resp); return r; }
    return ParsePayPalOrderStatus(resp.body, inv.currency);
}

bool PayPalCapture(const Config& cfg, const Invoice& inv, StatusResult& out,
                   std::string& error) {
    if (inv.provider_ref.empty()) {
        error = "paypal order id (provider_ref) missing";
        return false;
    }
    Headers extra = {{"PayPal-Request-Id", inv.order_id + "-capture"},
                     {"Prefer", "return=representation"}};
    HttpResponse resp = PayPalRequest(
        cfg, "POST",
        "/v2/checkout/orders/" + UrlEncodePath(inv.provider_ref) + "/capture",
        extra, "{}", error);
    if (!error.empty()) return false;
    if (!resp.ok()) {
        // Already captured (e.g. webhook + poll raced): report the real
        // order state instead of failing.
        if (HasIssue(resp.body, "ORDER_ALREADY_CAPTURED")) {
            out = PayPalGetStatus(cfg, inv);
            if (out.success) return true;
            error = out.error;
            return false;
        }
        error = TransportOrBodyError(resp);
        return false;
    }
    out = ParsePayPalOrderStatus(resp.body, inv.currency);
    if (!out.success) {
        error = out.error;
        return false;
    }
    return true;
}

bool PayPalRefund(const Config& cfg, const Invoice& inv, int64_t amount_minor,
                  std::string& error) {
    if (inv.capture_id.empty()) {
        error = "paypal capture id missing (cannot refund)";
        return false;
    }
    std::string body = "{}"; // empty body = full refund
    if (amount_minor > 0) {
        json j;
        j["amount"] = {{"value", FormatMinor(amount_minor, inv.currency)},
                       {"currency_code", inv.currency}};
        body = j.dump();
    }
    Headers extra = {{"PayPal-Request-Id", inv.order_id + "-refund-" +
                                               std::to_string(amount_minor)},
                     {"Prefer", "return=representation"}};
    HttpResponse resp = PayPalRequest(
        cfg, "POST",
        "/v2/payments/captures/" + UrlEncodePath(inv.capture_id) + "/refund",
        extra, body, error);
    if (!error.empty()) return false;
    if (!resp.ok()) { // success is 201 Created
        error = TransportOrBodyError(resp);
        return false;
    }
    return true;
}

bool PayPalVerifyWebhook(const Config& cfg, const WebhookRequest& req,
                         std::string& error) {
    if (cfg.paypal_webhook_id.empty()) {
        error = "paypal_webhook_id not configured; cannot verify webhook";
        return false;
    }
    std::string auth_algo = req.Header("paypal-auth-algo");
    std::string cert_url = req.Header("paypal-cert-url");
    std::string transmission_id = req.Header("paypal-transmission-id");
    std::string transmission_sig = req.Header("paypal-transmission-sig");
    std::string transmission_time = req.Header("paypal-transmission-time");
    if (auth_algo.empty() || cert_url.empty() || transmission_id.empty() ||
        transmission_sig.empty() || transmission_time.empty()) {
        error = "missing PAYPAL-* webhook signature headers";
        return false;
    }
    std::string body = BuildPayPalVerifyBody(auth_algo, cert_url, transmission_id,
                                             transmission_sig, transmission_time,
                                             cfg.paypal_webhook_id, req.body);
    HttpResponse resp = PayPalRequest(
        cfg, "POST", "/v1/notifications/verify-webhook-signature", {}, body, error);
    if (!error.empty()) return false;
    if (!resp.ok()) {
        error = TransportOrBodyError(resp);
        return false;
    }
    try {
        json j = json::parse(resp.body);
        if (JsonStr(j, "verification_status") == "SUCCESS") return true;
        error = "paypal webhook verification_status=" +
                JsonStr(j, "verification_status");
        return false;
    } catch (const std::exception& e) {
        error = std::string("paypal verify parse: ") + e.what();
        return false;
    }
}

} // namespace qris
