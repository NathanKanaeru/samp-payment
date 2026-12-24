# samp-payment

A SA-MP / open.mp server plugin that lets players pay with **all common
payment methods** — Indonesian QRIS/VA/e-wallet/retail and international
PayPal, Stripe Checkout, and crypto — through one Pawn API. Create a
payment from Pawn, show the player the structured instruction (QR code,
VA number, retail payment code, redirect/checkout URL, crypto address),
and grant the purchased item when `OnPaymentPaid()` fires exactly once.

> Renamed from **samp-qris** (GitHub redirects the old URL). The legacy
> `QRIS_` API, `qris.inc`, `qris_textdraw.inc`, `qris.cfg`, and the
> `qris.so`/`qris.dll` binary names keep working unchanged; the generic
> API is `PAY_` in `payment.inc` with `payment.cfg`.

## Provider x method matrix

| Provider | Methods | Currencies | Webhook verification |
|---|---|---|---|
| **Midtrans** Core API + Snap | QRIS, VA BCA/BNI/BRI/Permata/CIMB/Danamon/BSI/SeaBank/Saqu/other, Mandiri Bill, GoPay, ShopeePay, OVO/DANA (Snap/BI-SNAP where Core API does not offer them), Indomaret/Alfamart/Alfamidi/DAN+DAN, Akulaku, Kredivo, card via frontend `token_id`, Snap hosted (all active methods) | IDR | SHA512 `signature_key` |
| **Xendit** Payments API v3 | QRIS, VA (BCA/BNI/BRI/Mandiri/Permata/BSI/BJB/CIMB/Danamon/DBS/BNC/BSS/INA/Muamalat/Sahabat Sampoerna), e-wallet OVO/DANA/LinkAja/ShopeePay/AstraPay/JeniusPay/GoPay, retail Alfamart/Indomaret, card token, PayLater Akulaku/Kredivo, direct debit, hosted invoice | IDR (+ account currencies) | `x-callback-token` |
| **PayPal** Orders v2 | PayPal balance, cards, Pay Later, Venmo (US) via approve link; auto-capture on approval | PayPal-supported (USD, EUR, ...) | `verify-webhook-signature` postback, raw body |
| **Stripe** Checkout hosted | Every method active on the Stripe account (cards, Apple/Google Pay, Link, local methods by country) | Stripe-supported | `Stripe-Signature` HMAC-SHA256, 300s tolerance |
| **NOWPayments** | Crypto (BTC, ETH, USDT, 100+ tickers as `channel`) | Fiat price + crypto pay | IPN HMAC-SHA512 sorted-JSON |

Amounts are **minor units**: IDR/JPY/KRW whole, USD/EUR cents
(`1050` = $10.50). Channels must be activated on the merchant account;
an inactive channel returns a clear gateway error, never a fake success.
Card numbers never touch the plugin — only frontend tokens / hosted pages.

> **Status:** Midtrans QRIS sandbox flow is **live-proven** (24 Dec 2026,
> see below). All other providers/methods are **mock-proven** (host tests
> 134/134 against fixtures + mock gateways) and wait for sandbox keys
> for live proof: PayPal sandbox app, Stripe test keys, Xendit test key,
> NOWPayments API key. See [docs/API-COVERAGE.md](docs/API-COVERAGE.md)
> for the per-method ledger with honest labels.

Bahasa Indonesia guide: [docs/PANDUAN-ID.md](docs/PANDUAN-ID.md).
Generic example: [examples/donasi-multi-metode.pwn](examples/donasi-multi-metode.pwn).

## Features

- **Two providers, one Pawn API.** Midtrans Core API QRIS and Xendit
  Payments API v3 behind the same natives and callbacks. Pick the
  default provider in `qris.cfg`, or override per invoice.
