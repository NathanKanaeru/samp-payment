#include "config.hpp"
#include <cstdlib>
#include <fstream>
#include <map>

namespace qris {
namespace {

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

bool ToBool(const std::string& s, bool dflt) {
    if (s == "1" || s == "true" || s == "yes" || s == "on") return true;
    if (s == "0" || s == "false" || s == "no" || s == "off") return false;
    return dflt;
}

int ToInt(const std::string& s, int dflt) {
    try { return std::stoi(s); } catch (...) { return dflt; }
}

} // namespace

Config LoadConfig(const std::string& cfg_path) {
    std::map<std::string, std::string> kv;
    std::ifstream in(cfg_path);
    std::string line;
    while (std::getline(in, line)) {
        std::string t = Trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        kv[Trim(t.substr(0, eq))] = Trim(t.substr(eq + 1));
    }
    auto get = [&](const char* key, const char* env) -> std::string {
        const char* e = std::getenv(env);
        if (e && *e) return e;
        auto it = kv.find(key);
        return it == kv.end() ? std::string() : it->second;
    };

    Config c;
    std::string provider = get("provider", "QRIS_PROVIDER");
    if (provider == "xendit") c.default_provider = Provider::Xendit;

    c.midtrans_server_key = get("midtrans_server_key", "QRIS_MIDTRANS_SERVER_KEY");
    c.midtrans_production = ToBool(get("midtrans_production", "QRIS_MIDTRANS_PRODUCTION"),
                                   c.midtrans_production);
    std::string acq = get("midtrans_acquirer", "QRIS_MIDTRANS_ACQUIRER");
    if (!acq.empty()) c.midtrans_acquirer = acq;
    c.midtrans_base_url = get("midtrans_base_url", "QRIS_MIDTRANS_BASE_URL");

    c.xendit_secret_key = get("xendit_secret_key", "QRIS_XENDIT_SECRET_KEY");
    c.xendit_callback_token = get("xendit_callback_token", "QRIS_XENDIT_CALLBACK_TOKEN");
    c.xendit_base_url = get("xendit_base_url", "QRIS_XENDIT_BASE_URL");

    std::string bind = get("webhook_bind", "QRIS_WEBHOOK_BIND");
    if (!bind.empty()) c.webhook_bind = bind;
    c.webhook_port = ToInt(get("webhook_port", "QRIS_WEBHOOK_PORT"), c.webhook_port);
    std::string p1 = get("webhook_path_midtrans", "QRIS_WEBHOOK_PATH_MIDTRANS");
    if (!p1.empty()) c.webhook_path_midtrans = p1;
    std::string p2 = get("webhook_path_xendit", "QRIS_WEBHOOK_PATH_XENDIT");
    if (!p2.empty()) c.webhook_path_xendit = p2;

    c.poll_interval_seconds = ToInt(get("poll_interval_seconds", "QRIS_POLL_INTERVAL_SECONDS"),
                                    c.poll_interval_seconds);
    if (c.poll_interval_seconds < 5) c.poll_interval_seconds = 5;
    c.default_expiry_seconds = ToInt(get("default_expiry_seconds", "QRIS_DEFAULT_EXPIRY_SECONDS"),
                                     c.default_expiry_seconds);
    std::string prefix = get("order_prefix", "QRIS_ORDER_PREFIX");
    if (!prefix.empty()) c.order_prefix = prefix;
    return c;
}

} // namespace qris
