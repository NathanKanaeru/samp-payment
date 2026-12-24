#include "providers.hpp"
#include <cstdio>
#include <ctime>
#include "crypto.hpp"
#include "http_client.hpp"
#include "json.hpp"

using nlohmann::json;
// nlohmann/json 3.5 (vendored) has no contains()
static bool Has(const json& j, const char* k){ return j.is_object() && j.find(k)!=j.end(); }

namespace qris {
namespace {

std::string JsonStr(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

int64_t JsonAmount(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end()) return -1;
    if (it->is_number()) return it->get<int64_t>();
    if (it->is_string()) {
        int64_t v = -1;
        return ParseGrossAmount(it->get<std::string>(), v) ? v : -1;
    }
    return -1;
}

Headers BasicAuthHeaders(const std::string& key) {
    return {{"Authorization", "Basic " + Base64Encode(key + ":")},
            {"Content-Type", "application/json"},
            {"Accept", "application/json"}};
}

std::string ErrorFromBody(const std::string& body, int http_status) {
    try {
        json j = json::parse(body);
        std::string msg = JsonStr(j, "status_message");
        if (msg.empty()) msg = JsonStr(j, "message");
        if (msg.empty() && Has(j, "error_message")) msg = JsonStr(j, "error_message");
        if (!msg.empty()) return msg;
    } catch (...) {}
    return "gateway HTTP " + std::to_string(http_status);
}

} // namespace

std::string Iso8601Utc(int64_t epoch_seconds) {
    std::time_t t = static_cast<std::time_t>(epoch_seconds);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

int64_t ParseIso8601(const std::string& s) {
    int y, mo, d, h, mi, sec;
    if (std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) != 6 &&
        std::sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &sec) != 6)
        return 0;
    std::tm tm{};
    tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d;
    tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = sec;
#ifdef _WIN32
    return static_cast<int64_t>(_mkgmtime(&tm));
#else
    return static_cast<int64_t>(timegm(&tm));
#endif
}

// ---------------- Midtrans ----------------

Status MidtransStatusFromString(const std::string& s) {
    if (s == "pending") return Status::Pending;
    if (s == "settlement" || s == "capture") return Status::Paid;
    if (s == "expire") return Status::Expired;
    if (s == "cancel") return Status::Cancelled;
    if (s == "deny" || s == "failure") return Status::Failed;
    if (s == "refund" || s == "partial_refund") return Status::Refunded;
    return Status::None;
}

CreateResult ParseMidtransCharge(const std::string& body) {
    CreateResult r;
    try {
        json j = json::parse(body);
        std::string code = JsonStr(j, "status_code");
        if (code != "200" && code != "201") {
            r.error = JsonStr(j, "status_message");
            if (r.error.empty()) r.error = "midtrans status_code " + code;
            return r;
        }
        r.provider_ref = JsonStr(j, "transaction_id");
        r.qr_string = JsonStr(j, "qr_string");
        if (Has(j, "actions") && j["actions"].is_array()) {
            for (const auto& a : j["actions"]) {
                std::string name = JsonStr(a, "name");
                if (name == "generate-qr-code" || name == "generate-qr-code-v2")
                    r.qr_url = JsonStr(a, "url");
            }
        }
        r.expires_at = ParseIso8601(JsonStr(j, "expiry_time"));
        r.success = !r.qr_string.empty() || !r.qr_url.empty();
        if (!r.success) r.error = "midtrans charge missing qr_string/actions";
    } catch (const std::exception& e) {
        r.error = std::string("midtrans parse: ") + e.what();
    }
    return r;
}

StatusResult ParseMidtransStatus(const std::string& body) {
    StatusResult r;
    try {
        json j = json::parse(body);
        std::string code = JsonStr(j, "status_code");
        if (code != "200" && code != "201") {
            r.error = JsonStr(j, "status_message");
            if (r.error.empty()) r.error = "midtrans status_code " + code;
            return r;
        }
        r.status = MidtransStatusFromString(JsonStr(j, "transaction_status"));
        r.amount = JsonAmount(j, "gross_amount");
        r.success = r.status != Status::None;
        if (!r.success) r.error = "unknown transaction_status";
    } catch (const std::exception& e) {
        r.error = std::string("midtrans parse: ") + e.what();
    }
    return r;
}

