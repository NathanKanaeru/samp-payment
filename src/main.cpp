// samp-qris plugin entry points, Pawn natives and forward dispatch.
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "amx/amx.h"
#include "plugincommon.h"

#include "config.hpp"
#include "manager.hpp"
#include "qr_matrix.hpp"

extern void* pAMXFunctions;
typedef void (*logprintf_t)(const char* format, ...);
static logprintf_t logprintf_ = nullptr;

namespace {

std::unique_ptr<qris::Manager> g_manager;
std::mutex g_amx_mutex;
std::vector<AMX*> g_amx_list;

void LogLine(const std::string& msg) {
    if (logprintf_) logprintf_("%s", msg.c_str());
}

std::string GetAmxString(AMX* amx, cell param) {
    cell* addr = nullptr;
    if (amx_GetAddr(amx, param, &addr) != AMX_ERR_NONE || !addr) return "";
    int len = 0;
    amx_StrLen(addr, &len);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len) + 1, '\0');
    amx_GetString(&out[0], addr, 0, len + 1);
    out.resize(static_cast<size_t>(len));
    return out;
}

cell SetAmxString(AMX* amx, cell dest_param, cell size_param,
                  const std::string& value) {
    cell* addr = nullptr;
    if (amx_GetAddr(amx, dest_param, &addr) != AMX_ERR_NONE || !addr) return 0;
    int size = static_cast<int>(size_param);
    if (size <= 0) return 0;
    amx_SetString(addr, value.c_str(), 0, 0, size);
    return 1;
}

// Like SetAmxString, but returns the number of characters copied
// (truncated to fit dest, excluding the NUL terminator) instead of 1.
// Used by the QR matrix natives, whose contract is a copied length;
// the older natives keep their historical return value.
cell SetAmxStringLen(AMX* amx, cell dest_param, cell size_param,
                     const std::string& value) {
    cell* addr = nullptr;
    if (amx_GetAddr(amx, dest_param, &addr) != AMX_ERR_NONE || !addr) return 0;
    int size = static_cast<int>(size_param);
    if (size <= 0) return 0;
    amx_SetString(addr, value.c_str(), 0, 0, size);
    size_t copied = std::min(value.size(), static_cast<size_t>(size - 1));
    return static_cast<cell>(copied);
}

// One-entry QR matrix cache: rendering a code asks for the size and then
// every row of the same payload, and re-encoding per row would repeat
// the mask search dozens of times. Keyed by the payload text itself, so
// invoice and free-text natives share it. Natives only run on the
// server main thread, so no locking is needed.
const std::vector<std::string>& CachedQrRows(const std::string& text) {
    static std::string cache_text;
    static std::vector<std::string> cache_rows;
    if (text != cache_text) {
        cache_text = text;
        cache_rows = qris::QrMatrixRows(text);
    }
    return cache_rows;
}

qris::Provider ResolveProvider(cell p) {
    if (p == 0) return qris::Provider::Midtrans;
    if (p == 1) return qris::Provider::Xendit;
    return g_manager ? g_manager->cfg().default_provider
                     : qris::Provider::Midtrans;
}

bool GetInvoiceField(cell invoice_id, qris::Invoice& inv) {
    return g_manager && g_manager->store().Get(static_cast<int>(invoice_id), inv);
}

