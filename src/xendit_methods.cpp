// Xendit all-channel adapter (samp-payment): Payments API v3
// POST /v3/payment_requests (api-version 2024-11-11, Basic auth with the
// secret key as username), plus the hosted all-methods checkout via the
// Invoice API POST /v2/invoices for Method::HostedCheckout.
//
// Channel codes are the v3 codes from docs.xendit.co (available payment
// methods / per-channel pages / "Migrate Direct per-Method APIs to
// Payments API"), NOT the legacy per-channel codes:
//   QRIS                     QRIS
//   VirtualAccount           <BANK>_VIRTUAL_ACCOUNT (BCA, BNI, BRI,
//                            MANDIRI, PERMATA, BSI, BJB, CIMB, BSS =
//                            Sahabat Sampoerna, BNC, MUAMALAT, DBS, INA).
//                            No Danamon VA is documented by Xendit.
//   EWallet                  OVO, DANA, LINKAJA, SHOPEEPAY, ASTRAPAY,
//                            JENIUSPAY, GOPAY (one-time)
//   RetailOutlet             ALFAMART, INDOMARET
//                            (type REUSABLE_PAYMENT_CODE per migration doc)
//   Card                     CARDS + payment_token_id (frontend token;
//                            this plugin never sees PAN/card_details)
//   PayLater                 AKULAKU, KREDIVO
//   DirectDebit              BRI_DIRECT_DEBIT / MANDIRI_DIRECT_DEBIT /
//                            BCA_DIRECT_DEBIT + payment_token_id from the
//                            account-linking flow (POST /v3/payment_tokens,
//                            done outside this plugin)
//   HostedCheckout           POST /v2/invoices -> invoice_url
//
// Every channel still has to be activated on the Xendit account
// (Dashboard > Configuration > Payment Methods); several are
// non-instant / eligibility-gated (e.g. BCA VA, cards, direct debit,
// paylater). A create against an inactive channel fails at the gateway
// and is surfaced as CreateResult.error.
//
// Amounts: inv.amount is minor units. IDR (exponent 0) is sent as the
// whole-rupiah integer Xendit expects; other currencies (CARDS /
// hosted invoice only — the ID channels above are IDR-only) are sent
// as a decimal number via FormatMinor.
#include "pay_providers.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>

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