- **Verified webhooks.** Midtrans notifications are verified with the
  SHA512 `signature_key` (`order_id + status_code + gross_amount +
  server_key`); Xendit webhooks are verified against the
  `x-callback-token` header. Both comparisons are constant-time, and a
  failed verification changes no state.
- **Idempotent payment handling.** Duplicate webhooks, out-of-order
  notifications (e.g. a late `pending` after `settlement`), and
  webhook/polling races never grant a payment twice: `OnQRISPaid`
  fires once per invoice.
- **Amount binding.** The amount reported by the provider must match
  the invoice amount exactly before an invoice can become `PAID`; a
  mismatched notification is rejected.
- **Polling fallback.** If a webhook never arrives (proxy down, URL
  misconfigured), the plugin polls the provider status endpoint every
  `poll_interval_seconds` until the invoice reaches a final state.
  `QRIS_CheckStatus` triggers the same check on demand.
- **Explicit status machine.** `PENDING` is the only non-final state;
  `PAID`, `EXPIRED`, `CANCELLED`, `FAILED`, and `REFUNDED` are
  terminal. Every transition is reported through
  `OnQRISStatusChange`, with dedicated callbacks for created / paid /
  expired / failed.
- **Cancel and refund natives.** Cancel a still-pending invoice so its
  QR can no longer be paid, or refund a paid invoice fully or
  partially (subject to provider/issuer rules — see limitations).
- **QR as string and/or image URL.** Midtrans supplies a QR image URL
  (`actions generate-qr-code`) and may supply a raw `qr_string`;
  Xendit supplies the raw EMVCo `qr_string` to render yourself.
  Either may be empty depending on provider, so handle both.
- **In-game QR textdraw.** The plugin embeds a QR encoder (Nayuki
  qrcodegen, EC level L) and exposes the module matrix row by row;
  `pawno/include/qris_textdraw.inc` renders it as textdraws so the
  player scans the QR straight off the screen with a second
  phone/e-wallet instead of typing a URL. Every horizontal run of
  black modules is one global box textdraw over a white panel, shown
  only to the paying player. A 245-char payload is QR version 8
  (49 modules, ~660 textdraws); display is capped at version 11
  (61 modules). Because the draws come from the 2048 global pool
  your gamemode also uses, QR *sessions* are limited instead: at
  most `QRIS_TD_MAX_ACTIVE` panels (default 1, settable 1-3) are on
  screen at once, further requests join a FIFO queue (return
  `QRIS_TD_QUEUED`) and appear automatically when the active session
  ends. If the pool still cannot fit a panel, the player gets a chat
  error and the call returns `QRIS_TD_ERR_POOL` so you can send the
  QR image URL as fallback. Verified 2026-12-24 in a real client
  (DjavaLauncher/samptest on a phone, 1920x1080): the screenshot
  decodes with ZXing to the exact 245-char payload, every module
  centre sampling correctly.
- Amounts are whole Indonesian rupiah (IDR), validated to
  `QRIS_MIN_AMOUNT` (1,500) .. `QRIS_MAX_AMOUNT` (10,000,000).

## Installation

You need three pieces: the plugin binary, the Pawn include, and a
config file with your provider keys.

### 1. Plugin binary

Copy the binary for your platform into the server's `plugins/` folder:

- Linux: `plugins/qris.so` (32-bit, matching the SA-MP/open.mp server)
- Windows: `plugins/qris.dll` (Win32)

**SA-MP** — add it to `server.cfg`:

```ini
# Linux
plugins qris.so
# Windows
plugins qris
```

**open.mp** — add it to `config.json` under `pawn.legacy_plugins`:

```json
{
  "pawn": {
    "legacy_plugins": ["qris"]
  }
}
```

### 2. Pawn include

Copy `pawno/include/qris.inc` into your compiler's include folder
(e.g. `pawno/include/` or `qawno/include/`) and include it in your
gamemode/filterscript:

```pawn
#include <qris>
```

### 3. Configuration

