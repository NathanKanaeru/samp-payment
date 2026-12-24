// Midtrans + Xendit QRIS provider adapters: request building, response
// parsing, webhook verification. Parsing functions are pure (JSON string
// in, struct out) so host tests run them against docs fixtures.
#pragma once
#include <cstdint>
#include <string>
#include "config.hpp"
#include "qris_core.hpp"

namespace qris {

struct CreateResult {
    bool success = false;
    std::string provider_ref;
    std::string qr_string;
    std::string qr_url;
    InstructionType instruction_type = InstructionType::None;
    std::string instruction_value;
    std::string instruction_label;
    std::string checkout_url;
    std::string capture_id;
    int64_t expires_at = 0;
    std::string error;
};

struct StatusResult {
    bool success = false;
    Status status = Status::None;
    int64_t amount = -1; // -1 = gateway did not report
    std::string payment_id; // Xendit py-... (refund handle)
    std::string capture_id;
    std::string currency;   // reported currency, empty = not reported
    bool needs_capture = false; // PayPal APPROVED awaiting capture
    std::string error;
};

struct WebhookResult {
    bool verified = false;
    std::string order_id;      // our order id when the gateway echoes it
    std::string provider_ref;  // gateway id when present
    Status status = Status::None;
    int64_t amount = -1;
    std::string payment_id;
    std::string capture_id;
    std::string currency;
    std::string event_id;   // provider event id for replay dedupe
    bool needs_capture = false;
    std::string error;
};

// --- pure parsing / verification (host-testable) ---
CreateResult ParseMidtransCharge(const std::string& json_body);
StatusResult ParseMidtransStatus(const std::string& json_body);
WebhookResult ParseMidtransWebhook(const std::string& json_body,
                                   const std::string& server_key);
Status MidtransStatusFromString(const std::string& transaction_status);

CreateResult ParseXenditCreate(const std::string& json_body);
StatusResult ParseXenditStatus(const std::string& json_body);
WebhookResult ParseXenditWebhook(const std::string& json_body,
                                 const std::string& callback_token_header,
                                 const std::string& expected_token);
Status XenditStatusFromString(const std::string& status);

std::string Iso8601Utc(int64_t epoch_seconds);
int64_t ParseIso8601(const std::string& s); // 0 on failure

// --- network operations (blocking; call from worker threads) ---
CreateResult MidtransCreate(const Config& cfg, const Invoice& inv, int expiry_seconds);
StatusResult MidtransGetStatus(const Config& cfg, const std::string& order_id);
bool MidtransCancel(const Config& cfg, const std::string& order_id, std::string& error);
bool MidtransRefund(const Config& cfg, const std::string& order_id, int64_t amount,
                    const std::string& reason, std::string& error);

CreateResult XenditCreate(const Config& cfg, const Invoice& inv, int expiry_seconds);
StatusResult XenditGetStatus(const Config& cfg, const std::string& provider_ref,
                             bool hosted_invoice = false);
bool XenditCancel(const Config& cfg, const std::string& provider_ref, std::string& error,
                  bool hosted_invoice = false);
bool XenditRefund(const Config& cfg, const std::string& provider_ref, int64_t amount,
                  const std::string& reason, std::string& error);

} // namespace qris