WebhookResult ParseMidtransWebhook(const std::string& body,
                                   const std::string& server_key) {
    WebhookResult r;
    try {
        json j = json::parse(body);
        r.order_id = JsonStr(j, "order_id");
        r.provider_ref = JsonStr(j, "transaction_id");
        std::string status_code = JsonStr(j, "status_code");
        std::string gross = JsonStr(j, "gross_amount");
        std::string signature = JsonStr(j, "signature_key");
        if (r.order_id.empty() || status_code.empty() || gross.empty() ||
            signature.empty()) {
            r.error = "missing webhook fields";
            return r;
        }
        // signature_key = SHA512(order_id + status_code + gross_amount + server_key)
        std::string expected = Sha512Hex(r.order_id + status_code + gross + server_key);
        if (!ConstantTimeEqual(expected, signature)) {
            r.error = "signature mismatch";
            return r;
        }
        r.verified = true;
        r.status = MidtransStatusFromString(JsonStr(j, "transaction_status"));
        int64_t amount = -1;
        if (ParseGrossAmount(gross, amount)) r.amount = amount;
    } catch (const std::exception& e) {
        r.error = std::string("midtrans webhook parse: ") + e.what();
    }
    return r;
}

CreateResult MidtransCreate(const Config& cfg, const Invoice& inv, int expiry_seconds) {
    json body;
    body["payment_type"] = "qris";
    body["transaction_details"] = {{"order_id", inv.order_id},
                                   {"gross_amount", inv.amount}};
    body["qris"] = {{"acquirer", cfg.midtrans_acquirer}};
    if (expiry_seconds > 0) {
        int minutes = (expiry_seconds + 59) / 60;
        body["custom_expiry"] = {{"expiry_duration", minutes}, {"unit", "minute"}};
    }
    if (!inv.description.empty()) {
        body["item_details"] = json::array({{{"id", "donasi"},
                                             {"price", inv.amount},
                                             {"quantity", 1},
                                             {"name", inv.description.substr(0, 50)}}});
    }
    HttpResponse resp = HttpRequest("POST", cfg.MidtransBaseUrl() + "/v2/charge",
                                    BasicAuthHeaders(cfg.midtrans_server_key),
                                    body.dump());
    if (resp.status == 0) { CreateResult r; r.error = resp.error; return r; }
    CreateResult r = ParseMidtransCharge(resp.body);
    if (!r.success && r.error.empty()) r.error = ErrorFromBody(resp.body, resp.status);
    return r;
}

StatusResult MidtransGetStatus(const Config& cfg, const std::string& order_id) {
    HttpResponse resp = HttpRequest("GET",
        cfg.MidtransBaseUrl() + "/v2/" + order_id + "/status",
        BasicAuthHeaders(cfg.midtrans_server_key), "");
    if (resp.status == 0) { StatusResult r; r.error = resp.error; return r; }
    return ParseMidtransStatus(resp.body);
}

bool MidtransCancel(const Config& cfg, const std::string& order_id, std::string& error) {
    HttpResponse resp = HttpRequest("POST",
        cfg.MidtransBaseUrl() + "/v2/" + order_id + "/cancel",
        BasicAuthHeaders(cfg.midtrans_server_key), "{}");
    if (resp.status == 0) { error = resp.error; return false; }
    StatusResult r = ParseMidtransStatus(resp.body);
    if (!r.success) error = r.error;
    return r.success;
}

bool MidtransRefund(const Config& cfg, const std::string& order_id, int64_t amount,
                    const std::string& reason, std::string& error) {
    json body;
    body["refund_key"] = MakeOrderId("RF-");
    body["amount"] = amount;
    body["reason"] = reason.empty() ? "refund" : reason;
    HttpResponse resp = HttpRequest("POST",
        cfg.MidtransBaseUrl() + "/v2/" + order_id + "/refund",
        BasicAuthHeaders(cfg.midtrans_server_key), body.dump());
    if (resp.status == 0) { error = resp.error; return false; }
    StatusResult r = ParseMidtransStatus(resp.body);
    if (!r.success) error = r.error;
    return r.success;
}

// ---------------- Xendit (Payments API /payment_requests) ----------------

Status XenditStatusFromString(const std::string& s) {
    if (s == "PENDING" || s == "REQUIRES_ACTION" || s == "ACTIVE" ||
        s == "AWAITING_CAPTURE")
        return Status::Pending;
    if (s == "SUCCEEDED" || s == "COMPLETED" || s == "PAID" || s == "SETTLED") return Status::Paid;
    if (s == "EXPIRED") return Status::Expired;
    if (s == "CANCELLED" || s == "CANCELED") return Status::Cancelled;
    if (s == "FAILED" || s == "VOIDED") return Status::Failed;
    return Status::None;
}

