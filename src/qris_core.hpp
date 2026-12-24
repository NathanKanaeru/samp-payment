// samp-qris core types: invoice model, status machine, validation.
// Header-only and platform independent so host tests exercise the exact
// same logic the plugin ships.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace qris {

enum class Provider : int { Midtrans = 0, Xendit = 1, PayPal = 2, Stripe = 3, NowPayments = 4 };

// Payment method (generic PAY_ API). Channel string carries the
// provider-specific code (bank, wallet, store, crypto ticker...).
enum class Method : int {
    Qris = 0, VirtualAccount = 1, MandiriBill = 2, EWallet = 3,
    RetailOutlet = 4, Card = 5, PayLater = 6, HostedCheckout = 7,
    PayPal = 8, Crypto = 9, DirectDebit = 10, BankTransfer = 11,
};

// How the player completes payment.
enum class InstructionType : int {
    None = 0, QrString = 1, QrUrl = 2, VaNumber = 3, PaymentCode = 4,
    RedirectUrl = 5, Deeplink = 6, BillKey = 7, CryptoAddress = 8,
};

inline const char* ProviderName(Provider p) {
    switch (p) {
        case Provider::Midtrans: return "midtrans";
        case Provider::Xendit: return "xendit";
        case Provider::PayPal: return "paypal";
        case Provider::Stripe: return "stripe";
        case Provider::NowPayments: return "nowpayments";
    }
    return "unknown";
}

// ISO 4217 minor-unit exponent for currencies we accept. -1 = unknown.
inline int CurrencyExponent(const std::string& cur) {
    if (cur=="IDR"||cur=="JPY"||cur=="KRW"||cur=="VND"||cur=="CLP") return 0;
    if (cur=="USD"||cur=="EUR"||cur=="GBP"||cur=="SGD"||cur=="MYR"||
        cur=="AUD"||cur=="PHP"||cur=="THB"||cur=="INR"||cur=="BRL"||
        cur=="MXN"||cur=="CAD"||cur=="NZD"||cur=="HKD"||cur=="TWD"||
        cur=="CNY"||cur=="PLN"||cur=="SEK"||cur=="NOK"||cur=="DKK"||
        cur=="CHF"||cur=="ZAR"||cur=="AED"||cur=="SAR"||cur=="TRY"||
        cur=="RUB"||cur=="UAH"||cur=="CZK"||cur=="HUF") return 2;
    if (cur=="KWD"||cur=="BHD"||cur=="OMR") return 3;
    return -1;
}

// Format minor units as decimal string ("10000" IDR, "10.50" USD).
inline std::string FormatMinor(int64_t minor, const std::string& cur) {
    int exp = CurrencyExponent(cur); if (exp < 0) exp = 2;
    bool neg = minor < 0; uint64_t v = neg ? -static_cast<uint64_t>(minor) : minor;
    std::string digits = std::to_string(v);
    if (exp == 0) return (neg?"-":"") + digits;
    if ((int)digits.size() <= exp) digits = std::string(exp+1-digits.size(),'0') + digits;
    return (neg?"-":"") + digits.substr(0, digits.size()-exp) + "." +
           digits.substr(digits.size()-exp);
}

// Parse decimal string to minor units; rejects excess precision.
inline bool ParseMinor(const std::string& s, const std::string& cur, int64_t& out) {
    int exp = CurrencyExponent(cur); if (exp < 0) return false;
    if (s.empty()) return false;
    size_t dot = s.find('.');
    std::string whole = dot==std::string::npos ? s : s.substr(0,dot);
    std::string frac = dot==std::string::npos ? "" : s.substr(dot+1);
    if (whole.empty() || (int)frac.size() > exp) return false;
    for (char c: whole) if (c<'0'||c>'9') return false;
    for (char c: frac) if (c<'0'||c>'9') return false;
    frac += std::string(exp - frac.size(), '0');
    try { out = std::stoll(whole + frac); } catch (...) { return false; }
    return true;
}

enum class Status : int {
    None = 0,
    Pending = 1,
    Paid = 2,       // settlement / succeeded (terminal for payment)
    Expired = 3,    // terminal
    Cancelled = 4,  // terminal
    Failed = 5,     // deny / failure (terminal)
    Refunded = 6,   // terminal, only reachable from Paid
};

inline const char* StatusName(Status s) {
    switch (s) {
        case Status::Pending: return "pending";
        case Status::Paid: return "paid";
        case Status::Expired: return "expired";
        case Status::Cancelled: return "cancelled";
        case Status::Failed: return "failed";
        case Status::Refunded: return "refunded";
        default: return "none";
    }
}

inline bool IsTerminal(Status s) {
    return s == Status::Expired || s == Status::Cancelled ||
           s == Status::Failed || s == Status::Refunded;
}

// Status machine: never moves backwards. Paid is terminal except refund.
// Returns true when the transition was applied.
inline bool CanTransition(Status from, Status to) {
    if (from == to) return false;
    switch (from) {
        case Status::None:
            return to == Status::Pending || to == Status::Failed;
        case Status::Pending:
            return to == Status::Paid || to == Status::Expired ||
                   to == Status::Cancelled || to == Status::Failed;
        case Status::Paid:
            return to == Status::Refunded;
        default:
            return false; // Expired/Cancelled/Failed/Refunded are final
    }
}

