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

    std::string webhook_bind = "127.0.0.1";  // safe default: reverse proxy in front
    int webhook_port = 7780;
    std::string webhook_path_midtrans = "/qris/midtrans";
    std::string webhook_path_xendit = "/qris/xendit";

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
    bool ProviderReady(Provider p) const {
        return p == Provider::Midtrans ? !midtrans_server_key.empty()
                                       : !xendit_secret_key.empty();
    }
};

// Load from qris.cfg (path may not exist) then apply env overrides.
Config LoadConfig(const std::string& cfg_path = "qris.cfg");

} // namespace qris