namespace {
// Extract QR string from the several action shapes Xendit has shipped:
// actions[] {action:"QR_STRING", value:...}, {qr_checkout_string:...},
// payment_method.qris.qr_string, top-level qr_string.
void ExtractXenditQr(const json& j, CreateResult& r) {
    r.qr_string = JsonStr(j, "qr_string");
    if (Has(j, "actions") && j["actions"].is_array()) {
        for (const auto& a : j["actions"]) {
            if (r.qr_string.empty()) r.qr_string = JsonStr(a, "qr_checkout_string");
            std::string action = JsonStr(a, "action");
            std::string descriptor = JsonStr(a, "descriptor");
            // Payments API v3: {type:PRESENT_TO_CUSTOMER, descriptor:QR_STRING, value}
            if (r.qr_string.empty() && descriptor == "QR_STRING")
                r.qr_string = JsonStr(a, "value");
            if (r.qr_string.empty() &&
                (action == "QR_STRING" || action == "PRESENT_TO_CUSTOMER"))
                r.qr_string = JsonStr(a, "value");
            if (r.qr_url.empty() && (action == "WEB_URL" || descriptor == "WEB_URL"))
                r.qr_url = JsonStr(a, "value");
        }
    }
    if (r.qr_string.empty() && Has(j, "payment_method") &&
        j["payment_method"].is_object()) {
        const json& pm = j["payment_method"];
        if (Has(pm, "qris") && pm["qris"].is_object())
            r.qr_string = JsonStr(pm["qris"], "qr_string");
        if (r.qr_string.empty()) r.qr_string = JsonStr(pm, "qr_string");
    }
}
} // namespace

CreateResult ParseXenditCreate(const std::string& body) {
    CreateResult r;
    try {
        json j = json::parse(body);
        if (Has(j, "error_code") || Has(j, "errors")) {
            r.error = ErrorFromBody(body, 0);
            return r;
        }
        r.provider_ref = JsonStr(j, "payment_request_id");
        if (r.provider_ref.empty()) r.provider_ref = JsonStr(j, "id");
        ExtractXenditQr(j, r);
        r.expires_at = ParseIso8601(JsonStr(j, "expires_at"));
        if (r.expires_at == 0 && Has(j, "channel_properties") &&
            j["channel_properties"].is_object())
            r.expires_at = ParseIso8601(JsonStr(j["channel_properties"], "expires_at"));
        r.success = !r.provider_ref.empty() && !r.qr_string.empty();
        if (!r.success) r.error = "xendit create missing id/qr_string";
    } catch (const std::exception& e) {
        r.error = std::string("xendit parse: ") + e.what();
    }
    return r;
}

StatusResult ParseXenditStatus(const std::string& body) {
    StatusResult r;
    try {
        json j = json::parse(body);
        if (Has(j, "error_code")) { r.error = ErrorFromBody(body, 0); return r; }
        r.status = XenditStatusFromString(JsonStr(j, "status"));
        r.amount = JsonAmount(j, "request_amount");
        if (r.amount < 0) r.amount = JsonAmount(j, "amount");
        r.payment_id = JsonStr(j, "latest_payment_id");
        r.success = r.status != Status::None;
        if (!r.success) r.error = "unknown xendit status";
    } catch (const std::exception& e) {
        r.error = std::string("xendit parse: ") + e.what();
    }
    return r;
}

WebhookResult ParseXenditWebhook(const std::string& body,
                                 const std::string& callback_token_header,
                                 const std::string& expected_token) {
    WebhookResult r;
    if (expected_token.empty() ||
        !ConstantTimeEqual(callback_token_header, expected_token)) {
        r.error = "callback token mismatch";
        return r;
    }
    try {
        json j = json::parse(body);
        std::string event = JsonStr(j, "event");
        json data = Has(j, "data") && j["data"].is_object() ? j["data"] : j;
        r.provider_ref = JsonStr(data, "payment_request_id");
        if (r.provider_ref.empty()) r.provider_ref = JsonStr(data, "id");
        r.payment_id = JsonStr(data, "payment_id");
        r.order_id = JsonStr(data, "reference_id");
        if (r.order_id.empty()) r.order_id = JsonStr(data, "external_id"); // hosted invoice
        r.amount = JsonAmount(data, "request_amount");
        if (r.amount < 0) r.amount = JsonAmount(data, "amount");
        r.status = XenditStatusFromString(JsonStr(data, "status"));
        if (event == "refund.succeeded") r.status = Status::Refunded;
        if (r.status == Status::None) {
            if (event == "payment.capture" ||
                event.find("succeeded") != std::string::npos ||
                event == "qr.payment")
                r.status = Status::Paid;
            else if (event == "payment_request.expiry" ||
                     event.find("expired") != std::string::npos)
                r.status = Status::Expired;
            else if (event == "payment.failure" ||
                     event.find("failed") != std::string::npos)
                r.status = Status::Failed;
            else if (event == "refund.succeeded")
                r.status = Status::Refunded;
        }
        // QR Codes API webhook: data.qr_id + status COMPLETED
        if (r.provider_ref.empty()) r.provider_ref = JsonStr(data, "qr_id");
        r.verified = r.status != Status::None &&
                     (!r.order_id.empty() || !r.provider_ref.empty());
        if (!r.verified) r.error = "unrecognized xendit webhook";
    } catch (const std::exception& e) {
        r.error = std::string("xendit webhook parse: ") + e.what();
    }
    return r;
}