// "bca", "BCA", "bca-va", "ID_DANA" -> "BCA" / "DANA" style input key.
std::string NormalizeChannel(const std::string& in) {
    std::string s;
    for (char c : in) {
        if (c == ' ' || c == '-' || c == '.') s += '_';
        else s += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    while (!s.empty() && s.front() == '_') s.erase(s.begin());
    while (!s.empty() && s.back() == '_') s.pop_back();
    if (s.rfind("ID_", 0) == 0) s = s.substr(3); // legacy ewallet prefix
    return s;
}

struct ChannelInfo {
    std::string code;  // v3 channel_code
    std::string label; // display label for instruction_label
};

// Resolve inv.method + inv.channel to a v3 channel_code. Returns false
// (+ error) for unsupported combinations. HostedCheckout has no
// channel_code (invoice API); code stays empty.
bool ResolveChannel(const Invoice& inv, ChannelInfo& out, std::string& error) {
    std::string ch = NormalizeChannel(inv.channel);
    auto strip_suffix = [&ch](const char* suffix) {
        std::string suf(suffix);
        if (ch.size() > suf.size() &&
            ch.compare(ch.size() - suf.size(), suf.size(), suf) == 0)
            ch = ch.substr(0, ch.size() - suf.size());
    };

    switch (inv.method) {
        case Method::Qris:
            if (!ch.empty() && ch != "QRIS" && ch != "QR") {
                error = "xendit qris channel must be QRIS, got " + inv.channel;
                return false;
            }
            out = {"QRIS", "QRIS"};
            return true;

        case Method::VirtualAccount:
        case Method::BankTransfer: { // Xendit bank transfer == VA
            strip_suffix("_VIRTUAL_ACCOUNT");
            strip_suffix("_VA");
            struct Va { const char* key; const char* code; const char* label; };
            static const Va kVas[] = {
                {"BCA", "BCA_VIRTUAL_ACCOUNT", "BCA Virtual Account"},
                {"BNI", "BNI_VIRTUAL_ACCOUNT", "BNI Virtual Account"},
                {"BRI", "BRI_VIRTUAL_ACCOUNT", "BRI Virtual Account"},
                {"MANDIRI", "MANDIRI_VIRTUAL_ACCOUNT", "Mandiri Virtual Account"},
                {"PERMATA", "PERMATA_VIRTUAL_ACCOUNT", "Permata Virtual Account"},
                {"BSI", "BSI_VIRTUAL_ACCOUNT", "BSI Virtual Account"},
                {"BJB", "BJB_VIRTUAL_ACCOUNT", "BJB Virtual Account"},
                {"CIMB", "CIMB_VIRTUAL_ACCOUNT", "CIMB Niaga Virtual Account"},
                {"CIMB_NIAGA", "CIMB_VIRTUAL_ACCOUNT", "CIMB Niaga Virtual Account"},
                {"BSS", "BSS_VIRTUAL_ACCOUNT", "Bank Sahabat Sampoerna Virtual Account"},
                {"SAHABAT_SAMPOERNA", "BSS_VIRTUAL_ACCOUNT", "Bank Sahabat Sampoerna Virtual Account"},
                {"BNC", "BNC_VIRTUAL_ACCOUNT", "BNC Virtual Account"},
                {"MUAMALAT", "MUAMALAT_VIRTUAL_ACCOUNT", "Muamalat Virtual Account"},
                {"DBS", "DBS_VIRTUAL_ACCOUNT", "DBS Virtual Account"},
                {"INA", "INA_VIRTUAL_ACCOUNT", "INA Virtual Account"},
            };
            for (const auto& va : kVas)
                if (ch == va.key) { out = {va.code, va.label}; return true; }
            error = "unsupported xendit virtual account channel: " + inv.channel +
                    " (supported: BCA BNI BRI MANDIRI PERMATA BSI BJB CIMB "
                    "SAHABAT_SAMPOERNA/BSS BNC MUAMALAT DBS INA; "
                    "Xendit documents no Danamon VA)";
            return false;
        }

        case Method::EWallet: {
            if (ch == "SHOPEE_PAY" || ch == "SHOPEE") ch = "SHOPEEPAY";
            if (ch == "LINK_AJA") ch = "LINKAJA";
            if (ch == "JENIUS_PAY" || ch == "JENIUS") ch = "JENIUSPAY";
            if (ch == "ASTRA_PAY") ch = "ASTRAPAY";
            struct Ew { const char* code; const char* label; };
            static const Ew kEws[] = {
                {"OVO", "OVO"}, {"DANA", "DANA"}, {"LINKAJA", "LinkAja"},
                {"SHOPEEPAY", "ShopeePay"}, {"ASTRAPAY", "AstraPay"},
                {"JENIUSPAY", "JeniusPay"}, {"GOPAY", "GoPay"},
            };
            for (const auto& ew : kEws)
                if (ch == ew.code) { out = {ew.code, ew.label}; return true; }
            error = "unsupported xendit ewallet channel: " + inv.channel +
                    " (supported: OVO DANA LINKAJA SHOPEEPAY ASTRAPAY "
                    "JENIUSPAY GOPAY)";
            return false;
        }

        case Method::RetailOutlet:
            if (ch == "ALFAMART") { out = {"ALFAMART", "Alfamart"}; return true; }
            if (ch == "INDOMARET") { out = {"INDOMARET", "Indomaret"}; return true; }
            error = "unsupported xendit retail channel: " + inv.channel +
                    " (supported: ALFAMART INDOMARET)";
            return false;

        case Method::Card:
            if (!ch.empty() && ch != "CARDS" && ch != "CARD" &&
                ch != "CREDIT_CARD" && ch != "DEBIT_CARD") {
                error = "xendit card channel must be CARDS, got " + inv.channel;
                return false;
            }
            out = {"CARDS", "Card"};
            return true;

        case Method::PayLater:
            if (ch == "AKULAKU") { out = {"AKULAKU", "Akulaku"}; return true; }
            if (ch == "KREDIVO") { out = {"KREDIVO", "Kredivo"}; return true; }
            error = "unsupported xendit paylater channel: " + inv.channel +
                    " (supported: AKULAKU KREDIVO)";
            return false;

        case Method::DirectDebit: {
            strip_suffix("_DIRECT_DEBIT");
            if (ch == "BCA_ONEKLIK" || ch == "BCA_KLIKPAY" || ch == "ONEKLIK" ||
                ch == "KLIKPAY")
                ch = "BCA";
            if (ch == "BRI") { out = {"BRI_DIRECT_DEBIT", "BRI Direct Debit"}; return true; }
            if (ch == "MANDIRI") { out = {"MANDIRI_DIRECT_DEBIT", "Mandiri Direct Debit"}; return true; }
            if (ch == "BCA") { out = {"BCA_DIRECT_DEBIT", "BCA Direct Debit"}; return true; }
            error = "unsupported xendit direct debit channel: " + inv.channel +
                    " (supported: BRI MANDIRI BCA, each needs a linked "
                    "payment_token_id)";
            return false;
        }

        case Method::HostedCheckout:
            out = {"", "Xendit Checkout"};
            return true;

        case Method::MandiriBill:
            error = "xendit has no Mandiri bill payment; use VirtualAccount "
                    "channel MANDIRI";
            return false;

        default:
            error = "method not supported by xendit";
            return false;
    }
}

std::string LabelForCode(const std::string& code) {
    if (code.empty()) return "";
    Invoice probe;
    probe.channel = code;
    ChannelInfo info;
    std::string err;
    for (Method m : {Method::VirtualAccount, Method::EWallet,
                     Method::RetailOutlet, Method::Card, Method::PayLater,
                     Method::DirectDebit, Method::Qris}) {
        probe.method = m;
        if (ResolveChannel(probe, info, err) && info.code == code)
            return info.label;
    }
    return code;
}

std::string SuccessUrl(const Config& cfg, const Invoice& inv) {
    return inv.success_url.empty() ? cfg.checkout_success_url : inv.success_url;
}
std::string CancelUrl(const Config& cfg, const Invoice& inv) {
    return inv.cancel_url.empty() ? cfg.checkout_cancel_url : inv.cancel_url;
}

// Xendit amount: integer for exponent-0 currencies (IDR), decimal
// number otherwise. Built via parse so no float rounding sneaks in.
json AmountJson(const Invoice& inv) {
    if (CurrencyExponent(inv.currency) == 0) return json(inv.amount);
    return json::parse(FormatMinor(inv.amount, inv.currency));
}

void AddCustomer(json& body, const Invoice& inv) {
    if (inv.customer_name.empty() && inv.customer_email.empty() &&
        inv.customer_phone.empty())
        return;
    json customer;
    customer["reference_id"] = inv.order_id;
    customer["type"] = "INDIVIDUAL";
    if (!inv.customer_name.empty())
        customer["individual_detail"] = {{"given_names", inv.customer_name}};
    if (!inv.customer_email.empty()) customer["email"] = inv.customer_email;
    if (!inv.customer_phone.empty())
        customer["mobile_number"] = inv.customer_phone;
    body["customer"] = customer;
}

void AddReturnUrls(json& props, const Config& cfg, const Invoice& inv) {
    props["success_return_url"] = SuccessUrl(cfg, inv);
    props["failure_return_url"] = CancelUrl(cfg, inv);
}

std::string CustomerNameOr(const Invoice& inv, const char* fallback) {
    if (!inv.customer_name.empty()) return inv.customer_name;
    if (!inv.reference.empty()) return inv.reference;
    return fallback;
}

Headers BasicAuthHeaders(const std::string& key) {
    return {{"Authorization", "Basic " + Base64Encode(key + ":")},
            {"Content-Type", "application/json"},
            {"Accept", "application/json"}};
}

std::string ErrorFromBody(const std::string& body, int http_status) {
    try {
        json j = json::parse(body);
        std::string msg = JsonStr(j, "message");
        std::string code = JsonStr(j, "error_code");
        if (msg.empty() && Has(j, "errors") && j["errors"].is_array() &&
            !j["errors"].empty()) {
            const json& e = j["errors"][0];
            msg = JsonStr(e, "message");
            if (code.empty()) code = JsonStr(e, "code");
        }
        if (!msg.empty())
            return code.empty() ? msg : code + ": " + msg;
        if (!code.empty()) return code;
    } catch (...) {}
    return "xendit HTTP " + std::to_string(http_status);
}

} // namespace