constexpr int64_t kMinAmount = 1500;       // IDR, QRIS practical minimum
constexpr int64_t kMaxAmount = 10000000;   // IDR, QRIS maximum per BI rules
inline bool ValidAmount(int64_t amount) {
    return amount >= kMinAmount && amount <= kMaxAmount;
}

// Constant-time equality for secrets/signatures. Length mismatch still
// walks the longer input so timing does not leak the expected length
// beyond what the attacker already sent.
inline bool ConstantTimeEqual(const std::string& a, const std::string& b) {
    size_t n = a.size() > b.size() ? a.size() : b.size();
    unsigned diff = static_cast<unsigned>(a.size() ^ b.size());
    for (size_t i = 0; i < n; ++i) {
        unsigned ca = i < a.size() ? static_cast<unsigned char>(a[i]) : 0;
        unsigned cb = i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
        diff |= ca ^ cb;
    }
    return diff == 0;
}

inline std::string Base64Encode(const std::string& in) {
    static const char* tbl =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    while (i + 3 <= in.size()) {
        uint32_t v = (static_cast<unsigned char>(in[i]) << 16) |
                     (static_cast<unsigned char>(in[i + 1]) << 8) |
                     static_cast<unsigned char>(in[i + 2]);
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];  out += tbl[v & 63];
        i += 3;
    }
    size_t rem = in.size() - i;
    if (rem == 1) {
        uint32_t v = static_cast<unsigned char>(in[i]) << 16;
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63];
        out += "==";
    } else if (rem == 2) {
        uint32_t v = (static_cast<unsigned char>(in[i]) << 16) |
                     (static_cast<unsigned char>(in[i + 1]) << 8);
        out += tbl[(v >> 18) & 63]; out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];  out += '=';
    }
    return out;
}

// Midtrans gross_amount arrives as "10000.00". Parse to integer IDR,
// rejecting anything that is not a whole number of rupiah.
inline bool ParseGrossAmount(const std::string& s, int64_t& out) {
    if (s.empty()) return false;
    size_t dot = s.find('.');
    std::string whole = dot == std::string::npos ? s : s.substr(0, dot);
    std::string frac = dot == std::string::npos ? "" : s.substr(dot + 1);
    if (whole.empty()) return false;
    for (char c : whole) if (c < '0' || c > '9') return false;
    for (char c : frac) if (c != '0') return false; // no sen in QRIS IDR
    try { out = std::stoll(whole); } catch (...) { return false; }
    return true;
}

// Unique order id: prefix + epoch ms + process counter + random suffix.
// Midtrans order_id max 50 chars, allowed [A-Za-z0-9-_].
inline std::string MakeOrderId(const std::string& prefix) {
    static std::atomic<uint64_t> counter{0};
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::system_clock::now().time_since_epoch())
                  .count();
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%lld-%llu-%08llx", prefix.c_str(),
                  static_cast<long long>(ms),
                  static_cast<unsigned long long>(counter.fetch_add(1)),
                  static_cast<unsigned long long>(rng() & 0xffffffffULL));
    std::string id(buf);
    if (id.size() > 50) id.resize(50);
    return id;
}

struct Invoice {
    int id = 0;                    // pawn handle, >0
    int playerid = -1;
    Provider provider = Provider::Midtrans;
    int64_t amount = 0;
    std::string reference;         // gamemode metadata (e.g. account name)
    std::string description;
    std::string order_id;          // our id sent to the gateway
    std::string provider_ref;      // gateway transaction/payment-request id
    std::string payment_id;        // Xendit py-... capture id (refund)
    std::string qr_string;
    std::string qr_url;
    // generic PAY_ fields (defaults keep QRIS_ behaviour identical)
    Method method = Method::Qris;
    std::string channel;           // provider channel code (bca, ovo, BTC...)
    std::string currency = "IDR";  // ISO 4217; amount is minor units
    InstructionType instruction_type = InstructionType::None;
    std::string instruction_value; // VA number / payment code / URL / address
    std::string instruction_label; // bank/store name for display
    std::string checkout_url;      // hosted checkout / approve link
    std::string capture_id;        // PayPal capture / Stripe charge id
    std::string customer_name;
    std::string customer_email;
    std::string customer_phone;
    std::string token_id;          // card token from frontend (never PAN)
    std::string success_url;
    std::string cancel_url;
    Status status = Status::None;
    int64_t created_at = 0;        // epoch seconds
    int64_t expires_at = 0;        // epoch seconds, 0 = unknown
    bool paid_callback_fired = false;  // idempotency latch
};

struct Event {
    enum class Type { Created, Paid, Expired, Failed, StatusChange } type;
    int invoice_id = 0;
    int playerid = -1;
    bool success = false;
    int64_t amount = 0;
    Status old_status = Status::None;
    Status new_status = Status::None;
    std::string order_id;
    std::string reference;
    std::string qr_string;
    std::string qr_url;
    std::string reason;
    Provider provider = Provider::Midtrans;
    Method method = Method::Qris;
    std::string channel;
    std::string currency = "IDR";
    InstructionType instruction_type = InstructionType::None;
    std::string instruction_value;
    std::string instruction_label;
    std::string checkout_url;
};

