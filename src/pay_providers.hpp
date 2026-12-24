// Generic multi-provider payment adapters (samp-payment).
// Pure parse/build functions are host-testable against docs fixtures;
// network functions block and must run on worker threads.
#pragma once
#include <cstdint>
#include <string>
#include "config.hpp"
#include "providers.hpp" // CreateResult/StatusResult/WebhookResult (extended)
#include "qris_core.hpp"
#include "webhook_server.hpp"

namespace qris {

// ---- Midtrans all methods (midtrans_methods.cpp) ----
// Build Core API /v2/charge JSON body for inv.method/channel.
// Returns "" + error when method/channel unsupported.
std::string BuildMidtransChargeBody(const Config& cfg, const Invoice& inv,
                                    int expiry_seconds, std::string& error);
CreateResult ParseMidtransChargeGeneric(const std::string& json_body,
                                        const Invoice& inv);
// Snap hosted checkout: POST /snap/v1/transactions
std::string BuildMidtransSnapBody(const Config& cfg, const Invoice& inv,
                                  int expiry_seconds, std::string& error);
CreateResult ParseMidtransSnap(const std::string& json_body);
CreateResult MidtransCreateGeneric(const Config& cfg, const Invoice& inv,
                                   int expiry_seconds);

// ---- Xendit all channels (xendit_methods.cpp) ----
std::string BuildXenditBody(const Config& cfg, const Invoice& inv,
                            int expiry_seconds, std::string& error);
CreateResult ParseXenditCreateGeneric(const std::string& json_body,
                                      const Invoice& inv);
CreateResult XenditCreateGeneric(const Config& cfg, const Invoice& inv,
                                 int expiry_seconds);

// ---- PayPal Orders v2 (paypal.cpp) ----
std::string BuildPayPalOrderBody(const Config& cfg, const Invoice& inv);
CreateResult ParsePayPalOrder(const std::string& json_body);
StatusResult ParsePayPalOrderStatus(const std::string& json_body,
                                    const std::string& currency);
std::string BuildPayPalVerifyBody(const std::string& auth_algo,
                                  const std::string& cert_url,
                                  const std::string& transmission_id,
                                  const std::string& transmission_sig,
                                  const std::string& transmission_time,
                                  const std::string& webhook_id,
                                  const std::string& raw_body);
WebhookResult ParsePayPalWebhookEvent(const std::string& json_body);
CreateResult PayPalCreate(const Config& cfg, const Invoice& inv);
StatusResult PayPalGetStatus(const Config& cfg, const Invoice& inv);
bool PayPalCapture(const Config& cfg, const Invoice& inv, StatusResult& out,
                   std::string& error);
bool PayPalRefund(const Config& cfg, const Invoice& inv, int64_t amount_minor,
                  std::string& error);
bool PayPalVerifyWebhook(const Config& cfg, const WebhookRequest& req,
                         std::string& error);

// ---- Stripe Checkout (stripe_nowpayments.cpp) ----
std::string BuildStripeCheckoutForm(const Config& cfg, const Invoice& inv,
                                    std::string& error);
CreateResult ParseStripeSession(const std::string& json_body);
StatusResult ParseStripeSessionStatus(const std::string& json_body);
bool VerifyStripeSignature(const std::string& raw_body,
                           const std::string& sig_header,
                           const std::string& secret, int64_t now_epoch,
                           std::string& error);
WebhookResult ParseStripeWebhookEvent(const std::string& json_body);
CreateResult StripeCreate(const Config& cfg, const Invoice& inv);
StatusResult StripeGetStatus(const Config& cfg, const Invoice& inv);
bool StripeRefund(const Config& cfg, const Invoice& inv, int64_t amount_minor,
                  std::string& error);
bool StripeCancel(const Config& cfg, const Invoice& inv, std::string& error);

// ---- NOWPayments crypto (stripe_nowpayments.cpp) ----
std::string BuildNowPaymentsBody(const Config& cfg, const Invoice& inv);
CreateResult ParseNowPaymentsCreate(const std::string& json_body);
StatusResult ParseNowPaymentsStatus(const std::string& json_body,
                                    const std::string& currency);
bool VerifyNowPaymentsSignature(const std::string& raw_body,
                                const std::string& sig_header,
                                const std::string& ipn_secret);
WebhookResult ParseNowPaymentsWebhook(const std::string& json_body);
CreateResult NowPaymentsCreate(const Config& cfg, const Invoice& inv);
StatusResult NowPaymentsGetStatus(const Config& cfg, const Invoice& inv);

} // namespace qris
