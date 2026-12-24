// Stripe Checkout + NOWPayments adapters (samp-payment).
// Pure build/parse/verify functions are host-testable against the docs
// fixtures in tests/fixtures/stripe_*.json and nowpayments_*.json;
// network functions block and must run on worker threads.
//
// Stripe: Checkout Sessions (hosted page), form-encoded API, webhook
// signature = HMAC-SHA256(secret, "<t>.<raw body>") hex, 300s tolerance.
// NOWPayments: POST /v1/payment (x-api-key), IPN signature header
// x-nowpayments-sig = HMAC-SHA512(ipn_secret, JSON body re-serialized
// with keys sorted alphabetically, recursively) hex — per NOWPayments
// IPN docs (the raw body is NOT signed as-is; it is sorted first).
#include "pay_providers.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <utility>
#include <vector>
#include "crypto.hpp"
#include "http_client.hpp"
#include "json.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/hmac.h>
#endif

using nlohmann::json;
// nlohmann/json 3.5 (vendored) has no contains()
static bool Has(const json& j, const char* k) {
    return j.is_object() && j.find(k) != j.end();
}

namespace qris {
namespace {

// ---------- small string helpers ----------

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string Upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}
int64_t NowEpoch() { return static_cast<int64_t>(std::time(nullptr)); }

// Percent-encode for application/x-www-form-urlencoded. Keys keep the
// Stripe bracket notation literal (line_items[0][...], as in Stripe's
// own curl examples); values keep {CHECKOUT_SESSION_ID} braces literal
// so Stripe's placeholder survives form decoding untouched.
std::string UrlEncode(const std::string& s, bool is_key) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                          c == '_' || c == '~';
        bool keep = unreserved || (is_key && (c == '[' || c == ']')) ||
                    (!is_key && (c == '{' || c == '}'));
        if (keep) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}
// Strict segment encoding for ids embedded in URL paths.
std::string UrlEncodeSegment(const std::string& s) { return UrlEncode(s, false); }

using FormFields = std::vector<std::pair<std::string, std::string>>;
std::string BuildForm(const FormFields& fields) {
    std::string out;
    for (const auto& f : fields) {
        if (!out.empty()) out += '&';
        out += UrlEncode(f.first, true);
        out += '=';
        out += UrlEncode(f.second, false);
    }
    return out;
}

// ---------- JSON helpers ----------

std::string JsonStr(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

// Integer field that may arrive as number or numeric string; -1 absent.
int64_t JsonInt(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return -1;
    if (it->is_number_integer() || it->is_number_unsigned())
        return it->get<int64_t>();
    if (it->is_number_float()) return static_cast<int64_t>(it->get<double>());
    if (it->is_string()) {
        try { return std::stoll(it->get<std::string>()); } catch (...) { return -1; }
    }
    return -1;
}

// Id field that may be a string, a number (NOWPayments payment_id), or an
// expanded object with its own "id" (Stripe payment_intent).
std::string JsonIdStr(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return "";
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer()) return std::to_string(it->get<int64_t>());
    if (it->is_number_unsigned()) return std::to_string(it->get<uint64_t>());
    if (it->is_object()) return JsonStr(*it, "id");
    return "";
}