Copy [`qris.cfg.example`](qris.cfg.example) to `qris.cfg` next to
`server.cfg` / `config.json` and fill in your keys. See
[Configuration](#configuration) below. Never commit the real
`qris.cfg` to git.

### 4. Webhook endpoint

Providers confirm payments by POSTing to a public HTTPS URL that must
reach the plugin's local webhook server (default `127.0.0.1:7780`).
Put a reverse proxy in front of it — see
[Webhook & reverse proxy](#webhook--reverse-proxy). Without a reachable
webhook URL the plugin still works via polling, but confirmation is
slower and depends on the poll interval.

## Quick start

A minimal `/donasi` (donation) command. The full, commented example —
with `/cekdonasi`, `/batalkandonasi`, amount parsing, and
double-grant protection — is in
[`examples/donasi-qris.pwn`](examples/donasi-qris.pwn).

```pawn
#include <open.mp>
#include <qris>

public OnPlayerCommandText(playerid, cmdtext[])
{
    if (!strcmp(cmdtext, "/donasi", true))
    {
        if (!QRIS_IsReady())
        {
            SendClientMessage(playerid, -1, "[QRIS] Payments are unavailable right now.");
            return 1;
        }

        // Reference must be unique per invoice; use your account id
        // in a real server, not the playerid.
        new reference[64];
        format(reference, sizeof reference, "donasi_%d_%d", playerid, gettime());

        // Amount in IDR, QR valid for 900 seconds (15 minutes).
        new invoiceid = QRIS_CreateInvoice(playerid, 10000, reference,
                                           "Donasi server", 900);
        if (invoiceid == QRIS_INVALID_INVOICE)
        {
            SendClientMessage(playerid, -1, "[QRIS] Could not create the invoice.");
            return 1;
        }
        SendClientMessage(playerid, -1, "[QRIS] Creating your QR code, please wait...");
        return 1;
    }
    return 0;
}

// The QR code arrives asynchronously here.
public OnQRISCreated(invoiceid, playerid, success, const order_id[],
                     const qr_string[], const qr_url[])
{
    if (!success)
    {
        if (IsPlayerConnected(playerid))
            SendClientMessage(playerid, -1, "[QRIS] Failed to create QR, try again.");
        return 1;
    }
    if (IsPlayerConnected(playerid))
    {
        // qr_url is a ready-made QR image (Midtrans). With Xendit,
        // qr_string holds the raw payload to render as a QR image
        // yourself (dialog, Discord, web page, ...).
        // Note: SA-MP chat truncates at 144 characters - use a dialog
        // or Discord if the URL is longer.
        SendClientMessage(playerid, -1, "[QRIS] Scan this QRIS code to pay:");
        if (strlen(qr_url) > 0)
            SendClientMessage(playerid, -1, qr_url);
    }
    return 1;
}

// Payment confirmed. Grant the reward HERE, never earlier, and make
// it idempotent. The player may have disconnected - check first, and
// persist the reward against the account/reference for offline players.
public OnQRISPaid(invoiceid, playerid, amount, const order_id[], const reference[])
{
    if (IsPlayerConnected(playerid))
        SendClientMessage(playerid, -1, "[QRIS] Payment received, thank you!");
    return 1;
}

public OnQRIExpired(invoiceid, playerid, const order_id[])
{
    if (IsPlayerConnected(playerid))
        SendClientMessage(playerid, -1, "[QRIS] Invoice expired, create a new one.");
    return 1;
}
```

Flow summary:

1. `QRIS_CreateInvoice()` returns an invoice id immediately, but
   creation is asynchronous — wait for `OnQRISCreated()` for the order
   id and QR code.
2. The player scans the QR with any QRIS-capable app (mobile banking,
   e-wallet) and confirms.
3. `OnQRISPaid()` fires exactly once when payment is confirmed via
   verified webhook or polling. Grant the reward there.
4. If unpaid, `OnQRIExpired()` fires at expiry; creation/payment
   failures fire `OnQRISFailed()`.

## Pawn API

Full signatures and parameter docs are in
[`pawno/include/qris.inc`](pawno/include/qris.inc). Callbacks are
optional — implement only the ones you need, as `public` functions
matching the forwards exactly.

### Natives

| Native | Description |
|---|---|
| `QRIS_CreateInvoice(playerid, amount, const reference[], const description[] = "", expiry_seconds = 0, provider = QRIS_PROVIDER_DEFAULT)` | Start creating an invoice. Returns invoice id > 0, or `QRIS_INVALID_INVOICE` (0) if rejected immediately. The QR arrives in `OnQRISCreated`. |
| `QRIS_CancelInvoice(invoiceid)` | Cancel a still-pending invoice so its QR can no longer be paid. Non-zero on success. |
| `QRIS_CheckStatus(invoiceid)` | Ask the provider for the current status now (async; callbacks fire if it changed). Non-zero if the check started. |
| `QRIS_RefundInvoice(invoiceid, amount, const reason[] = "")` | Refund a paid invoice, fully or partially. Non-zero if accepted. |
| `QRIS_GetStatus(invoiceid)` | Last known `QRIS_STATUS_*`, or `QRIS_STATUS_NONE` for an unknown invoice. Local state only — use `QRIS_CheckStatus` to refresh. |
| `QRIS_GetAmount(invoiceid)` | Invoice amount in IDR, 0 if unknown. |
| `QRIS_GetProvider(invoiceid)` | `QRIS_PROVIDER_*` the invoice was created with. |
| `QRIS_GetOrderId(invoiceid, dest[], size = sizeof dest)` | Copy the provider-side order id into `dest`. Returns characters copied. |
| `QRIS_GetQRString(invoiceid, dest[], size = sizeof dest)` | Copy the raw QRIS payload (EMV string, typically 100+ chars — size `dest` accordingly). |
| `QRIS_GetQRUrl(invoiceid, dest[], size = sizeof dest)` | Copy a URL of the QR image, if the provider supplied one. |
| `QRIS_GetReference(invoiceid, dest[], size = sizeof dest)` | Copy back the reference passed to `QRIS_CreateInvoice`. |
| `QRIS_IsReady(provider = QRIS_PROVIDER_DEFAULT)` | Non-zero if the provider is configured (API key present) and ready. |
| `QRIS_GetQRSize(invoiceid)` | QR modules per side for the invoice's `qr_string` (EC-L, smallest version), 0 if unavailable. Excludes the 4-module quiet zone. |
| `QRIS_GetQRRow(invoiceid, row, dest[], size = sizeof dest)` | Copy one QR row into `dest`: `I` = black module, space = white. Returns characters copied. |
| `QRIS_TextQRSize(const text[])` | Same as `QRIS_GetQRSize` for arbitrary text. |
| `QRIS_TextQRRow(const text[], row, dest[], size = sizeof dest)` | Same as `QRIS_GetQRRow` for arbitrary text. |

Constants: `QRIS_MIN_AMOUNT` = 1500, `QRIS_MAX_AMOUNT` = 10000000,
`QRIS_INVALID_INVOICE` = 0.

### Forwards (callbacks)

| Forward | When it fires |
|---|---|
| `OnQRISCreated(invoiceid, playerid, success, const order_id[], const qr_string[], const qr_url[])` | Async result of `QRIS_CreateInvoice`. `success` non-zero means payable; `qr_string`/`qr_url` may individually be empty depending on provider. |
| `OnQRISPaid(invoiceid, playerid, amount, const order_id[], const reference[])` | Payment confirmed (once per invoice). Grant the reward here. |
| `OnQRIExpired(invoiceid, playerid, const order_id[])` | Invoice expired unpaid; the QR is no longer payable. |
| `OnQRISFailed(invoiceid, playerid, const order_id[], const reason[])` | Creation or payment failed. `reason` is a short human-readable explanation. |
| `OnQRISStatusChange(invoiceid, playerid, old_status, new_status, const order_id[])` | Every status transition, including ones that also fire `OnQRISPaid`/`OnQRIExpired`. Handy for logging and for `CANCELLED`/`REFUNDED`. |

In every callback, `playerid` is the player passed to
`QRIS_CreateInvoice` — they may have disconnected since, so check
`IsPlayerConnected()` before messaging or rewarding them, and persist
rewards by account/reference, not by playerid.

### In-game QR textdraw

Include `qris_textdraw.inc` **after** `qris.inc` and show the QR on
screen from `OnQRISCreated`:

```pawn
#include <qris>
#include <qris_textdraw>

// in OnQRISCreated, on success:
QRIS_ShowQRTextDraw(playerid, invoiceid, 320.0, 224.0, 280.0, 900);
```

`x`/`y` are the panel centre on the 640x448 canvas, `size` the panel
width in canvas units (280 default; keep at least ~240 so modules stay
large enough to scan from a phone camera), and the last argument is an
optional countdown in seconds. The panel auto-hides when the invoice is
paid/expires/fails or the player disconnects; `QRIS_HideQRTextDraw`
hides it manually and is safe to call repeatedly.
`QRIS_ShowTextQRTextDraw(playerid, text[], ...)` renders arbitrary
text the same way. Calibration constants (box line height, 16:9 pitch
compensation) are documented `#define`s at the top of the include.
Session limit: at most `QRIS_TD_MAX_ACTIVE` panels (default 1,
define 1-3 before including `qris_textdraw.inc`) are shown at the
same time server-wide, so a QR panel can never eat the global
textdraw pool your gamemode needs. While a session is active,
further show calls queue FIFO (one entry per player, expiring with
the invoice) and return `QRIS_TD_QUEUED` (-1); the panel appears
automatically when the active session ends (paid/expired/failed/
hidden/disconnect), with optional `OnQRISQRTextDrawShown` /
`OnQRISQRTextDrawQueueExpired` callbacks. If the global pool cannot
fit a panel anyway (gamemode using most of the 2048), the partial
panel is destroyed, the player gets a chat error, and the call
returns `QRIS_TD_ERR_POOL` (-2) — send the QR image URL then.
`QRIS_GetQRTextDrawState(playerid)` reports 0/1/2 (none/shown/
queued). Keep sending the QR image URL in chat as a fallback.

Optional samp-textdraw-streamer mode: with the
[nexquery/samp-textdraw-streamer](https://github.com/nexquery/samp-textdraw-streamer)
plugin loaded next to `qris` (`plugins qris textdraw-streamer`, or
both names in open.mp `pawn.legacy_plugins`), define
`QRIS_USE_TEXTDRAW_STREAMER` and include `textdraw-streamer.inc`
**before** `qris_textdraw.inc`:

```pawn
#include <qris>
#define QRIS_USE_TEXTDRAW_STREAMER
#include <textdraw-streamer>
#include <qris_textdraw>
```

Measured 2026-12-24 on a live server with textdraw-streamer v2.0.4
(branch v2.0.0): creating panels is no longer pool-bound (6,640
dynamic textdraws = 10 panels created, 0 materialised), and a panel
shown this way decodes exactly from a real-client 1920x1080
screenshot. But a panel that is actually on screen still occupies
~664 real global textdraws while visible, so the simultaneous-panel
limit does **not** move: the real pool measured exactly 2048, i.e.
3 panels (1992) fit and a 4th fails. That is why the session limit
above applies in both modes; when a panel still cannot materialise,
the show call detects the unmaterialised rectangles, destroys the
partial panel, messages the player and returns `QRIS_TD_ERR_POOL`
— same contract as without the streamer. The streamer bypasses the
*creation* limit, not the *simultaneously visible* limit; keep the
QR image URL fallback either way.

### Providers

| Value | Meaning |
|---|---|
| `QRIS_PROVIDER_MIDTRANS` (0) | Midtrans Core API QRIS |
| `QRIS_PROVIDER_XENDIT` (1) | Xendit Payments API v3 |
| `QRIS_PROVIDER_DEFAULT` (-1) | Whichever provider `qris.cfg` configures (input only; `QRIS_GetProvider` never returns this for a real invoice) |

### Statuses

| Value | Meaning |
|---|---|
| `QRIS_STATUS_NONE` (0) | Unknown invoice / no status yet |
| `QRIS_STATUS_PENDING` (1) | Created, waiting for payment (only non-final state) |
| `QRIS_STATUS_PAID` (2) | Payment confirmed |
| `QRIS_STATUS_EXPIRED` (3) | Not paid before the expiry time |
| `QRIS_STATUS_CANCELLED` (4) | Cancelled via `QRIS_CancelInvoice` |
| `QRIS_STATUS_FAILED` (5) | Creation or payment failed |
| `QRIS_STATUS_REFUNDED` (6) | Paid invoice was refunded |

Provider statuses are mapped onto these: Midtrans
`pending/settlement/expire/cancel/deny/refund/partial_refund` and
Xendit v3 `REQUIRES_ACTION/SUCCEEDED/EXPIRED/CANCELED/FAILED`.

## Configuration

Copy [`qris.cfg.example`](qris.cfg.example) to `qris.cfg` (next to
`server.cfg` / `config.json`) and fill in your own keys:

| Key | Meaning |
|---|---|
| `provider` | Default provider: `midtrans` or `xendit` |
| `midtrans_server_key` | Midtrans Server Key (dashboard → Settings → Access Keys). Sandbox keys start with `SB-Mid-server-`, production with `Mid-server-`. |
| `midtrans_production` | `0` = sandbox (fake money), `1` = production (real money) |
| `midtrans_acquirer` | QRIS acquirer requested from Midtrans, e.g. `gopay` or `airpay shopee` |
| `xendit_secret_key` | Xendit Secret API Key (dashboard → Settings → Developers → API Keys). Test vs live is decided by the key, not the host. |
| `xendit_callback_token` | Xendit Callback Verification Token (Settings → Developers → Webhooks), used to verify webhooks |
| `webhook_bind` | Local bind address of the plugin webhook server. Keep `127.0.0.1` behind a reverse proxy. |
| `webhook_port` | Local webhook port (default `7780`). Do not expose it directly to the internet when using a proxy. |
| `webhook_path_midtrans` | Path registered as Midtrans Payment Notification URL, e.g. `/qris/midtrans` |
| `webhook_path_xendit` | Path registered as Xendit webhook URL, e.g. `/qris/xendit` |
| `poll_interval_seconds` | Polling fallback interval (default `15`) |
| `default_expiry_seconds` | Default QR lifetime when `expiry_seconds = 0` (default `900` = 15 minutes) |

## Webhook & reverse proxy

The plugin listens for webhooks on plain HTTP at
`webhook_bind:webhook_port` (default `127.0.0.1:7780`). Providers
require a public **HTTPS** URL, so terminate TLS in a reverse proxy
and forward only the two webhook paths. Register the public URLs in
each provider dashboard:

- Midtrans Payment Notification URL:
  `https://pay.example.com/qris/midtrans`
- Xendit webhook URL: `https://pay.example.com/qris/xendit`

### nginx

```nginx
server {
    listen 443 ssl;
    server_name pay.example.com;

    ssl_certificate     /etc/letsencrypt/live/pay.example.com/fullchain.pem;
    ssl_certificate_key /etc/letsencrypt/live/pay.example.com/privkey.pem;

    location /qris/ {
        proxy_pass http://127.0.0.1:7780;
        proxy_set_header Host $host;
        proxy_set_header X-Real-IP $remote_addr;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;
    }
}
```

### Caddy

```caddyfile
pay.example.com {
    reverse_proxy /qris/* 127.0.0.1:7780
}
```

Caddy obtains and renews the TLS certificate automatically. Keep the
plugin port itself firewalled from the internet — only the proxy
should reach it. If webhooks cannot reach the plugin at all, payments
are still confirmed by the polling fallback, just less promptly.

## Security

- **Never commit `qris.cfg`.** It contains your Midtrans Server Key /
  Xendit Secret Key — anyone with them can create charges and refunds
  as you. Keep it out of git (`.gitignore`), out of public repos, and
  out of screenshots/logs. If a key leaks, rotate it in the provider
  dashboard immediately.
- **Webhook verification is mandatory and built in.** Midtrans
  payloads are checked against the SHA512 `signature_key`; Xendit
  payloads against the secret `x-callback-token`. Do not bypass this,
  and keep the Xendit token secret — it is the only proof of origin
  (Xendit does not HMAC-sign the body), which is another reason the
  endpoint must be HTTPS.
- **Amount binding.** An invoice only becomes `PAID` when the
  provider-reported amount matches the invoice amount exactly.
- **Grant rewards only in `OnQRISPaid`, idempotently**, keyed by
  account/reference — never because an invoice was created or a player
  claims they paid. Persist the grant so a disconnect (or a duplicate
  notification) cannot lose or double it.
- Keep `webhook_bind=127.0.0.1` behind the reverse proxy; do not bind
  `0.0.0.0` or open the plugin port to the internet without
  additional protection.
- Start in sandbox/test mode (`midtrans_production=0`, Xendit test
  key) and only switch to production keys after an end-to-end test.

## Building from source

Requirements: CMake ≥ 3.15 and a C++17 compiler. The plugin must be
**32-bit** to load into the SA-MP/open.mp server.

### Linux (32-bit)

Needs 32-bit OpenSSL development libraries (the plugin links
`libssl`/`libcrypto` dynamically; the C/C++ runtime is linked
statically). On Debian/Ubuntu, for example:
`gcc-multilib g++-multilib libssl-dev:i386`.

```bash
cmake -S . -B build \
  -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 \
  -DCMAKE_EXE_LINKER_FLAGS=-m32 -DCMAKE_SHARED_LINKER_FLAGS=-m32
cmake --build build --config Release
# Result: build/artifact/plugins/qris.so
```

If CMake picks the 64-bit OpenSSL, point it at the i386 install with
`-DOPENSSL_ROOT_DIR=<path-to-i386-openssl>`. The host running the
server needs the matching 32-bit `libssl3`/`libcrypto3` installed.

### Windows (Win32)

Uses only Windows system DLLs (WinHTTP + BCrypt) and a static MSVC
runtime (`/MT`), so no VC++ Redistributable is needed on the server.

```bat
cmake -S . -B build -A Win32
cmake --build build --config Release
:: Result: build\artifact\plugins\qris.dll
```

### Tests

Host tests (unit + mock-gateway integration) build separately from
the 32-bit plugin; a native-architecture build is fine:

```bash
cmake -S . -B build-tests -DQRIS_BUILD_TESTS=ON
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
# or run directly: ./build-tests/artifact/qris-tests
```

Current state: **52/52 host tests passing** — signature verification,
status machine, idempotency, input validation, provider fixture
parsing, and mock-gateway integration (charge → webhook → paid once,
duplicate webhook, bad signature → 401, amount mismatch rejected,
polling fallback, Xendit webhook token). These are mock tests, not
live provider tests; see
[docs/API-COVERAGE.md](docs/API-COVERAGE.md).

## Honest limitations

- **Midtrans sandbox is live-proven, Xendit is not.** On 24 Dec 2026
  the Linux plugin on a real SA-MP server ran the full Midtrans
  sandbox flow (charge with `qr_string`, simulator payment,
  `settlement`, `OnQRISPaid` once via polling, live cancel). Not yet
  proven live: the Midtrans webhook path (needs a public HTTPS URL),
  expire/refund, the `airpay shopee` acquirer, and everything Xendit
  (e.g. `channel_properties` echo behaviour, the exact
  `payment_request.expiry` payload). Test those in sandbox before
  production.
- **Windows is not live-tested.** The Win32 build exists, but it has
  not been run on a live SA-MP/open.mp Windows server yet.
- **QR textdraw is client-proven on mobile, not yet on PC.** The
  box-run rendering was verified 2026-12-24 in DjavaLauncher/samptest
  on a real phone (1920x1080 screenshot, ZXing decode exact, 0/2401
  module centres wrong). An earlier glyph-row design decoded in
  simulation but whole row groups never rendered in that client, so
  it was scrapped. PC client rendering and a physical camera scan of
  the screen have not been tested yet; the geometry is compensated
  for 16:9 screens (on 4:3 modules render taller than wide). The
  QR sessions are limited to `QRIS_TD_MAX_ACTIVE` panels at once
  (default 1) with a FIFO queue, so panels cannot starve your
  gamemode's own textdraws; a panel that still cannot fit the pool
  returns `QRIS_TD_ERR_POOL` for the URL fallback.
- **Cancel is live-proven (Midtrans); refund is not tested yet**, and refund success
  ultimately depends on the issuer: windows are short (Xendit QRIS
  refund validity is 7 days with per-issuer exceptions; Midtrans
  windows vary by acquirer/issuer, roughly 7 days off-us and longer
  on-us), some issuers do not support partial refunds, and refunds
  only return to the original funding source. Verify your account's
  refund capability (it may need activation) before promising refunds
  to players.
- **Settlement is not instant cash.** Xendit's QRIS channel page lists
  settlement at T+1 working day; Midtrans settlement timing was not
  verified from official docs during research (secondary sources
  suggest funds are withdrawable after roughly 3 working days). The
  plugin confirms payment immediately; when the money reaches your
  bank account is between you and the provider.
- **Fees (MDR) reduce what you receive.** Midtrans' pricing page lists
  QRIS at 0.7% per transaction; Xendit QRIS pricing was not verified
  from an official page during research (secondary sources mention
  0.7% incl. VAT above Rp100,000, 0% MDR at or below Rp100,000 for
  regular merchants since 1 Oct 2026, plus a possible fixed processing
  fee — all unverified). Final fees follow your merchant contract;
  check your dashboard before pricing small donations.
- Amounts are limited to Rp1,500–Rp10,000,000 per invoice (QRIS
  network maximum is Rp10,000,000).
- Midtrans expiry scheduling is only reliable for expiries of
  15 minutes or more; shorter QR lifetimes rely on the plugin's own
  timer plus provider status checks, so a QR may remain technically
  payable at the provider slightly longer than your countdown shows.
- One plugin instance serves one server process; invoice state is
  in-memory. If the server restarts with pending invoices, reconcile
  from the provider dashboard (order ids are in your logs/callbacks).

## Documentation

- [docs/PANDUAN-ID.md](docs/PANDUAN-ID.md) — step-by-step guide in
  Bahasa Indonesia for server owners (provider signup, config,
  reverse proxy, sandbox testing, troubleshooting).
- [docs/API-COVERAGE.md](docs/API-COVERAGE.md) — per-feature coverage
  ledger: what is proven by host/mock tests and what is not yet
  live-tested.
- [docs/PROVIDER-RESEARCH.md](docs/PROVIDER-RESEARCH.md) — research
  notes from the official Midtrans/Xendit docs that this plugin is
  built on, including fields marked unverified.

## License

MIT — see [LICENSE](LICENSE). Copyright (c) 2026 NathanKanaeru.
