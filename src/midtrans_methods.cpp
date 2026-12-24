// Midtrans all-methods adapter: classic Core API /v2/charge + Snap hosted
// checkout. Shapes follow docs.midtrans.com (checked 2026-12-24):
//   docs/coreapi-core-api-bank-transfer-integration (VA + Mandiri Bill)
//   docs/coreapi-e-money-integration (GoPay), reference/shopeepay-1,
//   reference/ewallet-ovo, docs/coreapi-over-the-counter-payment-integration,
//   docs/coreapi-cardless-credit-payment-integration (Akulaku/Kredivo),
//   docs/coreapi-card-payment-integration (credit_card token_id + 3DS),
//   reference/request-body-json-parameter + reference/json-objects (Snap).
//
// Availability notes (production; sandbox Core API is on by default, prod
// Core API needs an activation request to Midtrans):
//   * Classic Core API charge: QRIS, VA bca/bni/bri/permata/cimb, Mandiri
//     Bill (echannel), GoPay, ShopeePay, OVO, cstore, Akulaku, Kredivo,
//     credit_card. Each payment method must also be activated on the
//     merchant account.
//   * NOT in classic Core API charge -> BuildMidtransChargeBody returns a
//     "use snap" error and MidtransCreateGeneric routes via Snap instead:
//       - DANA (Snap enabled_payments=dana, or BI-SNAP direct-debit API)
//       - VA danamon/bsi/seabank/saqu (Snap *_va, or BI-SNAP transfer-va;
//         docs: Danamon VA "only via BI-SNAP version of Core API")
//       - VA "other" banks (Snap other_va masking; needs an open-loop VA
//         active + Snap Preference "Other Bank/ATM Bank Processor" config)
//   * Alfamidi and DAN+DAN have no own cstore store value: docs say the
//     Alfamart payment code is payable at the whole Alfamart group
//     (Alfamart, Alfamidi, DAN+DAN), so those channels map to
//     store="alfamart".
//   * OVO charge needs ovo.payer_phone_number and ignores custom expiry
//     (fixed 65s window); the response carries no URL/code, the customer
//     approves in the OVO app.
#include "pay_providers.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

#include "http_client.hpp"
#include "json.hpp"

using nlohmann::json;
// nlohmann/json 3.5 (vendored) has no contains()
static bool Has(const json& j, const char* k) {
    return j.is_object() && j.find(k) != j.end();
}