std::string BuildXenditBody(const Config& cfg, const Invoice& inv,
                            int expiry_seconds, std::string& error) {
    error.clear();
    if (inv.order_id.empty()) { error = "xendit: order_id required"; return ""; }
    if (inv.amount <= 0) { error = "xendit: amount must be > 0"; return ""; }
    std::string currency = inv.currency.empty() ? "IDR" : inv.currency;
    if (CurrencyExponent(currency) < 0) {
        error = "xendit: unknown currency " + currency;
        return "";
    }
    ChannelInfo ch;
    if (!ResolveChannel(inv, ch, error)) return "";

    // ID channels are IDR-only; CARDS and the hosted invoice accept
    // other currencies on accounts enabled for them.
    bool idr_only = inv.method != Method::Card &&
                    inv.method != Method::HostedCheckout;
    if (idr_only && currency != "IDR") {
        error = "xendit channel " + ch.code + " is IDR-only, got " + currency;
        return "";
    }

    int64_t expires_epoch = expiry_seconds > 0
        ? static_cast<int64_t>(std::time(nullptr)) + expiry_seconds
        : 0;

    // ---- Hosted checkout: Invoice API (all enabled methods) ----
    if (inv.method == Method::HostedCheckout) {
        json body;
        body["external_id"] = inv.order_id;
        body["amount"] = AmountJson(inv);
        body["currency"] = currency;
        if (!inv.description.empty()) body["description"] = inv.description;
        if (!inv.customer_email.empty())
            body["payer_email"] = inv.customer_email;
        if (!inv.customer_name.empty() || !inv.customer_email.empty() ||
            !inv.customer_phone.empty()) {
            json customer;
            if (!inv.customer_name.empty())
                customer["given_names"] = inv.customer_name;
            if (!inv.customer_email.empty())
                customer["email"] = inv.customer_email;
            if (!inv.customer_phone.empty())
                customer["mobile_number"] = inv.customer_phone;
            body["customer"] = customer;
        }
        body["success_redirect_url"] = SuccessUrl(cfg, inv);
        body["failure_redirect_url"] = CancelUrl(cfg, inv);
        if (expiry_seconds > 0) body["invoice_duration"] = expiry_seconds;
        body["should_send_email"] = false;
        return body.dump();
    }

    // ---- Payments API v3 ----
    json body;
    body["reference_id"] = inv.order_id;
    // Retail payment codes are REUSABLE_PAYMENT_CODE even for a fixed
    // amount (migration doc); everything else here is a one-time PAY.
    body["type"] = inv.method == Method::RetailOutlet
                       ? "REUSABLE_PAYMENT_CODE"
                       : "PAY";
    body["country"] = "ID";
    body["currency"] = currency;
    body["request_amount"] = AmountJson(inv);
    body["capture_method"] = "AUTOMATIC";
    body["channel_code"] = ch.code;
    if (!inv.description.empty()) body["description"] = inv.description;
    if (!inv.reference.empty())
        body["metadata"] = {{"reference", inv.reference}};

    json props = json::object();
    switch (inv.method) {
        case Method::Qris:
            if (expires_epoch > 0) props["expires_at"] = Iso8601Utc(expires_epoch);
            break;

        case Method::VirtualAccount:
        case Method::BankTransfer: {
            // v3 name field is display_name; customer_name is the v2
            // name and still accepted in channel_properties schemas.
            std::string name = CustomerNameOr(inv, "Customer");
            props["display_name"] = name;
            props["customer_name"] = name;
            if (expires_epoch > 0) props["expires_at"] = Iso8601Utc(expires_epoch);
            if (!inv.success_url.empty())
                props["success_return_url"] = inv.success_url;
            break;
        }

        case Method::EWallet: {
            AddReturnUrls(props, cfg, inv);
            props["cancel_return_url"] = CancelUrl(cfg, inv);
            if (!inv.customer_phone.empty())
                props["mobile_number"] = inv.customer_phone;
            if (ch.code == "OVO" && inv.customer_phone.empty()) {
                error = "xendit OVO requires customer_phone (mobile_number, "
                        "E.164 e.g. +62812...)";
                return "";
            }
            // JeniusPay identifies the payer by $cashtag; token_id is
            // the only free-form payer field on the invoice, so it
            // carries the cashtag for this channel.
            if (ch.code == "JENIUSPAY" && !inv.token_id.empty())
                props["cashtag"] = inv.token_id;
            AddCustomer(body, inv);
            break;
        }

        case Method::RetailOutlet:
            props["customer_name"] = CustomerNameOr(inv, "Customer");
            if (expires_epoch > 0) props["expires_at"] = Iso8601Utc(expires_epoch);
            break;

        case Method::Card:
            if (inv.token_id.empty()) {
                error = "xendit CARDS requires token_id (payment_token_id "
                        "from the frontend; PAN is never accepted)";
                return "";
            }
            body["payment_token_id"] = inv.token_id;
            AddReturnUrls(props, cfg, inv);
            AddCustomer(body, inv);
            break;

        case Method::PayLater:
            AddReturnUrls(props, cfg, inv);
            props["cancel_return_url"] = CancelUrl(cfg, inv);
            if (!inv.customer_phone.empty())
                props["mobile_number"] = inv.customer_phone;
            AddCustomer(body, inv);
            break;

        case Method::DirectDebit:
            if (inv.token_id.empty()) {
                error = "xendit direct debit requires token_id "
                        "(payment_token_id from account linking via "
                        "POST /v3/payment_tokens)";
                return "";
            }
            body["payment_token_id"] = inv.token_id;
            AddReturnUrls(props, cfg, inv);
            if (!inv.customer_phone.empty()) {
                props["account_mobile_number"] = inv.customer_phone;
                props["mobile_number"] = inv.customer_phone;
            }
            if (!inv.customer_email.empty())
                props["email"] = inv.customer_email;
            AddCustomer(body, inv);
            break;

        default:
            break;
    }
    if (!props.empty()) body["channel_properties"] = props;
    return body.dump();
}