// Format a double the way JS JSON.stringify does (shortest round-trip,
// fixed notation for 1e-6 <= |v| < 1e21, exponent without leading zero).
// Needed so the NOWPayments canonical JSON matches their signer exactly,
// including floats like price_amount 10.0 -> "10" and pay_amount 1e-7.
std::string JsNumber(double v) {
    if (!std::isfinite(v)) return "null"; // JSON.stringify(Infinity/NaN)
    if (v == 0) return "0";               // also -0
    std::string sign;
    if (v < 0) { sign = "-"; v = -v; }
    char buf[64];
    std::string digits;
    int exp10 = 0; // value = d.ddd * 10^exp10, digits = "dddd" (no dot)
    for (int prec = 0; prec <= 16; ++prec) {
        std::snprintf(buf, sizeof(buf), "%.*e", prec, v);
        if (std::strtod(buf, nullptr) == v || prec == 16) break;
    }
    std::string s(buf);
    size_t epos = s.find('e');
    exp10 = std::stoi(s.substr(epos + 1));
    for (size_t i = 0; i < epos; ++i)
        if (s[i] != '.') digits += s[i];
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    int k = static_cast<int>(digits.size());
    int n = exp10 + 1; // value = digits * 10^(n-k), JS spec terms
    std::string out = sign;
    if (k <= n && n <= 21) {
        out += digits + std::string(n - k, '0');
    } else if (0 < n && n <= 21) {
        out += digits.substr(0, n) + "." + digits.substr(n);
    } else if (-6 < n && n <= 0) {
        out += "0." + std::string(-n, '0') + digits;
    } else {
        out += digits[0];
        if (k > 1) out += "." + digits.substr(1);
        out += 'e';
        out += (n - 1 >= 0) ? '+' : '-';
        out += std::to_string(std::abs(n - 1));
    }
    return out;
}

// Decimal text of a JSON number/string field ("" when absent/other).
std::string JsonDecimal(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return "";
    if (it->is_string()) return Trim(it->get<std::string>());
    if (it->is_number_integer()) return std::to_string(it->get<int64_t>());
    if (it->is_number_unsigned()) return std::to_string(it->get<uint64_t>());
    if (it->is_number_float()) return JsNumber(it->get<double>());
    return "";
}

void AppendJsonEscaped(const std::string& s, std::string& out) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c); // UTF-8 passthrough, like JS
                }
        }
    }
    out += '"';
}

// JSON.stringify(sortObject(body)) per NOWPayments docs: object keys
// sorted alphabetically, recursively, compact separators. With
// array_as_object=true this replicates their reference sortObject
// literally (JS arrays are objects, so [a,b] becomes {"0":a,"1":b});
// the plain variant keeps arrays as arrays. IPN payloads normally have
// no arrays, so both agree; accepting either is safe because both are
// HMACs of the same parsed body under the same secret.
void AppendSortedJson(const json& j, std::string& out, bool array_as_object) {
    if (j.is_object() || (array_as_object && j.is_array())) {
        std::vector<std::pair<std::string, const json*>> entries;
        if (j.is_object()) {
            for (auto it = j.begin(); it != j.end(); ++it)
                entries.push_back({it.key(), &it.value()});
        } else {
            for (size_t i = 0; i < j.size(); ++i)
                entries.push_back({std::to_string(i), &j[i]});
        }
        std::sort(entries.begin(), entries.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        out += '{';
        bool first = true;
        for (const auto& e : entries) {
            if (!first) out += ',';
            first = false;
            AppendJsonEscaped(e.first, out);
            out += ':';
            AppendSortedJson(*e.second, out, array_as_object);
        }
        out += '}';
    } else if (j.is_array()) {
        out += '[';
        bool first = true;
        for (const auto& el : j) {
            if (!first) out += ',';
            first = false;
            AppendSortedJson(el, out, array_as_object);
        }
        out += ']';
    } else if (j.is_string()) {
        AppendJsonEscaped(j.get<std::string>(), out);
    } else if (j.is_boolean()) {
        out += j.get<bool>() ? "true" : "false";
    } else if (j.is_number_integer()) {
        out += std::to_string(j.get<int64_t>());
    } else if (j.is_number_unsigned()) {
        out += std::to_string(j.get<uint64_t>());
    } else if (j.is_number_float()) {
        out += JsNumber(j.get<double>());
    } else {
        out += "null";
    }
}

// HMAC-SHA512 hex. Local because crypto.hpp only exposes SHA512 (plain)
// and HMAC-SHA256; pattern mirrors crypto.cpp (OpenSSL / BCrypt).
std::string HmacSha512Hex(const std::string& key, const std::string& data) {
    unsigned char digest[64];
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(
            &alg, BCRYPT_SHA512_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG)))
        return "";
    BCRYPT_HASH_HANDLE hash = nullptr;
    NTSTATUS st = BCryptCreateHash(
        alg, &hash, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<char*>(key.data())),
        static_cast<ULONG>(key.size()), 0);
    if (BCRYPT_SUCCESS(st))
        st = BCryptHashData(
            hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
            static_cast<ULONG>(data.size()), 0);
    if (BCRYPT_SUCCESS(st)) st = BCryptFinishHash(hash, digest, sizeof(digest), 0);
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!BCRYPT_SUCCESS(st)) return "";
#else
    unsigned int len = 0;
    HMAC(EVP_sha512(), key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(data.data()), data.size(),
         digest, &len);