// Thread-safe invoice store. All status changes go through ApplyStatus,
// which enforces the machine + amount/provider binding + paid latch and
// returns the events to dispatch (exactly-once OnQRISPaid).
class InvoiceStore {
public:
    int Add(Invoice inv) {
        std::lock_guard<std::mutex> lock(mutex_);
        inv.id = next_id_++;
        by_id_[inv.id] = inv;
        if (!inv.order_id.empty()) by_order_[inv.order_id] = inv.id;
        return inv.id;
    }

    bool Get(int id, Invoice& out) const {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = by_id_.find(id);
        if (it == by_id_.end()) return false;
        out = it->second;
        return true;
    }

    bool FindByOrderId(const std::string& order_id, Invoice& out) const {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = by_order_.find(order_id);
        if (it == by_order_.end()) return false;
        out = by_id_.at(it->second);
        return true;
    }

    bool FindByProviderRef(const std::string& ref, Invoice& out) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& kv : by_id_) {
            if (!ref.empty() && kv.second.provider_ref == ref) {
                out = kv.second;
                return true;
            }
        }
        return false;
    }

    void UpdateFields(int id, const std::string& provider_ref,
                      const std::string& qr_string, const std::string& qr_url,
                      int64_t expires_at) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = by_id_.find(id);
        if (it == by_id_.end()) return;
        if (!provider_ref.empty()) it->second.provider_ref = provider_ref;
        if (!qr_string.empty()) it->second.qr_string = qr_string;
        if (!qr_url.empty()) it->second.qr_url = qr_url;
        if (expires_at > 0) it->second.expires_at = expires_at;
    }

    void UpdateInstruction(int id, InstructionType type, const std::string& value,
                           const std::string& label, const std::string& checkout_url,
                           const std::string& capture_id) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = by_id_.find(id);
        if (it == by_id_.end()) return;
        if (type != InstructionType::None) it->second.instruction_type = type;
        if (!value.empty()) it->second.instruction_value = value;
        if (!label.empty()) it->second.instruction_label = label;
        if (!checkout_url.empty()) it->second.checkout_url = checkout_url;
        if (!capture_id.empty()) it->second.capture_id = capture_id;
    }

    void SetPaymentId(int id, const std::string& payment_id) {
        if (payment_id.empty()) return;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = by_id_.find(id);
        if (it != by_id_.end()) it->second.payment_id = payment_id;
    }

    // Apply a status observed from webhook or polling. amount < 0 means
    // "not provided by gateway"; when provided it must match exactly or
    // the update is rejected (returns false, no events).
    bool ApplyStatus(int id, Status to, int64_t amount,
                     std::vector<Event>& events, std::string& reject_reason) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = by_id_.find(id);
        if (it == by_id_.end()) { reject_reason = "unknown invoice"; return false; }
        Invoice& inv = it->second;
        if (amount >= 0 && amount != inv.amount) {
            reject_reason = "amount mismatch";
            return false;
        }
        if (!CanTransition(inv.status, to)) {
            // Duplicate/replayed webhook or out-of-order status: harmless,
            // no events, but not an error worth failing the webhook for.
            reject_reason = "transition ignored";
            return false;
        }
        Status old = inv.status;
        inv.status = to;
        Event ev;
        ev.invoice_id = inv.id;
        ev.playerid = inv.playerid;
        ev.amount = inv.amount;
        ev.old_status = old;
        ev.new_status = to;
        ev.order_id = inv.order_id;
        ev.reference = inv.reference;
        ev.provider = inv.provider; ev.method = inv.method;
        ev.channel = inv.channel; ev.currency = inv.currency;
        ev.instruction_type = inv.instruction_type;
        ev.instruction_value = inv.instruction_value;
        ev.instruction_label = inv.instruction_label;
        ev.checkout_url = inv.checkout_url;
        ev.qr_string = inv.qr_string; ev.qr_url = inv.qr_url;
        ev.type = Event::Type::StatusChange;
        events.push_back(ev);
        if (to == Status::Paid && !inv.paid_callback_fired) {
            inv.paid_callback_fired = true;
            ev.type = Event::Type::Paid;
            events.push_back(ev);
        } else if (to == Status::Expired) {
            ev.type = Event::Type::Expired;
            events.push_back(ev);
        } else if (to == Status::Failed || to == Status::Cancelled) {
            ev.type = Event::Type::Failed;
            ev.reason = StatusName(to);
            events.push_back(ev);
        }
        return true;
    }

    std::vector<Invoice> PendingInvoices() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<Invoice> out;
        for (const auto& kv : by_id_)
            if (kv.second.status == Status::Pending) out.push_back(kv.second);
        return out;
    }

    size_t Size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return by_id_.size();
    }

private:
    mutable std::mutex mutex_;
    std::unordered_map<int, Invoice> by_id_;
    std::unordered_map<std::string, int> by_order_;
    int next_id_ = 1;
};

} // namespace qris