CreateResult ParseXenditCreateGeneric(const std::string& json_body,
                                      const Invoice& inv) {
    CreateResult r;
    ChannelInfo expected;
    std::string resolve_err;
    bool have_expected = ResolveChannel(inv, expected, resolve_err);
    if (have_expected) r.instruction_label = expected.label;

    try {
        json j = json::parse(json_body);
        if (Has(j, "error_code") || Has(j, "errors")) {
            r.error = ErrorFromBody(json_body, 0);
            return r;
        }

        std::string status = JsonStr(j, "status");
        std::string channel_code = JsonStr(j, "channel_code");
        if (!channel_code.empty())
            r.instruction_label = LabelForCode(channel_code);

        // Hosted invoice response.
        std::string invoice_url = JsonStr(j, "invoice_url");
        if (!invoice_url.empty() || inv.method == Method::HostedCheckout) {
            r.provider_ref = JsonStr(j, "id");
            r.checkout_url = invoice_url;
            r.instruction_type = InstructionType::RedirectUrl;
            r.instruction_value = invoice_url;
            if (r.instruction_label.empty())
                r.instruction_label = "Xendit Checkout";
            r.expires_at = ParseIso8601(JsonStr(j, "expiry_date"));
            if (r.expires_at == 0)
                r.expires_at = ParseIso8601(JsonStr(j, "expires_at"));
            r.success = !r.provider_ref.empty() && !invoice_url.empty() &&
                        status != "EXPIRED";
            if (!r.success && r.error.empty())
                r.error = "xendit invoice create missing id/invoice_url";
            return r;
        }

        r.provider_ref = JsonStr(j, "payment_request_id");
        if (r.provider_ref.empty()) r.provider_ref = JsonStr(j, "id");
        r.capture_id = JsonStr(j, "latest_payment_id");
        if (r.capture_id.empty()) r.capture_id = JsonStr(j, "payment_id");

        // Expiry: top level, then channel_properties.
        r.expires_at = ParseIso8601(JsonStr(j, "expires_at"));
        if (r.expires_at == 0 && Has(j, "channel_properties"))
            r.expires_at =
                ParseIso8601(JsonStr(j["channel_properties"], "expires_at"));

        auto set_instruction = [&r](InstructionType type,
                                    const std::string& value) {
            if (value.empty() || r.instruction_type != InstructionType::None)
                return;
            r.instruction_type = type;
            r.instruction_value = value;
        };

        // channel_properties echoed in the response (VA number / retail
        // payment code / QR string live here on some shapes).
        auto scan_props = [&](const json& p) {
            if (!p.is_object()) return;
            set_instruction(InstructionType::VaNumber,
                            JsonStr(p, "virtual_account_number"));
            set_instruction(InstructionType::VaNumber,
                            JsonStr(p, "account_number"));
            set_instruction(InstructionType::PaymentCode,
                            JsonStr(p, "payment_code"));
            std::string qr = JsonStr(p, "qr_string");
            if (qr.empty()) qr = JsonStr(p, "qr_checkout_string");
            if (!qr.empty() && r.qr_string.empty()) r.qr_string = qr;
            if (r.expires_at == 0)
                r.expires_at = ParseIso8601(JsonStr(p, "expires_at"));
        };
        if (Has(j, "channel_properties")) scan_props(j["channel_properties"]);

        // Legacy payment_method nesting (v2 shapes), defensively.
        if (Has(j, "payment_method") && j["payment_method"].is_object()) {
            const json& pm = j["payment_method"];
            for (const char* key : {"virtual_account", "ewallet",
                                    "over_the_counter", "qr_code", "card",
                                    "direct_debit", "paylater"}) {
                if (Has(pm, key) && pm[key].is_object() &&
                    Has(pm[key], "channel_properties"))
                    scan_props(pm[key]["channel_properties"]);
            }
            if (Has(pm, "channel_properties"))
                scan_props(pm["channel_properties"]);
        }

        // Top-level instruction fields.
        set_instruction(InstructionType::VaNumber,
                        JsonStr(j, "virtual_account_number"));
        set_instruction(InstructionType::VaNumber,
                        JsonStr(j, "account_number"));
        set_instruction(InstructionType::PaymentCode,
                        JsonStr(j, "payment_code"));
        if (r.qr_string.empty()) r.qr_string = JsonStr(j, "qr_string");
        if (r.qr_string.empty())
            r.qr_string = JsonStr(j, "qr_checkout_string");

        // actions[]: v3 {type, descriptor, value}; descriptors are
        // QR_STRING / VIRTUAL_ACCOUNT_NUMBER / PAYMENT_CODE / WEB_URL /
        // DEEPLINK_URL / VALIDATE_OTP / ... Legacy ewallet actions are
        // an object with *_checkout_url fields.
        std::string web_url, deeplink_url;
        if (Has(j, "actions") && j["actions"].is_array()) {
            for (const auto& a : j["actions"]) {
                std::string descriptor = JsonStr(a, "descriptor");
                std::string type = JsonStr(a, "type");
                std::string action = JsonStr(a, "action");
                std::string value = JsonStr(a, "value");
                if (value.empty()) value = JsonStr(a, "url");
                if (r.qr_string.empty())
                    r.qr_string = JsonStr(a, "qr_checkout_string");
                if (value.empty()) continue;
                if (descriptor == "QR_STRING" || action == "QR_STRING") {
                    if (r.qr_string.empty()) r.qr_string = value;
                } else if (descriptor == "VIRTUAL_ACCOUNT_NUMBER") {
                    set_instruction(InstructionType::VaNumber, value);
                } else if (descriptor == "PAYMENT_CODE") {
                    set_instruction(InstructionType::PaymentCode, value);
                } else if (descriptor == "DEEPLINK_URL" ||
                           action == "DEEPLINK") {
                    if (deeplink_url.empty()) deeplink_url = value;
                } else if (descriptor == "WEB_URL" || action == "WEB_URL" ||
                           type == "REDIRECT_CUSTOMER") {
                    if (web_url.empty()) web_url = value;
                } else if (type == "PRESENT_TO_CUSTOMER") {
                    // Unknown present-to-customer descriptor: classify
                    // by the method we asked for.
                    if (inv.method == Method::VirtualAccount ||
                        inv.method == Method::BankTransfer)
                        set_instruction(InstructionType::VaNumber, value);
                    else if (inv.method == Method::RetailOutlet)
                        set_instruction(InstructionType::PaymentCode, value);
                    else if (inv.method == Method::Qris && r.qr_string.empty())
                        r.qr_string = value;
                }
                // VALIDATE_OTP / RESEND_OTP / CAPTURE_PAYMENT: no
                // player-facing instruction; status/webhook drives it.
            }
        } else if (Has(j, "actions") && j["actions"].is_object()) {
            const json& a = j["actions"];
            web_url = JsonStr(a, "mobile_web_checkout_url");
            if (web_url.empty()) web_url = JsonStr(a, "desktop_web_checkout_url");
            deeplink_url = JsonStr(a, "mobile_deeplink_checkout_url");
            if (r.qr_string.empty())
                r.qr_string = JsonStr(a, "qr_checkout_string");
        }

        if (!r.qr_string.empty()) {
            r.instruction_type = InstructionType::QrString;
            r.instruction_value = r.qr_string;
        }
        if (!web_url.empty()) {
            r.checkout_url = web_url;
            if (inv.method == Method::Qris && r.qr_url.empty())
                r.qr_url = web_url;
            set_instruction(InstructionType::RedirectUrl, web_url);
        }
        if (!deeplink_url.empty()) {
            if (r.checkout_url.empty()) r.checkout_url = deeplink_url;
            set_instruction(InstructionType::Deeplink, deeplink_url);
        }

        bool terminal_bad = status == "FAILED" || status == "EXPIRED" ||
                            status == "CANCELLED" || status == "CANCELED" ||
                            status == "VOIDED";
        // VA / retail / QRIS / paylater are useless without the
        // instruction the player must act on. EWallet (OVO push),
        // Card and DirectDebit can legitimately complete with no
        // action (synchronous SUCCEEDED / AWAITING_CAPTURE / OTP).
        bool needs_instruction =
            inv.method == Method::VirtualAccount ||
            inv.method == Method::BankTransfer ||
            inv.method == Method::RetailOutlet ||
            inv.method == Method::Qris || inv.method == Method::PayLater;
        r.success = !r.provider_ref.empty() && !terminal_bad &&
                    (!needs_instruction ||
                     r.instruction_type != InstructionType::None);
        if (!r.success && r.error.empty()) {
            if (terminal_bad)
                r.error = "xendit payment request status " + status;
            else if (r.provider_ref.empty())
                r.error = "xendit create missing payment_request_id";
            else
                r.error = "xendit create missing payment instruction";
        }
    } catch (const std::exception& e) {
        r.success = false;
        r.error = std::string("xendit parse: ") + e.what();
    }
    return r;
}

CreateResult XenditCreateGeneric(const Config& cfg, const Invoice& inv,
                                 int expiry_seconds) {
    std::string error;
    std::string body = BuildXenditBody(cfg, inv, expiry_seconds, error);
    if (body.empty()) {
        CreateResult r;
        r.error = error;
        return r;
    }
    Headers headers = BasicAuthHeaders(cfg.xendit_secret_key);
    headers.push_back({"Idempotency-key", inv.order_id});
    std::string url;
    if (inv.method == Method::HostedCheckout) {
        // Invoice API: no api-version header (that is Payments API v3).
        url = cfg.XenditBaseUrl() + "/v2/invoices";
    } else {
        headers.push_back({"api-version", "2024-11-11"});
        url = cfg.XenditBaseUrl() + "/v3/payment_requests";
    }
    HttpResponse resp = HttpRequest("POST", url, headers, body);
    if (resp.status == 0) {
        CreateResult r;
        r.error = resp.error;
        return r;
    }
    CreateResult r = ParseXenditCreateGeneric(resp.body, inv);
    if (!r.success && (r.error.empty() || !resp.ok()))
        r.error = ErrorFromBody(resp.body, resp.status);
    return r;
}

} // namespace qris