CreateResult XenditCreate(const Config& cfg, const Invoice& inv, int expiry_seconds) {
    json body;
    body["reference_id"] = inv.order_id;
    body["type"] = "PAY";
    body["country"] = "ID";
    body["currency"] = "IDR";
    body["request_amount"] = inv.amount;
    body["capture_method"] = "AUTOMATIC";
    body["channel_code"] = "QRIS";
    if (expiry_seconds > 0) {
        int64_t exp = static_cast<int64_t>(std::time(nullptr)) + expiry_seconds;
        body["channel_properties"] = {{"expires_at", Iso8601Utc(exp)}};
    }
    if (!inv.description.empty()) body["description"] = inv.description;
    if (!inv.reference.empty()) body["metadata"] = {{"reference", inv.reference}};
    Headers headers = BasicAuthHeaders(cfg.xendit_secret_key);
    headers.push_back({"api-version", "2024-11-11"});
    headers.push_back({"Idempotency-key", inv.order_id});
    HttpResponse resp = HttpRequest("POST", cfg.XenditBaseUrl() + "/v3/payment_requests",
                                    headers, body.dump());
    if (resp.status == 0) { CreateResult r; r.error = resp.error; return r; }
    CreateResult r = ParseXenditCreate(resp.body);
    if (!r.success && r.error.empty()) r.error = ErrorFromBody(resp.body, resp.status);
    return r;
}

StatusResult XenditGetStatus(const Config& cfg, const std::string& provider_ref,
                             bool hosted_invoice) {
    Headers headers = BasicAuthHeaders(cfg.xendit_secret_key);
    std::string url;
    if (hosted_invoice) {
        url = cfg.XenditBaseUrl() + "/v2/invoices/" + provider_ref;
    } else {
        headers.push_back({"api-version", "2024-11-11"});
        url = cfg.XenditBaseUrl() + "/v3/payment_requests/" + provider_ref;
    }
    HttpResponse resp = HttpRequest("GET", url, headers, "");
    if (resp.status == 0) { StatusResult r; r.error = resp.error; return r; }
    return ParseXenditStatus(resp.body);
}

bool XenditCancel(const Config& cfg, const std::string& provider_ref, std::string& error,
                  bool hosted_invoice) {
    Headers headers = BasicAuthHeaders(cfg.xendit_secret_key);
    std::string url;
    if (hosted_invoice) {
        url = cfg.XenditBaseUrl() + "/v2/invoices/" + provider_ref + "/expire";
    } else {
        headers.push_back({"api-version", "2024-11-11"});
        url = cfg.XenditBaseUrl() + "/v3/payment_requests/" + provider_ref + "/cancel";
    }
    HttpResponse resp = HttpRequest("POST", url, headers, "{}");
    if (resp.status == 0) { error = resp.error; return false; }
    if (!resp.ok()) { error = ErrorFromBody(resp.body, resp.status); return false; }
    return true;
}

bool XenditRefund(const Config& cfg, const std::string& provider_ref, int64_t amount,
                  const std::string& reason, std::string& error) {
    json body;
    body["reference_id"] = MakeOrderId("RF-");
    body["payment_id"] = provider_ref; // py-... id, not payment_request_id
    body["amount"] = amount;
    body["reason"] = reason.empty() ? "REQUESTED_BY_CUSTOMER" : reason;
    Headers headers = BasicAuthHeaders(cfg.xendit_secret_key);
    headers.push_back({"api-version", "2024-11-11"});
    headers.push_back({"Idempotency-key", MakeOrderId("RF-")});
    HttpResponse resp = HttpRequest("POST", cfg.XenditBaseUrl() + "/v3/refunds",
                                    headers, body.dump());
    if (resp.status == 0) { error = resp.error; return false; }
    if (!resp.ok()) { error = ErrorFromBody(resp.body, resp.status); return false; }
    return true;
}

} // namespace qris