#endif
    std::string out;
    char buf[3];
    for (int i = 0; i < 64; ++i) {
        std::snprintf(buf, sizeof(buf), "%02x", digest[i]);
        out += buf;
    }
    return out;
}

std::string StripeErrorFromBody(const std::string& body, int http_status) {
    try {
        json j = json::parse(body);
        if (Has(j, "error") && j["error"].is_object()) {
            std::string msg = JsonStr(j["error"], "message");
            std::string code = JsonStr(j["error"], "code");
            if (!msg.empty()) return code.empty() ? msg : msg + " (" + code + ")";
            if (!code.empty()) return code;
        }
        std::string msg = JsonStr(j, "message");
        if (!msg.empty()) return msg;
    } catch (...) {}
    return "stripe HTTP " + std::to_string(http_status);
}

std::string NowPaymentsErrorFromBody(const std::string& body, int http_status) {
    try {
        json j = json::parse(body);
        std::string msg = JsonStr(j, "message");
        std::string code = JsonStr(j, "code");
        if (!msg.empty()) return code.empty() ? msg : msg + " (" + code + ")";
        if (!code.empty()) return code;
    } catch (...) {}
    return "nowpayments HTTP " + std::to_string(http_status);
}

Headers StripeHeaders(const Config& cfg, const std::string& idempotency_key) {
    Headers h = {{"Authorization", "Bearer " + cfg.stripe_secret_key},
                 {"Content-Type", "application/x-www-form-urlencoded"},
                 {"Accept", "application/json"}};
    if (!idempotency_key.empty()) h.push_back({"Idempotency-Key", idempotency_key});
    return h;
}

Headers NowPaymentsHeaders(const Config& cfg) {
    return {{"x-api-key", cfg.nowpayments_api_key},
            {"Content-Type", "application/json"},
            {"Accept", "application/json"}};
}

Status NowPaymentsStatusFromString(const std::string& s) {
    if (s == "waiting" || s == "confirming" || s == "confirmed" ||
        s == "sending" || s == "partially_paid")
        return Status::Pending;
    if (s == "finished") return Status::Paid;
    if (s == "failed") return Status::Failed;
    if (s == "expired") return Status::Expired;
    if (s == "refunded") return Status::Refunded;
    return Status::None;
}

// Shared NOWPayments amount/currency extraction (create/status/IPN all
// carry price_amount + price_currency). Amount stays -1 when the price
// cannot be represented exactly in the currency's minor units.
void FillNowPaymentsAmount(const json& j, const std::string& fallback_currency,
                           int64_t& amount, std::string& currency) {
    currency = Upper(JsonStr(j, "price_currency"));
    if (currency.empty()) currency = Upper(fallback_currency);
    std::string price = JsonDecimal(j, "price_amount");
    amount = -1;
    if (!price.empty() && !currency.empty()) {
        int64_t minor = -1;
        if (ParseMinor(price, currency, minor)) amount = minor;
    }
}

} // namespace

// ============================ Stripe ============================