// ---- natives ----
cell AMX_NATIVE_CALL n_QRIS_CreateInvoice(AMX* amx, cell* params) {
    // (playerid, amount, reference, description, expiry_seconds, provider)
    if (!g_manager) return 0;
    int playerid = static_cast<int>(params[1]);
    if (playerid == 65535) playerid = -1; // INVALID_PLAYER_ID
    return g_manager->CreateInvoice(playerid, params[2],
                                    GetAmxString(amx, params[3]),
                                    GetAmxString(amx, params[4]),
                                    static_cast<int>(params[5]),
                                    ResolveProvider(params[6]));
}
cell AMX_NATIVE_CALL n_QRIS_CancelInvoice(AMX*, cell* params) {
    return g_manager && g_manager->CancelInvoice(static_cast<int>(params[1])) ? 1 : 0;
}
cell AMX_NATIVE_CALL n_QRIS_CheckStatus(AMX*, cell* params) {
    return g_manager && g_manager->CheckStatus(static_cast<int>(params[1])) ? 1 : 0;
}
cell AMX_NATIVE_CALL n_QRIS_RefundInvoice(AMX* amx, cell* params) {
    return g_manager && g_manager->RefundInvoice(static_cast<int>(params[1]),
                                                 params[2],
                                                 GetAmxString(amx, params[3]))
               ? 1 : 0;
}
cell AMX_NATIVE_CALL n_QRIS_GetStatus(AMX*, cell* params) {
    qris::Invoice inv;
    return GetInvoiceField(params[1], inv) ? static_cast<cell>(inv.status) : 0;
}
cell AMX_NATIVE_CALL n_QRIS_GetAmount(AMX*, cell* params) {
    qris::Invoice inv;
    return GetInvoiceField(params[1], inv) ? static_cast<cell>(inv.amount) : 0;
}
cell AMX_NATIVE_CALL n_QRIS_GetProvider(AMX*, cell* params) {
    qris::Invoice inv;
    return GetInvoiceField(params[1], inv) ? static_cast<cell>(inv.provider) : -1;
}
cell AMX_NATIVE_CALL n_QRIS_GetOrderId(AMX* amx, cell* params) {
    qris::Invoice inv;
    if (!GetInvoiceField(params[1], inv)) return 0;
    return SetAmxString(amx, params[2], params[3], inv.order_id);
}
cell AMX_NATIVE_CALL n_QRIS_GetQRString(AMX* amx, cell* params) {
    qris::Invoice inv;
    if (!GetInvoiceField(params[1], inv)) return 0;
    return SetAmxString(amx, params[2], params[3], inv.qr_string);
}
cell AMX_NATIVE_CALL n_QRIS_GetQRUrl(AMX* amx, cell* params) {
    qris::Invoice inv;
    if (!GetInvoiceField(params[1], inv)) return 0;
    return SetAmxString(amx, params[2], params[3], inv.qr_url);
}
cell AMX_NATIVE_CALL n_QRIS_GetReference(AMX* amx, cell* params) {
    qris::Invoice inv;
    if (!GetInvoiceField(params[1], inv)) return 0;
    return SetAmxString(amx, params[2], params[3], inv.reference);
}
cell AMX_NATIVE_CALL n_QRIS_GetQRSize(AMX*, cell* params) {
    qris::Invoice inv;
    if (!GetInvoiceField(params[1], inv) || inv.qr_string.empty()) return 0;
    return static_cast<cell>(CachedQrRows(inv.qr_string).size());
}
cell AMX_NATIVE_CALL n_QRIS_GetQRRow(AMX* amx, cell* params) {
    // (invoiceid, row, dest, size)
    qris::Invoice inv;
    std::string row_str;
    if (GetInvoiceField(params[1], inv) && !inv.qr_string.empty()) {
        const std::vector<std::string>& rows = CachedQrRows(inv.qr_string);
        int row = static_cast<int>(params[2]);
        if (row >= 0 && row < static_cast<int>(rows.size()))
            row_str = rows[static_cast<size_t>(row)];
    }
    return SetAmxStringLen(amx, params[3], params[4], row_str);
}
cell AMX_NATIVE_CALL n_QRIS_TextQRSize(AMX* amx, cell* params) {
    return static_cast<cell>(CachedQrRows(GetAmxString(amx, params[1])).size());
}
cell AMX_NATIVE_CALL n_QRIS_TextQRRow(AMX* amx, cell* params) {
    // (text, row, dest, size)
    const std::vector<std::string>& rows =
        CachedQrRows(GetAmxString(amx, params[1]));
    int row = static_cast<int>(params[2]);
    std::string row_str;
    if (row >= 0 && row < static_cast<int>(rows.size()))
        row_str = rows[static_cast<size_t>(row)];
    return SetAmxStringLen(amx, params[3], params[4], row_str);
}
cell AMX_NATIVE_CALL n_QRIS_IsReady(AMX*, cell* params) {
    return g_manager && g_manager->cfg().ProviderReady(ResolveProvider(params[1]))
               ? 1 : 0;
}

const AMX_NATIVE_INFO kNatives[] = {
    {"QRIS_CreateInvoice", n_QRIS_CreateInvoice},
    {"QRIS_CancelInvoice", n_QRIS_CancelInvoice},
    {"QRIS_CheckStatus", n_QRIS_CheckStatus},
    {"QRIS_RefundInvoice", n_QRIS_RefundInvoice},
    {"QRIS_GetStatus", n_QRIS_GetStatus},
    {"QRIS_GetAmount", n_QRIS_GetAmount},
    {"QRIS_GetProvider", n_QRIS_GetProvider},
    {"QRIS_GetOrderId", n_QRIS_GetOrderId},
    {"QRIS_GetQRString", n_QRIS_GetQRString},
    {"QRIS_GetQRUrl", n_QRIS_GetQRUrl},
    {"QRIS_GetReference", n_QRIS_GetReference},
    {"QRIS_GetQRSize", n_QRIS_GetQRSize},
    {"QRIS_GetQRRow", n_QRIS_GetQRRow},
    {"QRIS_TextQRSize", n_QRIS_TextQRSize},
    {"QRIS_TextQRRow", n_QRIS_TextQRRow},
    {"QRIS_IsReady", n_QRIS_IsReady},
    {nullptr, nullptr},
};