namespace qris {
namespace {

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Normalized channel code: lowercase, trimmed, spaces/underscores -> '-'
// only where that helps ("dan dan" -> "dan-dan"); keep '+' for "dan+dan".
std::string Channel(const Invoice& inv) { return Lower(Trim(inv.channel)); }

std::string Trunc(const std::string& s, size_t n) {
    return s.size() <= n ? s : s.substr(0, n);
}

std::string JsonStr(const json& j, const char* key) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

Headers BasicAuthHeaders(const std::string& key) {
    return {{"Authorization", "Basic " + Base64Encode(key + ":")},
            {"Content-Type", "application/json"},
            {"Accept", "application/json"}};
}

std::string StripTrailingSlash(std::string s) {
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

// Shared validation: Midtrans is IDR-only, gross_amount is an integer
// number of rupiah (invoice amount is minor units; IDR exponent is 0).
bool ValidateInvoice(const Invoice& inv, std::string& error) {
    std::string cur = inv.currency.empty() ? "IDR" : inv.currency;
    std::transform(cur.begin(), cur.end(), cur.begin(),
                   [](unsigned char c) { return std::toupper(c); });
    if (cur != "IDR") {
        error = "midtrans only supports IDR, got " + cur;
        return false;
    }
    if (inv.amount <= 0) {
        error = "midtrans amount must be a positive IDR integer";
        return false;
    }
    if (inv.order_id.empty()) {
        error = "midtrans order_id is required";
        return false;
    }
    return true;
}

// transaction_details + customer_details + item_details, shared by the
// Core API charge body and the Snap body. item_details is always sent
// (required for Akulaku; subtotal must equal gross_amount) and
// customer_details is always sent when we know anything about the payer
// (mandatory for Akulaku PayLater per docs).
json BaseBody(const Invoice& inv) {
    json body;
    body["transaction_details"] = {{"order_id", inv.order_id},
                                   {"gross_amount", inv.amount}};

    std::string name = inv.customer_name.empty() ? inv.reference
                                                 : inv.customer_name;
    json customer;
    if (!name.empty()) customer["first_name"] = Trunc(name, 255);
    if (!inv.customer_email.empty())
        customer["email"] = Trunc(inv.customer_email, 255);
    if (!inv.customer_phone.empty())
        customer["phone"] = Trunc(inv.customer_phone, 255);
    if (!customer.empty()) body["customer_details"] = customer;

    std::string item_name = inv.description.empty() ? inv.reference
                                                    : inv.description;
    if (item_name.empty()) item_name = "Payment";
    // Alfamart rejects '|' in item_details.
    std::replace(item_name.begin(), item_name.end(), '|', '-');
    body["item_details"] = json::array(
        {{{"id", "item-1"},
          {"price", inv.amount},
          {"quantity", 1},
          {"name", Trunc(item_name, 50)}}});
    return body;
}

// Return URL for wallet callbacks: per-invoice wins; the config default
// placeholder (example.com) must never override the dashboard finish URL.
std::string ReturnUrl(const Config& cfg, const Invoice& inv) {
    if (!inv.success_url.empty()) return inv.success_url;
    if (!cfg.checkout_success_url.empty() &&
        cfg.checkout_success_url.find("example.com") == std::string::npos)
        return cfg.checkout_success_url;
    return "";
}

std::string CancelUrl(const Config& cfg, const Invoice& inv) {
    if (!inv.cancel_url.empty()) return inv.cancel_url;
    if (!cfg.checkout_cancel_url.empty() &&
        cfg.checkout_cancel_url.find("example.com") == std::string::npos)
        return cfg.checkout_cancel_url;
    return "";
}

bool IsSnapOnlyVa(const std::string& ch) {
    return ch == "danamon" || ch == "bsi" || ch == "seabank" ||
           ch == "saqu" || ch == "other" || ch == "other_va";
}

std::string SnapVaCode(const std::string& ch) {
    if (ch == "other" || ch == "other_va") return "other_va";
    return ch + "_va"; // danamon_va / bsi_va / seabank_va / saqu_va
}

std::string PrettyBank(const std::string& bank) {
    std::string b = Lower(bank);
    if (b == "bca") return "BCA";
    if (b == "bni") return "BNI";
    if (b == "bri") return "BRI";
    if (b == "cimb") return "CIMB Niaga";
    if (b == "permata") return "Permata";
    if (b == "danamon") return "Danamon";
    if (b == "bsi") return "BSI";
    if (b == "seabank") return "SeaBank";
    if (b == "saqu") return "Saqu";
    if (b == "mandiri") return "Mandiri";
    if (b == "other") return "Other Bank";
    return bank;
}

std::string PrettyStore(const std::string& store) {
    std::string s = Lower(store);
    if (s == "indomaret") return "Indomaret";
    if (s == "alfamart") return "Alfamart";
    if (s == "alfamidi") return "Alfamidi";
    if (s == "dan+dan" || s == "dandan" || s == "dan-dan") return "DAN+DAN";
    return store;
}

std::string PrettyPaymentType(const std::string& pt) {
    if (pt == "akulaku") return "Akulaku";
    if (pt == "kredivo") return "Kredivo";
    if (pt == "credit_card") return "Credit Card";
    if (pt == "gopay") return "GoPay";
    if (pt == "shopeepay") return "ShopeePay";
    if (pt == "ovo") return "OVO";
    if (pt == "dana") return "DANA";
    if (pt == "qris") return "QRIS";
    if (pt == "echannel") return "Mandiri Bill Payment";
    return pt;
}

} // namespace

std::string BuildMidtransChargeBody(const Config& cfg, const Invoice& inv,
                                    int expiry_seconds, std::string& error) {
    error.clear();
    if (!ValidateInvoice(inv, error)) return "";
    const std::string ch = Channel(inv);
    json body = BaseBody(inv);
    bool custom_expiry = true; // OVO/card ignore it (see below)

    switch (inv.method) {
        case Method::Qris: {
            std::string acquirer = cfg.midtrans_acquirer;
            if (ch == "gopay") acquirer = "gopay";
            else if (ch == "airpay" || ch == "airpay shopee" ||
                     ch == "shopeepay" || ch == "shopee")
                acquirer = "airpay shopee";
            else if (!ch.empty() && ch != "qris") {
                error = "midtrans qris acquirer must be gopay or airpay shopee, got " + ch;
                return "";
            }
            body["payment_type"] = "qris";
            body["qris"] = {{"acquirer", acquirer}};
            break;
        }
        case Method::VirtualAccount:
        case Method::BankTransfer: {
            if (ch == "mandiri" || ch == "echannel") {
                // Mandiri has no plain VA in classic Core API; it is the
                // echannel bill-payment flow.
                body["payment_type"] = "echannel";
                std::string info2 = inv.description.empty()
                                        ? inv.reference
                                        : inv.description;
                if (info2.empty()) info2 = "Online purchase";
                body["echannel"] = {{"bill_info1", "Payment:"},
                                    {"bill_info2", Trunc(info2, 30)}};
            } else if (ch == "bca" || ch == "bni" || ch == "bri" ||
                       ch == "permata" || ch == "cimb") {
                body["payment_type"] = "bank_transfer";
                body["bank_transfer"] = {{"bank", ch}};
            } else if (IsSnapOnlyVa(ch)) {
                error = "midtrans VA " + ch +
                        " is not available via classic Core API charge; use snap"
                        " (enabled_payments=" + SnapVaCode(ch) +
                        ") or the BI-SNAP Core API";
                return "";
            } else {
                error = "midtrans VA channel must be bca/bni/bri/permata/cimb/"
                        "mandiri/danamon/bsi/seabank/saqu/other, got '" + ch + "'";
                return "";
            }
            break;
        }
        case Method::MandiriBill: {
            if (!ch.empty() && ch != "mandiri" && ch != "echannel") {
                error = "midtrans Mandiri Bill channel must be mandiri, got " + ch;
                return "";
            }
            body["payment_type"] = "echannel";
            std::string info2 =
                inv.description.empty() ? inv.reference : inv.description;
            if (info2.empty()) info2 = "Online purchase";
            body["echannel"] = {{"bill_info1", "Payment:"},
                                {"bill_info2", Trunc(info2, 30)}};
            break;
        }
        case Method::EWallet: {
            std::string callback = ReturnUrl(cfg, inv);
            if (ch == "gopay") {
                body["payment_type"] = "gopay";
                if (!callback.empty())
                    body["gopay"] = {{"enable_callback", true},
                                     {"callback_url", callback}};
            } else if (ch == "shopeepay" || ch == "shopee") {
                body["payment_type"] = "shopeepay";
                // shopeepay object is required; callback_url inside it is
                // optional (falls back to dashboard finish URL).
                body["shopeepay"] = json::object();
                if (!callback.empty())
                    body["shopeepay"]["callback_url"] = callback;
            } else if (ch == "ovo") {
                if (inv.customer_phone.empty()) {
                    error = "midtrans ovo requires customer_phone"
                            " (ovo.payer_phone_number)";
                    return "";
                }
                body["payment_type"] = "ovo";
                body["ovo"] = {{"payer_phone_number", inv.customer_phone}};
                custom_expiry = false; // fixed 65s window, docs: unsupported
            } else if (ch == "dana") {
                error = "midtrans dana is not available via classic Core API"
                        " charge; use snap (enabled_payments=dana) or the"
                        " BI-SNAP Core API";
                return "";
            } else {
                error = "midtrans e-wallet channel must be gopay/shopeepay/"
                        "ovo/dana, got '" + ch + "'";
                return "";
            }
            break;
        }
        case Method::RetailOutlet: {
            std::string store;
            if (ch == "indomaret") store = "indomaret";
            else if (ch == "alfamart" || ch == "alfamidi" ||
                     ch == "dan+dan" || ch == "dandan" || ch == "dan-dan")
                store = "alfamart"; // Alfamart group incl. Alfamidi/DAN+DAN
            else {
                error = "midtrans retail channel must be indomaret/alfamart/"
                        "alfamidi/dan+dan, got '" + ch + "'";
                return "";
            }
            body["payment_type"] = "cstore";
            json cstore = {{"store", store}};
            std::string message =
                inv.description.empty() ? inv.reference : inv.description;
            if (!message.empty()) cstore["message"] = Trunc(message, 20);
            body["cstore"] = cstore;
            break;
        }
        case Method::PayLater: {
            if (ch != "akulaku" && ch != "kredivo") {
                error = "midtrans paylater channel must be akulaku/kredivo, got '" +
                        ch + "'";
                return "";
            }
            // item_details (required, esp. Akulaku) + customer_details
            // (mandatory for Akulaku) are already in the base body.
            body["payment_type"] = ch;
            break;
        }
        case Method::Card: {
            if (inv.token_id.empty()) {
                error = "midtrans credit_card requires token_id from frontend"
                        " card tokenization (never raw PAN)";
                return "";
            }
            body["payment_type"] = "credit_card";
            // authentication=true enables 3DS; response then carries a
            // redirect_url for the 3DS page (or capture/settlement when
            // the issuer does not challenge).
            body["credit_card"] = {{"token_id", inv.token_id},
                                   {"authentication", true}};
            custom_expiry = false;
            break;
        }
        case Method::HostedCheckout:
            error = "midtrans hosted checkout is Snap, not Core API charge; use snap";
            return "";
        default:
            error = "midtrans does not support this payment method via Core API charge";
            return "";
    }

    if (custom_expiry && expiry_seconds > 0) {
        int minutes = (expiry_seconds + 59) / 60;
        body["custom_expiry"] = {{"expiry_duration", minutes},
                                 {"unit", "minute"}};
    }
    return body.dump();
}

CreateResult ParseMidtransChargeGeneric(const std::string& json_body,
                                        const Invoice& inv) {
    CreateResult r;
    try {
        json j = json::parse(json_body);
        std::string code = JsonStr(j, "status_code");
        if (code != "200" && code != "201") {
            r.error = JsonStr(j, "status_message");
            if (r.error.empty() && Has(j, "error_messages") &&
                j["error_messages"].is_array()) {
                for (const auto& e : j["error_messages"])
                    if (e.is_string()) {
                        if (!r.error.empty()) r.error += "; ";
                        r.error += e.get<std::string>();
                    }
            }
            if (r.error.empty())
                r.error = "midtrans status_code " + (code.empty() ? "?" : code);
            return r;
        }
        std::string payment_type = JsonStr(j, "payment_type");
        std::string txn_status = JsonStr(j, "transaction_status");
        if (txn_status == "deny" || txn_status == "failure" ||
            txn_status == "cancel" || txn_status == "expire") {
            r.error = JsonStr(j, "status_message");
            if (r.error.empty())
                r.error = "midtrans transaction " + txn_status;
            return r;
        }
        r.provider_ref = JsonStr(j, "transaction_id");
        r.expires_at = ParseIso8601(JsonStr(j, "expiry_time"));
        r.qr_string = JsonStr(j, "qr_string");

        // actions[]: deeplink-redirect (GoPay/ShopeePay), generate-qr-code
        // (QRIS/GoPay). get-status/cancel actions are ignored.
        std::string deeplink;
        if (Has(j, "actions") && j["actions"].is_array()) {
            for (const auto& a : j["actions"]) {
                std::string name = JsonStr(a, "name");
                if (name == "deeplink-redirect") deeplink = JsonStr(a, "url");
                else if (name == "generate-qr-code" ||
                         name == "generate-qr-code-v2") {
                    if (r.qr_url.empty()) r.qr_url = JsonStr(a, "url");
                }
            }
        }

        if (Has(j, "va_numbers") && j["va_numbers"].is_array() &&
            !j["va_numbers"].empty()) {
            const json& va = j["va_numbers"][0];
            r.instruction_type = InstructionType::VaNumber;
            r.instruction_value = JsonStr(va, "va_number");
            std::string bank = JsonStr(va, "bank");
            r.instruction_label = PrettyBank(bank.empty() ? Channel(inv) : bank);
        } else if (!JsonStr(j, "permata_va_number").empty()) {
            r.instruction_type = InstructionType::VaNumber;
            r.instruction_value = JsonStr(j, "permata_va_number");
            r.instruction_label = "Permata";
        } else if (!JsonStr(j, "bill_key").empty()) {
            std::string biller = JsonStr(j, "biller_code");
            r.instruction_type = InstructionType::BillKey;
            r.instruction_value =
                biller.empty() ? JsonStr(j, "bill_key")
                               : biller + "/" + JsonStr(j, "bill_key");
            r.instruction_label = "Mandiri Bill Payment";
        } else if (!JsonStr(j, "payment_code").empty()) {
            r.instruction_type = InstructionType::PaymentCode;
            r.instruction_value = JsonStr(j, "payment_code");
            std::string store = JsonStr(j, "store");
            r.instruction_label =
                PrettyStore(store.empty() ? Channel(inv) : store);
        } else if (!JsonStr(j, "redirect_url").empty()) {
            // Akulaku / Kredivo / credit-card 3DS.
            r.instruction_type = InstructionType::RedirectUrl;
            r.instruction_value = JsonStr(j, "redirect_url");
            r.checkout_url = r.instruction_value;
            r.instruction_label = PrettyPaymentType(payment_type);
        } else if (!deeplink.empty() &&
                   (payment_type == "gopay" || payment_type == "shopeepay" ||
                    inv.method == Method::EWallet)) {
            r.instruction_type = InstructionType::Deeplink;
            r.instruction_value = deeplink;
            r.instruction_label = PrettyPaymentType(
                payment_type.empty() ? Channel(inv) : payment_type);
        } else if (!r.qr_string.empty()) {
            r.instruction_type = InstructionType::QrString;
            r.instruction_value = r.qr_string;
            r.instruction_label = "QRIS";
        } else if (!r.qr_url.empty()) {
            r.instruction_type = InstructionType::QrUrl;
            r.instruction_value = r.qr_url;
            r.instruction_label = PrettyPaymentType(
                payment_type.empty() ? "qris" : payment_type);
        } else if (!deeplink.empty()) {
            r.instruction_type = InstructionType::Deeplink;
            r.instruction_value = deeplink;
            r.instruction_label = PrettyPaymentType(payment_type);
        }

        // QRIS/GoPay may carry both a QR image and a deeplink; qr_string/
        // qr_url stay populated whichever instruction is primary.
        if (r.instruction_type != InstructionType::None &&
            !r.instruction_value.empty()) {
            r.success = true;
        } else if (payment_type == "ovo" ||
                   (inv.method == Method::EWallet && Channel(inv) == "ovo")) {
            // OVO: push approval in the OVO app, no code/URL to show.
            r.instruction_type = InstructionType::None;
            r.instruction_value = JsonStr(j, "payer_phone_number");
            if (r.instruction_value.empty())
                r.instruction_value = inv.customer_phone;
            r.instruction_label = "OVO";
            r.success = !r.provider_ref.empty();
            if (!r.success) r.error = "midtrans ovo charge missing transaction_id";
        } else if (payment_type == "credit_card" ||
                   inv.method == Method::Card) {
            // Non-challenged card: capture/settlement (or pending fraud
            // review) with no redirect to show.
            r.instruction_label = "Credit Card";
            r.success = !r.provider_ref.empty();
            if (!r.success)
                r.error = "midtrans credit_card charge missing transaction_id";
        } else {
            r.error = "midtrans charge missing payment instruction";
        }
    } catch (const std::exception& e) {
        r.error = std::string("midtrans parse: ") + e.what();
    }
    return r;
}

namespace {

// Snap enabled_payments codes (docs request-body page). Friendly channel
// aliases are mapped; unknown codes are an error, never passed through.
bool SnapEnabledCode(const std::string& in, std::string& out) {
    static const char* kKnown[] = {
        "credit_card", "echannel", "permata_va", "bca_va", "bni_va",
        "bri_va", "cimb_va", "danamon_va", "bsi_va", "seabank_va",
        "saqu_va", "other_va", "gopay", "ovo", "dana", "shopeepay",
        "other_qris", "alfamart", "indomaret", "akulaku", "kredivo",
        "bank_transfer", "cstore",
    };
    for (const char* k : kKnown)
        if (in == k) { out = in; return true; }
    if (in == "bca" || in == "bni" || in == "bri" || in == "cimb" ||
        in == "permata" || in == "danamon" || in == "bsi" ||
        in == "seabank" || in == "saqu") {
        out = in + "_va";
        return true;
    }
    if (in == "mandiri") { out = "echannel"; return true; }
    if (in == "other") { out = "other_va"; return true; }
    if (in == "qris") { out = "other_qris"; return true; }
    if (in == "card") { out = "credit_card"; return true; }
    if (in == "alfamidi" || in == "dan+dan" || in == "dandan" ||
        in == "dan-dan") {
        out = "alfamart";
        return true;
    }
    return false;
}

} // namespace

std::string BuildMidtransSnapBody(const Config& cfg, const Invoice& inv,
                                  int expiry_seconds, std::string& error) {
    error.clear();
    if (!ValidateInvoice(inv, error)) return "";
    json body = BaseBody(inv);

    // enabled_payments from channel (comma list); empty = omit = all
    // active payment types on the merchant account.
    std::vector<std::string> enabled;
    std::string ch = Channel(inv);
    size_t pos = 0;
    while (pos <= ch.size()) {
        size_t comma = ch.find(',', pos);
        std::string token = Trim(ch.substr(
            pos, comma == std::string::npos ? std::string::npos : comma - pos));
        if (!token.empty()) {
            std::string code;
            if (!SnapEnabledCode(token, code)) {
                error = "midtrans snap enabled_payments code not recognized: " +
                        token;
                return "";
            }
            if (std::find(enabled.begin(), enabled.end(), code) == enabled.end())
                enabled.push_back(code);
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    if (!enabled.empty()) body["enabled_payments"] = enabled;

    auto wants = [&](const char* code) {
        return enabled.empty() ||
               std::find(enabled.begin(), enabled.end(), code) != enabled.end();
    };
    std::string callback = ReturnUrl(cfg, inv);
    if (!callback.empty()) {
        if (wants("gopay"))
            body["gopay"] = {{"enable_callback", true},
                             {"callback_url", callback}};
        if (wants("shopeepay")) body["shopeepay"] = {{"callback_url", callback}};
        if (wants("dana")) body["dana"] = {{"callback_url", callback}};
    }
    if (wants("credit_card")) body["credit_card"] = {{"secure", true}};

    json callbacks;
    if (!callback.empty()) callbacks["finish"] = Trunc(callback, 255);
    std::string cancel = CancelUrl(cfg, inv);
    if (!cancel.empty()) callbacks["error"] = Trunc(cancel, 255);
    if (!callbacks.empty()) body["callbacks"] = callbacks;

    if (expiry_seconds > 0) {
        // Snap expiry (payment-method blanket) + page_expiry; docs:
        // minimum 5 minutes, maximum 7 days.
        int minutes = (expiry_seconds + 59) / 60;
        if (minutes < 5) minutes = 5;
        if (minutes > 7 * 24 * 60) minutes = 7 * 24 * 60;
        body["expiry"] = {{"duration", minutes}, {"unit", "minute"}};
        body["page_expiry"] = {{"duration", minutes}, {"unit", "minute"}};
    }
    return body.dump();
}

CreateResult ParseMidtransSnap(const std::string& json_body) {
    CreateResult r;
    try {
        json j = json::parse(json_body);
        std::string redirect = JsonStr(j, "redirect_url");
        std::string token = JsonStr(j, "token");
        if (redirect.empty() && token.empty()) {
            r.error = JsonStr(j, "status_message");
            if (r.error.empty()) r.error = JsonStr(j, "message");
            if (r.error.empty() && Has(j, "error_messages") &&
                j["error_messages"].is_array()) {
                for (const auto& e : j["error_messages"])
                    if (e.is_string()) {
                        if (!r.error.empty()) r.error += "; ";
                        r.error += e.get<std::string>();
                    }
            }
            if (r.error.empty()) r.error = "midtrans snap missing token/redirect_url";
            return r;
        }
        // provider_ref carries the Snap token (not a transaction_id;
        // status polling/webhooks key on order_id / transaction_id).
        r.provider_ref = token;
        r.checkout_url = redirect;
        r.instruction_type = InstructionType::RedirectUrl;
        r.instruction_value = redirect;
        r.instruction_label = "Midtrans Snap";
        r.success = !redirect.empty();
        if (!r.success) r.error = "midtrans snap missing redirect_url";
    } catch (const std::exception& e) {
        r.error = std::string("midtrans snap parse: ") + e.what();
    }
    return r;
}

CreateResult MidtransCreateGeneric(const Config& cfg, const Invoice& inv,
                                   int expiry_seconds) {
    CreateResult r;
    if (cfg.midtrans_server_key.empty()) {
        r.error = "midtrans server key not configured";
        return r;
    }
    const std::string ch = Channel(inv);

    // Snap routing: hosted checkout plus the methods classic Core API
    // charge does not offer (DANA, Danamon/BSI/SeaBank/Saqu/other VA).
    std::string snap_code;
    if (inv.method == Method::HostedCheckout) {
        snap_code = ch; // comma list or empty (= all), validated in builder
    } else if (inv.method == Method::EWallet && ch == "dana") {
        snap_code = "dana";
    } else if ((inv.method == Method::VirtualAccount ||
                inv.method == Method::BankTransfer) &&
               IsSnapOnlyVa(ch)) {
        snap_code = SnapVaCode(ch);
    }

    if (inv.method == Method::HostedCheckout || !snap_code.empty()) {
        Invoice snap_inv = inv;
        snap_inv.channel = snap_code;
        std::string error;
        std::string body =
            BuildMidtransSnapBody(cfg, snap_inv, expiry_seconds, error);
        if (body.empty()) { r.error = error; return r; }
        // Snap host differs from Core API host; an explicit base-url
        // override (mock tests) replaces both.
        std::string base = cfg.midtrans_base_url.empty()
                               ? (cfg.midtrans_production
                                      ? "https://app.midtrans.com"
                                      : "https://app.sandbox.midtrans.com")
                               : StripTrailingSlash(cfg.midtrans_base_url);
        HttpResponse resp = HttpRequest("POST", base + "/snap/v1/transactions",
                                        BasicAuthHeaders(cfg.midtrans_server_key),
                                        body);
        if (resp.status == 0) { r.error = resp.error; return r; }
        r = ParseMidtransSnap(resp.body);
        if (!r.success && r.error.empty())
            r.error = "midtrans snap HTTP " + std::to_string(resp.status);
        return r;
    }

    std::string error;
    std::string body = BuildMidtransChargeBody(cfg, inv, expiry_seconds, error);
    if (body.empty()) { r.error = error; return r; }
    HttpResponse resp =
        HttpRequest("POST",
                    StripTrailingSlash(cfg.MidtransBaseUrl()) + "/v2/charge",
                    BasicAuthHeaders(cfg.midtrans_server_key), body);
    if (resp.status == 0) { r.error = resp.error; return r; }
    r = ParseMidtransChargeGeneric(resp.body, inv);
    if (!r.success && r.error.empty())
        r.error = "midtrans charge HTTP " + std::to_string(resp.status);
    return r;
}

} // namespace qris