std::string BuildStripeCheckoutForm(const Config& cfg, const Invoice& inv,
                                    std::string& error) {
    error.clear();
    if (inv.amount <= 0) { error = "stripe amount must be positive"; return ""; }
    std::string currency = Upper(Trim(inv.currency));
    if (CurrencyExponent(currency) < 0) {
        error = "unsupported currency: " + inv.currency;
        return "";
    }
    if (inv.order_id.empty()) { error = "stripe order_id is empty"; return ""; }
    std::string success_url = !inv.success_url.empty() ? inv.success_url
                                                       : cfg.checkout_success_url;
    std::string cancel_url = !inv.cancel_url.empty() ? inv.cancel_url
                                                     : cfg.checkout_cancel_url;
    if (success_url.empty() || cancel_url.empty()) {
        error = "stripe success/cancel url not configured";
        return "";
    }
    if (success_url.find("{CHECKOUT_SESSION_ID}") == std::string::npos) {
        success_url += (success_url.find('?') == std::string::npos ? "?" : "&");
        success_url += "session_id={CHECKOUT_SESSION_ID}";
    }
    std::string product_name = !inv.description.empty() ? inv.description
                               : !inv.reference.empty() ? inv.reference
                                                        : inv.order_id;

    FormFields f;
    f.push_back({"mode", "payment"});
    f.push_back({"success_url", success_url});
    f.push_back({"cancel_url", cancel_url});
    // Stripe requires expires_at at least 30 minutes out; the generic
    // invoice expiry (default 15m) is too short, so pin the session to
    // one hour. Polling/webhook still reconcile the real outcome.
    f.push_back({"expires_at", std::to_string(NowEpoch() + 3600)});
    f.push_back({"client_reference_id", inv.order_id});
    if (!inv.customer_email.empty())
        f.push_back({"customer_email", inv.customer_email});
    // Only pin payment methods when configured; empty means "whatever is
    // enabled for the account in the Stripe Dashboard".
    if (!Trim(cfg.stripe_payment_method_types).empty()) {
        std::string list = cfg.stripe_payment_method_types;
        int idx = 0;
        size_t pos = 0;
        while (pos <= list.size()) {
            size_t comma = list.find(',', pos);
            std::string item = Lower(Trim(list.substr(
                pos, comma == std::string::npos ? std::string::npos : comma - pos)));
            if (!item.empty()) {
                f.push_back({"payment_method_types[" + std::to_string(idx++) + "]",
                             item});
            }
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    f.push_back({"line_items[0][quantity]", "1"});
    f.push_back({"line_items[0][price_data][currency]", Lower(currency)});
    // unit_amount is already in minor units (zero-decimal currencies
    // included: IDR/JPY amounts pass through unchanged).
    f.push_back({"line_items[0][price_data][unit_amount]",
                 std::to_string(inv.amount)});
    f.push_back({"line_items[0][price_data][product_data][name]", product_name});
    f.push_back({"metadata[order_id]", inv.order_id});
    if (!inv.reference.empty()) f.push_back({"metadata[reference]", inv.reference});
    // Copied onto the PaymentIntent (and thus visible on
    // payment_intent.succeeded / charge.refunded webhooks).
    f.push_back({"payment_intent_data[metadata][order_id]", inv.order_id});
    if (!inv.reference.empty())
        f.push_back({"payment_intent_data[metadata][reference]", inv.reference});
    return BuildForm(f);
}

CreateResult ParseStripeSession(const std::string& json_body) {
    CreateResult r;
    try {
        json j = json::parse(json_body);
        if (Has(j, "error")) { r.error = StripeErrorFromBody(json_body, 0); return r; }
        r.provider_ref = JsonStr(j, "id");
        r.checkout_url = JsonStr(j, "url");
        r.capture_id = JsonIdStr(j, "payment_intent");
        r.expires_at = JsonInt(j, "expires_at");
        if (r.expires_at < 0) r.expires_at = 0;
        r.instruction_type = InstructionType::RedirectUrl;
        r.instruction_value = r.checkout_url;
        r.instruction_label = "Stripe";
        r.success = !r.provider_ref.empty() && !r.checkout_url.empty();
        if (!r.success) r.error = "stripe session missing id/url";
    } catch (const std::exception& e) {
        r.error = std::string("stripe parse: ") + e.what();
    }
    return r;
}

StatusResult ParseStripeSessionStatus(const std::string& json_body) {
    StatusResult r;
    try {
        json j = json::parse(json_body);
        if (Has(j, "error")) { r.error = StripeErrorFromBody(json_body, 0); return r; }
        std::string status = JsonStr(j, "status");
        std::string payment_status = JsonStr(j, "payment_status");
        if (payment_status == "paid")
            r.status = Status::Paid;
        else if (status == "expired")
            r.status = Status::Expired;
        else if (status == "open" || status == "complete")
            r.status = Status::Pending; // complete+unpaid = async method settling
        r.amount = JsonInt(j, "amount_total");
        r.currency = Upper(JsonStr(j, "currency"));
        r.capture_id = JsonIdStr(j, "payment_intent");
        r.success = r.status != Status::None;
        if (!r.success)
            r.error = "unknown stripe session status: " + status + "/" + payment_status;
    } catch (const std::exception& e) {
        r.error = std::string("stripe parse: ") + e.what();
    }
    return r;
}

bool VerifyStripeSignature(const std::string& raw_body,
                           const std::string& sig_header,
                           const std::string& secret, int64_t now_epoch,
                           std::string& error) {
    error.clear();
    if (secret.empty()) { error = "stripe webhook secret not configured"; return false; }
    if (Trim(sig_header).empty()) { error = "missing stripe-signature header"; return false; }
    std::string timestamp;
    std::vector<std::string> signatures;
    size_t pos = 0;
    while (pos <= sig_header.size()) {
        size_t comma = sig_header.find(',', pos);
        std::string part = Trim(sig_header.substr(
            pos, comma == std::string::npos ? std::string::npos : comma - pos));
        size_t eq = part.find('=');
        if (eq != std::string::npos) {
            std::string key = Trim(part.substr(0, eq));
            std::string value = Trim(part.substr(eq + 1));
            if (key == "t" && timestamp.empty()) timestamp = value;
            else if (key == "v1") signatures.push_back(Lower(value));
            // v0 (legacy test scheme) deliberately ignored.
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    if (timestamp.empty()) { error = "stripe-signature missing timestamp"; return false; }
    if (signatures.empty()) { error = "stripe-signature missing v1"; return false; }
    int64_t t = 0;
    try {
        size_t used = 0;
        t = std::stoll(timestamp, &used);
        if (used != timestamp.size()) throw std::invalid_argument("trailing");
    } catch (...) {
        error = "stripe-signature bad timestamp";
        return false;
    }
    if (now_epoch > 0) {
        int64_t diff = now_epoch > t ? now_epoch - t : t - now_epoch;
        if (diff > 300) {
            error = "stripe-signature timestamp outside tolerance";
            return false;
        }
    }
    std::string expected = HmacSha256Hex(secret, timestamp + "." + raw_body);
    if (expected.empty()) { error = "stripe signature computation failed"; return false; }
    for (const std::string& sig : signatures)
        if (ConstantTimeEqual(expected, sig)) return true;
    error = "stripe signature mismatch";
    return false;
}

WebhookResult ParseStripeWebhookEvent(const std::string& json_body) {
    WebhookResult r;
    try {
        json j = json::parse(json_body);
        r.event_id = JsonStr(j, "id");
        std::string type = JsonStr(j, "type");
        json obj;
        if (Has(j, "data") && j["data"].is_object() && Has(j["data"], "object") &&
            j["data"]["object"].is_object())
            obj = j["data"]["object"];
        if (obj.is_null()) { r.error = "stripe webhook missing data.object"; return r; }

        json metadata = Has(obj, "metadata") && obj["metadata"].is_object()
                            ? obj["metadata"]
                            : json::object();
        r.order_id = JsonStr(obj, "client_reference_id");
        if (r.order_id.empty()) r.order_id = JsonStr(metadata, "order_id");
        r.currency = Upper(JsonStr(obj, "currency"));

        if (type == "checkout.session.completed" ||
            type == "checkout.session.async_payment_succeeded" ||
            type == "checkout.session.async_payment_failed" ||
            type == "checkout.session.expired") {
            r.provider_ref = JsonStr(obj, "id");
            r.capture_id = JsonIdStr(obj, "payment_intent");
            r.amount = JsonInt(obj, "amount_total");
            if (type == "checkout.session.expired")
                r.status = Status::Expired;
            else if (type == "checkout.session.async_payment_failed")
                r.status = Status::Failed;
            else if (JsonStr(obj, "payment_status") == "paid")
                r.status = Status::Paid;
            else
                r.status = Status::Pending; // completed but async funds not in yet
        } else if (type == "payment_intent.succeeded" ||
                   type == "payment_intent.payment_failed") {
            r.capture_id = JsonStr(obj, "id");
            r.amount = JsonInt(obj, "amount_received");
            if (r.amount < 0) r.amount = JsonInt(obj, "amount");
            r.status = type == "payment_intent.succeeded" ? Status::Paid
                                                          : Status::Failed;
        } else if (type == "charge.refunded") {
            r.payment_id = JsonStr(obj, "id"); // ch_...
            r.capture_id = JsonIdStr(obj, "payment_intent");
            // Full charge amount (not amount_refunded) so the manager's
            // amount binding still matches on partial refunds.
            r.amount = JsonInt(obj, "amount");
            if (r.amount < 0) r.amount = JsonInt(obj, "amount_refunded");
            r.status = Status::Refunded;
        } else {
            r.error = "unhandled stripe event: " + type;
        }
    } catch (const std::exception& e) {
        r.error = std::string("stripe webhook parse: ") + e.what();
    }
    return r;
}

CreateResult StripeCreate(const Config& cfg, const Invoice& inv) {
    CreateResult r;
    if (cfg.stripe_secret_key.empty()) {
        r.error = "stripe secret key not configured";
        return r;
    }
    std::string error;
    std::string form = BuildStripeCheckoutForm(cfg, inv, error);
    if (form.empty()) { r.error = error; return r; }
    HttpResponse resp = HttpRequest("POST",
                                    cfg.StripeBaseUrl() + "/v1/checkout/sessions",
                                    StripeHeaders(cfg, inv.order_id), form);
    if (resp.status == 0) { r.error = resp.error; return r; }
    r = ParseStripeSession(resp.body);
    if (!r.success && r.error.empty())
        r.error = StripeErrorFromBody(resp.body, resp.status);
    return r;
}

StatusResult StripeGetStatus(const Config& cfg, const Invoice& inv) {
    StatusResult r;
    if (cfg.stripe_secret_key.empty()) {
        r.error = "stripe secret key not configured";
        return r;
    }
    if (inv.provider_ref.empty()) {
        r.error = "stripe session id (provider_ref) is empty";
        return r;
    }
    HttpResponse resp = HttpRequest(
        "GET",
        cfg.StripeBaseUrl() + "/v1/checkout/sessions/" +
            UrlEncodeSegment(inv.provider_ref),
        StripeHeaders(cfg, ""), "");
    if (resp.status == 0) { r.error = resp.error; return r; }
    r = ParseStripeSessionStatus(resp.body);
    if (!r.success && r.error.empty())
        r.error = StripeErrorFromBody(resp.body, resp.status);
    return r;
}

bool StripeRefund(const Config& cfg, const Invoice& inv, int64_t amount_minor,
                  std::string& error) {
    error.clear();
    if (cfg.stripe_secret_key.empty()) {
        error = "stripe secret key not configured";
        return false;
    }
    if (amount_minor < 0) { error = "stripe refund amount is negative"; return false; }
    // Refunds key off the PaymentIntent. It is captured at session
    // creation when Stripe provides it immediately, otherwise the
    // manager refreshes capture_id from status polling/webhooks.
    if (inv.capture_id.empty()) {
        error = "stripe payment_intent (capture_id) unknown; poll status first";
        return false;
    }
    FormFields f;
    f.push_back({"payment_intent", inv.capture_id});
    if (amount_minor > 0) f.push_back({"amount", std::to_string(amount_minor)});
    std::string base = !inv.order_id.empty() ? inv.order_id : inv.capture_id;
    std::string idempotency = base + "-refund-" + std::to_string(amount_minor);
    HttpResponse resp = HttpRequest("POST", cfg.StripeBaseUrl() + "/v1/refunds",
                                    StripeHeaders(cfg, idempotency), BuildForm(f));
    if (resp.status == 0) { error = resp.error; return false; }
    if (!resp.ok()) { error = StripeErrorFromBody(resp.body, resp.status); return false; }
    try {
        json j = json::parse(resp.body);
        std::string status = JsonStr(j, "status");
        if (status == "failed" || status == "canceled") {
            error = "stripe refund " + status;
            return false;
        }
    } catch (...) {
        // HTTP 2xx with an unparseable body: treat as accepted; the
        // charge.refunded webhook / polling reconciles the outcome.
    }
    return true;
}

bool StripeCancel(const Config& cfg, const Invoice& inv, std::string& error) {
    error.clear();
    if (cfg.stripe_secret_key.empty()) {
        error = "stripe secret key not configured";
        return false;
    }
    if (inv.provider_ref.empty()) {
        error = "stripe session id (provider_ref) is empty";
        return false;
    }
    HttpResponse resp = HttpRequest(
        "POST",
        cfg.StripeBaseUrl() + "/v1/checkout/sessions/" +
            UrlEncodeSegment(inv.provider_ref) + "/expire",
        StripeHeaders(cfg, ""), "");
    if (resp.status == 0) { error = resp.error; return false; }
    if (!resp.ok()) { error = StripeErrorFromBody(resp.body, resp.status); return false; }
    return true;
}

// ========================== NOWPayments ==========================

std::string BuildNowPaymentsBody(const Config& cfg, const Invoice& inv) {
    (void)cfg; // no ipn_callback_url config field exists; see below
    json body;
    std::string currency = Upper(Trim(inv.currency));
    if (currency.empty()) currency = "USD";
    // price_amount is a JSON number in major units (10.50 USD, 10000 IDR).
    body["price_amount"] = json::parse(FormatMinor(inv.amount, currency));
    body["price_currency"] = Lower(currency);
    std::string pay_currency = Lower(Trim(inv.channel));
    if (!pay_currency.empty()) body["pay_currency"] = pay_currency;
    if (!inv.order_id.empty()) body["order_id"] = inv.order_id;
    std::string description = !inv.description.empty() ? inv.description
                                                       : inv.reference;
    if (!description.empty()) body["order_description"] = description;
    // ipn_callback_url intentionally omitted: there is no config field
    // for the public webhook URL in this slice. The owner must set the
    // IPN callback in the NOWPayments dashboard (or the integrator adds
    // a config field); status polling covers reconciliation meanwhile.
    return body.dump();
}

CreateResult ParseNowPaymentsCreate(const std::string& json_body) {
    CreateResult r;
    try {
        json j = json::parse(json_body);
        if (Has(j, "message") && JsonIdStr(j, "payment_id").empty()) {
            r.error = NowPaymentsErrorFromBody(json_body, 0);
            return r;
        }
        r.provider_ref = JsonIdStr(j, "payment_id");
        std::string pay_address = JsonStr(j, "pay_address");
        std::string pay_currency = Upper(JsonStr(j, "pay_currency"));
        std::string pay_amount = JsonDecimal(j, "pay_amount");
        r.instruction_type = InstructionType::CryptoAddress;
        r.instruction_value = pay_address;
        r.instruction_label = pay_currency;
        if (!pay_amount.empty()) {
            if (!r.instruction_label.empty()) r.instruction_label += " ";
            r.instruction_label += pay_amount;
        }
        // checkout_url stays empty: the player pays the address directly.
        std::string expiry = JsonStr(j, "expiration_estimate_date");
        if (!expiry.empty()) r.expires_at = ParseIso8601(expiry);
        r.success = !r.provider_ref.empty() && !pay_address.empty();
        if (!r.success) r.error = "nowpayments create missing payment_id/pay_address";
    } catch (const std::exception& e) {
        r.error = std::string("nowpayments parse: ") + e.what();
    }
    return r;
}

StatusResult ParseNowPaymentsStatus(const std::string& json_body,
                                    const std::string& currency) {
    StatusResult r;
    try {
        json j = json::parse(json_body);
        if (Has(j, "message") && JsonStr(j, "payment_status").empty()) {
            r.error = NowPaymentsErrorFromBody(json_body, 0);
            return r;
        }
        std::string payment_status = JsonStr(j, "payment_status");
        r.status = NowPaymentsStatusFromString(payment_status);
        FillNowPaymentsAmount(j, currency, r.amount, r.currency);
        r.success = r.status != Status::None;
        if (!r.success) r.error = "unknown nowpayments payment_status: " + payment_status;
    } catch (const std::exception& e) {
        r.error = std::string("nowpayments parse: ") + e.what();
    }
    return r;
}

bool VerifyNowPaymentsSignature(const std::string& raw_body,
                                const std::string& sig_header,
                                const std::string& ipn_secret) {
    if (ipn_secret.empty()) return false;
    std::string given = Lower(Trim(sig_header));
    if (given.empty()) return false;
    json j;
    try {
        j = json::parse(raw_body);
    } catch (...) {
        return false;
    }
    if (!j.is_object()) return false;
    for (bool array_as_object : {false, true}) {
        std::string canonical;
        AppendSortedJson(j, canonical, array_as_object);
        std::string expected = HmacSha512Hex(ipn_secret, canonical);
        if (!expected.empty() && ConstantTimeEqual(expected, given)) return true;
    }
    return false;
}

WebhookResult ParseNowPaymentsWebhook(const std::string& json_body) {
    WebhookResult r;
    try {
        json j = json::parse(json_body);
        r.order_id = JsonStr(j, "order_id");
        r.provider_ref = JsonIdStr(j, "payment_id");
        std::string payment_status = JsonStr(j, "payment_status");
        r.status = NowPaymentsStatusFromString(payment_status);
        FillNowPaymentsAmount(j, "", r.amount, r.currency);
        // No provider event id in IPN payloads; the status machine
        // already makes duplicate deliveries harmless.
        if (r.status == Status::None)
            r.error = "unknown nowpayments payment_status: " + payment_status;
    } catch (const std::exception& e) {
        r.error = std::string("nowpayments webhook parse: ") + e.what();
    }
    return r;
}

CreateResult NowPaymentsCreate(const Config& cfg, const Invoice& inv) {
    CreateResult r;
    if (cfg.nowpayments_api_key.empty()) {
        r.error = "nowpayments api key not configured";
        return r;
    }
    if (inv.amount <= 0) { r.error = "nowpayments amount must be positive"; return r; }
    if (CurrencyExponent(Upper(Trim(inv.currency))) < 0) {
        r.error = "unsupported currency: " + inv.currency;
        return r;
    }
    HttpResponse resp = HttpRequest("POST", cfg.NowPaymentsBaseUrl() + "/v1/payment",
                                    NowPaymentsHeaders(cfg),
                                    BuildNowPaymentsBody(cfg, inv));
    if (resp.status == 0) { r.error = resp.error; return r; }
    r = ParseNowPaymentsCreate(resp.body);
    if (!r.success && r.error.empty())
        r.error = NowPaymentsErrorFromBody(resp.body, resp.status);
    return r;
}

StatusResult NowPaymentsGetStatus(const Config& cfg, const Invoice& inv) {
    StatusResult r;
    if (cfg.nowpayments_api_key.empty()) {
        r.error = "nowpayments api key not configured";
        return r;
    }
    if (inv.provider_ref.empty()) {
        r.error = "nowpayments payment id (provider_ref) is empty";
        return r;
    }
    HttpResponse resp = HttpRequest(
        "GET",
        cfg.NowPaymentsBaseUrl() + "/v1/payment/" +
            UrlEncodeSegment(inv.provider_ref),
        NowPaymentsHeaders(cfg), "");
    if (resp.status == 0) { r.error = resp.error; return r; }
    r = ParseNowPaymentsStatus(resp.body, inv.currency);
    if (!r.success && r.error.empty())
        r.error = NowPaymentsErrorFromBody(resp.body, resp.status);
    return r;
}

} // namespace qris