// ---- forward dispatch (main thread, from ProcessTick) ----
void CallForward(AMX* amx, const char* name, const qris::Event& ev) {
    int index = 0;
    if (amx_FindPublic(amx, name, &index) != AMX_ERR_NONE) return;
    // Push in reverse argument order.
    std::vector<cell> heap_addrs;
    auto push_str = [&](const std::string& s) {
        cell addr = 0;
        amx_PushString(amx, &addr, nullptr, s.c_str(), 0, 0);
        heap_addrs.push_back(addr);
    };
    using qris::Event;
    switch (ev.type) {
        case Event::Type::Created:
            // (invoiceid, playerid, success, order_id, qr_string, qr_url)
            push_str(ev.qr_url);
            push_str(ev.qr_string);
            push_str(ev.order_id);
            amx_Push(amx, ev.success ? 1 : 0);
            amx_Push(amx, ev.playerid);
            amx_Push(amx, ev.invoice_id);
            break;
        case Event::Type::Paid:
            // (invoiceid, playerid, amount, order_id, reference)
            push_str(ev.reference);
            push_str(ev.order_id);
            amx_Push(amx, static_cast<cell>(ev.amount));
            amx_Push(amx, ev.playerid);
            amx_Push(amx, ev.invoice_id);
            break;
        case Event::Type::Expired:
            push_str(ev.order_id);
            amx_Push(amx, ev.playerid);
            amx_Push(amx, ev.invoice_id);
            break;
        case Event::Type::Failed:
            push_str(ev.reason);
            push_str(ev.order_id);
            amx_Push(amx, ev.playerid);
            amx_Push(amx, ev.invoice_id);
            break;
        case Event::Type::StatusChange:
            push_str(ev.order_id);
            amx_Push(amx, static_cast<cell>(ev.new_status));
            amx_Push(amx, static_cast<cell>(ev.old_status));
            amx_Push(amx, ev.playerid);
            amx_Push(amx, ev.invoice_id);
            break;
    }
    cell retval = 0;
    amx_Exec(amx, &retval, index);
    for (cell addr : heap_addrs) amx_Release(amx, addr);
}

const char* ForwardName(qris::Event::Type t) {
    using qris::Event;
    switch (t) {
        case Event::Type::Created: return "OnQRISCreated";
        case Event::Type::Paid: return "OnQRISPaid";
        case Event::Type::Expired: return "OnQRIExpired";
        case Event::Type::Failed: return "OnQRISFailed";
        case Event::Type::StatusChange: return "OnQRISStatusChange";
    }
    return "";
}

} // namespace

PLUGIN_EXPORT unsigned int PLUGIN_CALL Supports() {
    return SUPPORTS_VERSION | SUPPORTS_AMX_NATIVES | SUPPORTS_PROCESS_TICK;
}

PLUGIN_EXPORT bool PLUGIN_CALL Load(void** ppData) {
    pAMXFunctions = ppData[PLUGIN_DATA_AMX_EXPORTS];
    logprintf_ = reinterpret_cast<logprintf_t>(ppData[PLUGIN_DATA_LOGPRINTF]);

    qris::Config cfg = qris::LoadConfig("qris.cfg");
    g_manager = std::make_unique<qris::Manager>(cfg, LogLine);
    std::string error;
    if (!g_manager->Start(error)) {
        LogLine("[qris] webhook server failed to start: " + error +
                " (polling-only mode still requires the port; fix qris.cfg)");
        // Keep the plugin loaded: natives report not-ready via failures,
        // and the owner sees the error instead of a silent unload.
    }
    LogLine("[qris] samp-qris 0.1.0 loaded | midtrans key " +
            std::string(cfg.midtrans_server_key.empty() ? "MISSING" : "set") +
            (cfg.midtrans_production ? " (production)" : " (sandbox)") +
            " | xendit key " +
            std::string(cfg.xendit_secret_key.empty() ? "MISSING" : "set"));
    return true;
}

PLUGIN_EXPORT void PLUGIN_CALL Unload() {
    if (g_manager) {
        g_manager->Stop();
        g_manager.reset();
    }
    LogLine("[qris] samp-qris unloaded");
}

PLUGIN_EXPORT int PLUGIN_CALL AmxLoad(AMX* amx) {
    {
        std::lock_guard<std::mutex> lock(g_amx_mutex);
        g_amx_list.push_back(amx);
    }
    amx_Register(amx, kNatives, -1);
    return AMX_ERR_NONE;
}

PLUGIN_EXPORT int PLUGIN_CALL AmxUnload(AMX* amx) {
    std::lock_guard<std::mutex> lock(g_amx_mutex);
    g_amx_list.erase(std::remove(g_amx_list.begin(), g_amx_list.end(), amx),
                     g_amx_list.end());
    return AMX_ERR_NONE;
}

PLUGIN_EXPORT void PLUGIN_CALL ProcessTick() {
    if (!g_manager) return;
    std::vector<qris::Event> events = g_manager->DrainEvents();
    if (events.empty()) return;
    std::vector<AMX*> amxs;
    {
        std::lock_guard<std::mutex> lock(g_amx_mutex);
        amxs = g_amx_list;
    }
    for (const auto& ev : events)
        for (AMX* amx : amxs) CallForward(amx, ForwardName(ev.type), ev);
}
