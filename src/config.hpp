// samp-qris configuration: env QRIS_* > qris.cfg > defaults.
// Secrets are never logged; only their presence is reported.
#pragma once
#include <string>
#include "qris_core.hpp"

namespace qris {

struct Config {
    Provider default_provider = Provider::Midtrans;

    std::string midtrans_server_key;
    bool midtrans_production = false;
    std::string midtrans_acquirer = "gopay"; // gopay | airpay shopee
    std::string midtrans_base_url;           // override (tests); empty = derive

    std::string xendit_secret_key;
    std::string xendit_callback_token;
    std::string xendit_base_url;             // override (tests)

    // PayPal
    std::string paypal_client_id;
    std::string paypal_client_secret;
    std::string paypal_webhook_id;
    bool paypal_production = false;
    std::string paypal_base_url;
    // Stripe
    std::string stripe_secret_key;
    std::string stripe_webhook_secret;
    std::string stripe_base_url;
    std::string stripe_payment_method_types; // comma list, empty = account defaults
    // NOWPayments
    std::string nowpayments_api_key;
    std::string nowpayments_ipn_secret;
    std::string nowpayments_base_url;
    // hosted checkout return pages (owner-hosted static pages)
    std::string checkout_success_url = "https://example.com/payment/success";
    std::string checkout_cancel_url = "https://example.com/payment/cancel";

    std::string webhook_bind = "127.0.0.1";  // safe default: reverse proxy in front
    int webhook_port = 7780;
    std::string webhook_path_midtrans = "/qris/midtrans";
    std::string webhook_path_xendit = "/qris/xendit";
    std::string webhook_path_paypal = "/payment/paypal";
    std::string webhook_path_stripe = "/payment/stripe";
    std::string webhook_path_nowpayments = "/payment/nowpayments";

    int poll_interval_seconds = 15;
    int default_expiry_seconds = 900;
    std::string order_prefix = "QRIS-";

    std::string MidtransBaseUrl() const {
        if (!midtrans_base_url.empty()) return midtrans_base_url;
        return midtrans_production ? "https://api.midtrans.com"
                                   : "https://api.sandbox.midtrans.com";
    }
    std::string XenditBaseUrl() const {
        if (!xendit_base_url.empty()) return xendit_base_url;
        return "https://api.xendit.co";
    }
    std::string PayPalBaseUrl() const {
        if (!paypal_base_url.empty()) return paypal_base_url;
        return paypal_production ? "https://api-m.paypal.com"
                                 : "https://api-m.sandbox.paypal.com";
    }
    std::string StripeBaseUrl() const {
        return stripe_base_url.empty() ? "https://api.stripe.com" : stripe_base_url;
    }
    std::string NowPaymentsBaseUrl() const {
        return nowpayments_base_url.empty() ? "https://api.nowpayments.io"
                                            : nowpayments_base_url;
    }
    bool ProviderReady(Provider p) const {
        switch (p) {
            case Provider::Midtrans: return !midtrans_server_key.empty();
            case Provider::Xendit: return !xendit_secret_key.empty();
            case Provider::PayPal:
                return !paypal_client_id.empty() && !paypal_client_secret.empty();
            case Provider::Stripe: return !stripe_secret_key.empty();
            case Provider::NowPayments: return !nowpayments_api_key.empty();
        }
        return false;
    }
};

// Load from qris.cfg (path may not exist) then apply env overrides.
Config LoadConfig(const std::string& cfg_path = "qris.cfg");

} // namespace qris
