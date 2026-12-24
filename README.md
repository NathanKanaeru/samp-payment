# samp-payment

[![Build](https://github.com/NathanKanaeru/samp-payment/actions/workflows/build.yml/badge.svg)](https://github.com/NathanKanaeru/samp-payment/actions/workflows/build.yml)
[![Release](https://img.shields.io/badge/release-v0.1.0-blue)](https://github.com/NathanKanaeru/samp-payment/releases/tag/v0.1.0)
[![License: MIT](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-lightgrey)](#installation)

A SA-MP / open.mp server plugin that lets players pay with the payment
methods they already use — Indonesian **QRIS**, virtual accounts,
e-wallets and retail outlets, plus international **PayPal**,
**Stripe Checkout** and **crypto** — through one Pawn API, backed by
five providers: **Midtrans**, **Xendit**, **PayPal**, **Stripe** and
**NOWPayments**.

Create a payment from Pawn, show the player the structured payment
instruction (QR code, VA number, retail payment code, redirect /
checkout URL, crypto address), and grant the purchased item when
`OnPaymentPaid()` fires — exactly once per invoice. QRIS codes can
also be drawn **in-game as textdraws**, so the player scans the QR
straight off the screen with a second phone or e-wallet app.

> **Renamed from samp-qris.** GitHub redirects the old repository URL.
> The legacy `QRIS_` API (`qris.inc`), `qris_textdraw.inc`, `qris.cfg`
> and the `qris.so` / `qris.dll` binary names keep working unchanged;
> the generic multi-provider API is `PAY_` in `payment.inc` with
> `payment.cfg`.

Bahasa Indonesia guide: [docs/PANDUAN-ID.md](docs/PANDUAN-ID.md) ·
Wiki: [wiki/Home.md](wiki/Home.md) ·
Per-method proof ledger: [docs/API-COVERAGE.md](docs/API-COVERAGE.md)

## Highlights

- **Five providers, one Pawn API.** Pick a provider and method per
  payment, or use the configured default. Amounts are minor units of
  the currency (IDR whole rupiah, USD/EUR cents), so the same code
  sells a Rp10.000 VIP package and a $5.00 one.
- **Verified webhooks for every provider** — Midtrans SHA512
  `signature_key`, Xendit `x-callback-token`, PayPal
  `verify-webhook-signature` postback on the raw body, Stripe
  `Stripe-Signature` HMAC-SHA256 with a 300-second tolerance, and
  NOWPayments IPN HMAC-SHA512. Signature comparisons are constant-time
  and a failed verification changes no state.
- **Exactly-once payment handling.** Duplicate webhooks, out-of-order
  notifications (a late `pending` after `settlement`) and
  webhook/polling races never grant a payment twice. The
  provider-reported amount and currency must match the invoice exactly
  before it can become `PAID`.
- **Polling fallback.** If a webhook never arrives (proxy down, URL
  misconfigured, no public HTTPS yet), the plugin polls the provider
  status endpoint every `poll_interval_seconds` (default 15) until the
  invoice reaches a final state. `PAY_CheckStatus` /
  `QRIS_CheckStatus` trigger the same check on demand.
- **Structured payment instructions.** `OnPaymentCreated` tells your
  script exactly what to show: QR string/URL, VA number, retail
  payment code, Mandiri bill key, redirect/deeplink, hosted checkout
  URL, or crypto address — with a human-readable label.
- **In-game QR textdraw.** An embedded QR encoder (Nayuki qrcodegen,
  EC level L) plus `qris_textdraw.inc` render the QRIS code on the
  player's screen with session limits and a FIFO queue, so panels can
  never starve your gamemode's global textdraw pool. See
  [In-game QR textdraw](#in-game-qr-textdraw).
- **Card numbers never touch the plugin.** Cards go through frontend
  tokenization (`token_id` + 3DS redirect) or hosted checkout pages
  only — there is no code path that accepts a raw card number.
- **Explicit status machine.** `PENDING` is the only non-final state;
  `PAID`, `EXPIRED`, `CANCELLED`, `FAILED` and `REFUNDED` are
  terminal. Cancel and refund natives are included (refund success
  still depends on provider/issuer rules).

## Providers and methods

Channels must be activated on your merchant account first; an
inactive channel returns a clear gateway error, never a fake success.

| Provider | Methods | Currencies | Webhook verification |
|---|---|---|---|
| **Midtrans** Core API + Snap | QRIS; VA BCA / BNI / BRI / Permata / CIMB, plus Danamon / BSI / SeaBank / Saqu / other banks via Snap; Mandiri Bill (echannel); GoPay; ShopeePay; OVO; DANA via Snap / BI-SNAP; retail Indomaret / Alfamart / Alfamidi / DAN+DAN; Akulaku; Kredivo; card via frontend `token_id` + 3DS; Snap hosted checkout with `enabled_payments` | IDR | SHA512 `signature_key` |
| **Xendit** Payments API v3 | QRIS; VA for 13 banks — BCA / BNI / BRI / Mandiri / Permata / BSI / BJB / CIMB / BSS / BNC / Muamalat / DBS / INA (note: **no Danamon VA** on Xendit); e-wallets OVO / DANA / LinkAja / ShopeePay / AstraPay / JeniusPay / GoPay; retail Alfamart / Indomaret; card token; PayLater Akulaku / Kredivo; direct debit BRI / Mandiri / BCA; hosted invoice | IDR (+ account currencies) | `x-callback-token` header |
| **PayPal** Orders API v2 | PayPal balance, cards, Pay Later and Venmo (US) through the approve link; OAuth token caching; automatic capture after the buyer approves; refunds | PayPal-supported (USD, EUR, …) | `verify-webhook-signature` postback, raw body |
| **Stripe** hosted Checkout | Every payment method active on the Stripe account (cards, Apple Pay / Google Pay, Link, local methods by country); refunds; session expiry | Stripe-supported | `Stripe-Signature` HMAC-SHA256, 300 s tolerance |
| **NOWPayments** | Crypto — 100+ tickers selected by channel (BTC, ETH, USDT, …); fiat price, crypto payment | Fiat price + crypto pay | IPN HMAC-SHA512 over sorted JSON |

Amounts are **minor units**: IDR/JPY/KRW are whole units
(`10000` = Rp10.000), USD/EUR use cents (`1050` = $10.50). QRIS
amounts are validated to **Rp1.500–Rp10.000.000**
(`QRIS_MIN_AMOUNT` .. `QRIS_MAX_AMOUNT`).

## Proof status (honest labels)

This is a v0.1.0 release. What has actually been proven, and how:

| Area | Status |
|---|---|
| Midtrans QRIS | **Live-proven** in sandbox end-to-end, 24 Dec 2026: charge, simulator payment, `settlement`, `OnQRISPaid` exactly once via polling, and live cancel. |
| PayPal | **Live-proven** in sandbox end-to-end, 24 Dec 2026: USD 1.00 order created, buyer approval, polling auto-capture, paid exactly once, refund `COMPLETED`. |
| Stripe | **Live-proven** in sandbox end-to-end, 24 Dec 2026: Checkout USD 1.00, test-card payment, polling paid exactly once, plugin refund succeeded (after a polling fix). Note: Stripe accounts in Indonesia are invite-only. |
| Xendit | **Mock/host-proven, not yet live.** Covered by host tests against fixtures and mock gateways; no live sandbox run yet. |
| NOWPayments | **Mock/host-proven, not yet live.** Same as Xendit. |
| Public webhooks (all providers) | **Mock-proven.** Signature verification and handling are host-tested; live payment detection so far ran through the polling fallback, not a public HTTPS webhook. |
| Host tests | **134/134 passing** (signature verification, status machine, idempotency, amount/currency binding, provider fixture parsing, mock-gateway integration). |
| Windows `qris.dll` | **Build-only.** CI builds the Win32 DLL; it has not been run on a live Windows SA-MP/open.mp server yet. |
| open.mp loading | **Not yet live-tested.** The `pawn.legacy_plugins` path is documented below but unverified on a live open.mp server. |
| QR textdraw | **Client-proven on mobile** (see below); PC client and a physical camera scan are not tested yet. Queue promotion to a second real client is also not yet tested. |

The full per-method ledger is in
[docs/API-COVERAGE.md](docs/API-COVERAGE.md). Test in sandbox/test
mode first, and only switch to production keys after your own
end-to-end run.

## Installation

You need three pieces: the plugin binary, the Pawn includes, and a
config file with your provider keys.

### 1. Plugin binary

Download the release archive for your platform, or build from source
(see [Building from source](#building-from-source)). Copy the binary
into the server's `plugins/` folder:

- **Linux:** `plugins/qris.so` — 32-bit, matching the SA-MP/open.mp
  server. The host needs the 32-bit OpenSSL runtime installed
  (`libssl3` / `libcrypto3` for i386; the C/C++ runtime is linked
  statically).
- **Windows:** `plugins/qris.dll` — Win32. Uses only Windows system
  DLLs (WinHTTP + BCrypt) with a static MSVC runtime, so no VC++
  Redistributable is needed.

**SA-MP** — add it to `server.cfg`:

```ini
# Linux
plugins qris.so
# Windows
plugins qris
```

**open.mp** — add it to `config.json` under `pawn.legacy_plugins`
(not yet live-tested, see [Proof status](#proof-status-honest-labels)):

```json
{
  "pawn": {
    "legacy_plugins": ["qris"]
  }
}
```

### 2. Pawn includes

Copy the includes you use from `pawno/include/` into your compiler's
include folder (e.g. `pawno/include/` or `qawno/include/`):

| Include | Purpose |
|---|---|
| `payment.inc` | Generic multi-provider `PAY_` API (18 natives, 5 forwards) |
| `qris.inc` | Legacy QRIS-only `QRIS_` API (16 natives, 5 forwards), kept fully working |
| `qris_textdraw.inc` | Optional in-game QR textdraw (6 stocks, 3 optional forwards); include **after** `qris.inc` |

### 3. Configuration

Copy [`payment.cfg.example`](payment.cfg.example) to `payment.cfg`
next to `server.cfg` / `config.json` and fill in your keys. The
legacy [`qris.cfg.example`](qris.cfg.example) → `qris.cfg` also works
for Midtrans/Xendit-only setups; when both files exist, `qris.cfg`
values override `payment.cfg`. Every key can instead (or additionally)
be set through an environment variable — `QRIS_<KEY>` or `PAY_<KEY>`
in upper case, e.g. `QRIS_MIDTRANS_SERVER_KEY` — and environment
variables take precedence over the file. See
[Configuration](#configuration). **Never commit the real config file
to git.**

### 4. Webhook endpoint

Providers confirm payments by POSTing to a public HTTPS URL that must
reach the plugin's local webhook server (default `127.0.0.1:7780`).
Put a reverse proxy in front of it — see
[Webhook & reverse proxy](#webhook--reverse-proxy). Without a
reachable webhook URL the plugin still works through the polling
fallback (default every 15 seconds), just less promptly.

## Quick start: QRIS donation

A minimal `/donate` command using the legacy QRIS API. The full,
commented example — amount parsing, `/checkdonation`,
`/canceldonation`, in-game QR textdraw and double-grant protection —
is in [`examples/donasi-qris.pwn`](examples/donasi-qris.pwn).

```pawn
#include <open.mp>
#include <qris>

public OnPlayerCommandText(playerid, cmdtext[])
{
    if (!strcmp(cmdtext, "/donate", true))
    {
        if (!QRIS_IsReady())
        {
            SendClientMessage(playerid, -1, "[QRIS] Payments are unavailable right now.");
            return 1;
        }

        // Reference must be unique per invoice; use your account id
        // in a real server, not the playerid.
        new reference[64];
        format(reference, sizeof reference, "donation_%d_%d", playerid, gettime());

        // Amount in IDR, QR valid for 900 seconds (15 minutes).
        new invoiceid = QRIS_CreateInvoice(playerid, 10000, reference,
                                           "Server donation", 900);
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
        // yourself (in-game textdraw, dialog, Discord, web page, ...).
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

## Quick start: any method with `PAY_`

The generic API covers every provider and method. This sketch creates
a BCA virtual account, a PayPal order and a Stripe Checkout session;
the full multi-method example (QRIS, VA, e-wallet, retail, PayPal,
Stripe, Snap, crypto) is
[`examples/donasi-multi-metode.pwn`](examples/donasi-multi-metode.pwn).

```pawn
#include <open.mp>
#include <payment>

// BCA virtual account, Rp50.000 via Midtrans:
new invoiceid = PAY_CreatePayment(playerid, 50000, "IDR",
    PAY_PROVIDER_MIDTRANS, PAY_METHOD_VIRTUAL_ACCOUNT, "bca",
    reference, "VIP package", 900, player_name);

// PayPal order, USD 5.00 (amount in cents):
invoiceid = PAY_CreatePayment(playerid, 500, "USD",
    PAY_PROVIDER_PAYPAL, PAY_METHOD_PAYPAL, "",
    reference, "VIP package", 900, player_name);

// Stripe hosted Checkout, USD 5.00, every method active on the account:
invoiceid = PAY_CreatePayment(playerid, 500, "USD",
    PAY_PROVIDER_STRIPE, PAY_METHOD_HOSTED_CHECKOUT, "",
    reference, "VIP package", 1800, player_name);
```

The instruction to show the player arrives in `OnPaymentCreated`;
branch on `instruction_type` (`PAY_INSTR_VA_NUMBER`,
`PAY_INSTR_QR_STRING`, `PAY_INSTR_PAYMENT_CODE`,
`PAY_INSTR_CRYPTO_ADDRESS`, redirect/checkout URL, …), then grant the
item in `OnPaymentPaid` — again, exactly once, and only there.

## Pawn API

Full signatures and parameter docs are in the include files:
[`pawno/include/payment.inc`](pawno/include/payment.inc),
[`pawno/include/qris.inc`](pawno/include/qris.inc) and
[`pawno/include/qris_textdraw.inc`](pawno/include/qris_textdraw.inc).
Callbacks are optional — implement only the ones you need, as
`public` functions matching the forwards exactly. In every callback,
`playerid` is the player passed at creation; they may have
disconnected since, so check `IsPlayerConnected()` before messaging
or rewarding them, and persist rewards by account/reference, not by
playerid.

### `PAY_` API — 18 natives, 5 forwards

| Native | Description |
|---|---|
| `PAY_CreatePayment(playerid, amount_minor, const currency[], provider, method, const channel[], const reference[], const description[], expiry_seconds = 0, const customer_name[] = "", const customer_email[] = "", const customer_phone[] = "", const token_id[] = "")` | Start a payment. Returns invoice id > 0, or `PAY_INVALID_INVOICE` (0) if rejected immediately. The instruction arrives in `OnPaymentCreated`. `token_id` is only for `PAY_METHOD_CARD` (frontend token — never a card number); `customer_phone` is required by some e-wallets (OVO). |
| `PAY_CancelPayment(invoiceid)` | Cancel a still-pending payment. Non-zero on success. |
| `PAY_CheckStatus(invoiceid)` | Ask the provider for the current status now (async; callbacks fire if it changed). |
| `PAY_RefundPayment(invoiceid, amount_minor, const reason[] = "")` | Refund a paid payment; `amount_minor` 0 = full refund. |
| `PAY_GetStatus(invoiceid)` / `PAY_GetAmount(invoiceid)` / `PAY_GetProvider(invoiceid)` / `PAY_GetMethod(invoiceid)` | Last known local state (`PAY_STATUS_*`, minor units, `PAY_PROVIDER_*`, `PAY_METHOD_*`). Use `PAY_CheckStatus` to refresh from the provider. |
| `PAY_GetCurrency` / `PAY_GetChannel` / `PAY_GetOrderId` / `PAY_GetReference` `(invoiceid, dest[], size = sizeof dest)` | Copy the stored string into `dest`. |
| `PAY_GetInstructionType(invoiceid)` | `PAY_INSTR_*` of the payment instruction. |
| `PAY_GetInstructionValue` / `PAY_GetInstructionLabel` / `PAY_GetCheckoutUrl` / `PAY_GetQRString` `(invoiceid, dest[], size = sizeof dest)` | Copy the instruction value (VA number, payment code, crypto address, …), its label (bank/store/ticker), the hosted checkout URL, or the raw QR payload. |
| `PAY_IsReady(provider = PAY_PROVIDER_DEFAULT)` | Non-zero if the provider is configured (keys present) and ready. |

Forwards: `OnPaymentCreated`, `OnPaymentPaid`, `OnPaymentExpired`,
`OnPaymentFailed`, `OnPaymentStatusChange`.

Providers: `PAY_PROVIDER_MIDTRANS` (0), `PAY_PROVIDER_XENDIT` (1),
`PAY_PROVIDER_PAYPAL` (2), `PAY_PROVIDER_STRIPE` (3),
`PAY_PROVIDER_NOWPAYMENTS` (4), `PAY_PROVIDER_DEFAULT` (-1, input
only).

Methods: `PAY_METHOD_QRIS`, `PAY_METHOD_VIRTUAL_ACCOUNT`,
`PAY_METHOD_MANDIRI_BILL`, `PAY_METHOD_EWALLET`,
`PAY_METHOD_RETAIL_OUTLET`, `PAY_METHOD_CARD`, `PAY_METHOD_PAYLATER`,
`PAY_METHOD_HOSTED_CHECKOUT`, `PAY_METHOD_PAYPAL`,
`PAY_METHOD_CRYPTO`, `PAY_METHOD_DIRECT_DEBIT`,
`PAY_METHOD_BANK_TRANSFER`. The `channel` string picks the
provider-specific code (bank, e-wallet, retail store, crypto ticker).

Instruction types: `PAY_INSTR_NONE`, `PAY_INSTR_QR_STRING`,
`PAY_INSTR_QR_URL`, `PAY_INSTR_VA_NUMBER`, `PAY_INSTR_PAYMENT_CODE`,
`PAY_INSTR_REDIRECT_URL`, `PAY_INSTR_DEEPLINK`, `PAY_INSTR_BILL_KEY`
(value is `biller_code/bill_key`), `PAY_INSTR_CRYPTO_ADDRESS`.

### `QRIS_` API — 16 natives, 5 forwards

| Native | Description |
|---|---|
| `QRIS_CreateInvoice(playerid, amount, const reference[], const description[] = "", expiry_seconds = 0, provider = QRIS_PROVIDER_DEFAULT)` | Start creating a QRIS invoice (amount in IDR). Returns invoice id > 0, or `QRIS_INVALID_INVOICE` (0). The QR arrives in `OnQRISCreated`. |
| `QRIS_CancelInvoice(invoiceid)` | Cancel a still-pending invoice so its QR can no longer be paid. |
| `QRIS_CheckStatus(invoiceid)` | Ask the provider for the current status now (async). |
| `QRIS_RefundInvoice(invoiceid, amount, const reason[] = "")` | Refund a paid invoice, fully or partially. |
| `QRIS_GetStatus(invoiceid)` / `QRIS_GetAmount(invoiceid)` / `QRIS_GetProvider(invoiceid)` | Last known local state. |
| `QRIS_GetOrderId` / `QRIS_GetQRString` / `QRIS_GetQRUrl` / `QRIS_GetReference` `(invoiceid, dest[], size = sizeof dest)` | Copy the stored string into `dest` (size it generously for `qr_string`, typically 100+ chars). |
| `QRIS_IsReady(provider = QRIS_PROVIDER_DEFAULT)` | Non-zero if the provider is configured and ready. |
| `QRIS_GetQRSize(invoiceid)` / `QRIS_GetQRRow(invoiceid, row, dest[], size = sizeof dest)` | QR module matrix of the invoice's `qr_string` (EC-L, smallest version; `I` = black module, space = white; excludes the quiet zone). |
| `QRIS_TextQRSize(const text[])` / `QRIS_TextQRRow(const text[], row, dest[], size = sizeof dest)` | Same matrix for arbitrary text. |

Forwards: `OnQRISCreated`, `OnQRISPaid`, `OnQRIExpired`,
`OnQRISFailed`, `OnQRISStatusChange`.

Constants: `QRIS_MIN_AMOUNT` = 1500, `QRIS_MAX_AMOUNT` = 10000000,
`QRIS_INVALID_INVOICE` = 0, `QRIS_PROVIDER_MIDTRANS` (0),
`QRIS_PROVIDER_XENDIT` (1), `QRIS_PROVIDER_DEFAULT` (-1, input only).

### Statuses

Both APIs share the same values (`PAY_STATUS_*` = `QRIS_STATUS_*`):

| Value | Meaning |
|---|---|
| `*_STATUS_NONE` (0) | Unknown invoice / no status yet |
| `*_STATUS_PENDING` (1) | Created, waiting for payment (only non-final state) |
| `*_STATUS_PAID` (2) | Payment confirmed |
| `*_STATUS_EXPIRED` (3) | Not paid before the expiry time |
| `*_STATUS_CANCELLED` (4) | Cancelled via the cancel native |
| `*_STATUS_FAILED` (5) | Creation or payment failed |
| `*_STATUS_REFUNDED` (6) | Paid invoice was refunded |

## In-game QR textdraw

Include `qris_textdraw.inc` **after** `qris.inc` and show the QR on
screen from `OnQRISCreated`:

```pawn
#include <qris>
#include <qris_textdraw>

// in OnQRISCreated, on success:
QRIS_ShowQRTextDraw(playerid, invoiceid, 320.0, 224.0, 280.0, 900);
```

![QRIS QR code rendered as in-game textdraws](docs/assets/qr-ingame.png)

*The QRIS code drawn on the player's screen as textdraws, ready to
scan with a banking or e-wallet app on a second phone. Verified
24 Dec 2026 in the DjavaLauncher mobile client at 1920×1080: the
screenshot decodes with ZXing to the exact 245-character payload,
0 of 2401 module centres wrong.*

How it works and what it costs:

- Every horizontal run of black modules is one global box textdraw
  over a white panel, shown only to the paying player. A typical
  245-char Midtrans payload (QR version 8, 49 modules) needs
  **~664 global textdraws** per panel; display is capped at QR
  version 11 (61 modules).
- Because those draws come from the 2048 global pool your gamemode
  also uses, QR *sessions* are limited: at most `QRIS_TD_MAX_ACTIVE`
  panels (default **1**, settable **1–3** by defining it before the
  include) are on screen server-wide. Further requests join a FIFO
  queue (one entry per player, expiring with the invoice), return
  `QRIS_TD_QUEUED` (-1), and appear automatically when the active
  session ends (paid / expired / failed / hidden / disconnect).
- If the pool still cannot fit a panel, the partial panel is
  destroyed, the player gets a chat error, and the call returns
  `QRIS_TD_ERR_POOL` (-2) — send the QR image URL as fallback. Always
  keep the URL fallback; chat truncates at 144 characters, so prefer
  a dialog or Discord for long URLs.
- `x`/`y` are the panel centre on the 640×448 canvas, `size` the
  panel width in canvas units (280 default; keep at least ~240 so
  modules stay large enough to scan), and the last argument is an
  optional countdown in seconds. The panel auto-hides on
  paid/expired/failed, countdown end, or disconnect;
  `QRIS_HideQRTextDraw` hides it manually and is safe to call
  repeatedly. Geometry is compensated for 16:9 screens.
- Stocks: `QRIS_ShowQRTextDraw`, `QRIS_ShowTextQRTextDraw` (arbitrary
  text), `QRIS_HideQRTextDraw`, `QRIS_GetQRTextDrawState`
  (0/1/2 = none/shown/queued), `QRIS_GetActiveQRTextDraws`,
  `QRIS_GetQueuedQRTextDraws`. Optional forwards:
  `OnQRISQRTextDrawShown`, `OnQRISQRTextDrawQueueExpired`,
  `OnQRISQRTextDrawPoolError`.

Optional [samp-textdraw-streamer](https://github.com/nexquery/samp-textdraw-streamer)
mode: load that plugin next to `qris`, then define
`QRIS_USE_TEXTDRAW_STREAMER` and include `textdraw-streamer.inc`
**before** `qris_textdraw.inc`:

```pawn
#include <qris>
#define QRIS_USE_TEXTDRAW_STREAMER
#include <textdraw-streamer>
#include <qris_textdraw>
```

Measured 24 Dec 2026 with textdraw-streamer v2.0.4: creating panels
is no longer pool-bound (6,640 dynamic textdraws = 10 panels created,
0 materialised) and a panel shown this way decodes exactly from a
real-client 1920×1080 screenshot. But a panel that is actually on
screen still occupies ~664 real global textdraws while visible, so
the simultaneous-panel limit does **not** move — the real pool
measured exactly 2048, i.e. 3 panels (1992) fit and a 4th fails.
The streamer bypasses the *creation* limit, not the
*simultaneously visible* limit; the session limit and the
`QRIS_TD_ERR_POOL` contract apply in both modes.

## Configuration

Copy [`payment.cfg.example`](payment.cfg.example) to `payment.cfg`
(next to `server.cfg` / `config.json`) and fill in your own keys, or
use the legacy [`qris.cfg.example`](qris.cfg.example) → `qris.cfg`
for Midtrans/Xendit only. When both files exist, `qris.cfg` values
override `payment.cfg`. Every key can also be set via environment
variable (`QRIS_<KEY>` or `PAY_<KEY>`, upper case), which takes
precedence over the file — handy for keeping secrets out of files
entirely.

| Key | Meaning |
|---|---|
| `provider` | Default provider: `midtrans`, `xendit`, `paypal`, `stripe` or `nowpayments` |
| `midtrans_server_key` | Midtrans Server Key (dashboard → Settings → Access Keys). Sandbox keys start with `SB-Mid-server-`, production with `Mid-server-`. |
| `midtrans_production` | `0` = sandbox (fake money), `1` = production (real money) |
| `midtrans_acquirer` | QRIS acquirer requested from Midtrans, e.g. `gopay` or `airpay shopee` |
| `xendit_secret_key` | Xendit Secret API Key (Settings → Developers → API Keys). Test vs live is decided by the key, not the host. |
| `xendit_callback_token` | Xendit Callback Verification Token (Settings → Developers → Webhooks), used to verify webhooks |
| `paypal_client_id` / `paypal_client_secret` | PayPal app credentials (developer.paypal.com → Apps & Credentials; Sandbox and Live are separate apps) |
| `paypal_webhook_id` | Webhook ID from the subscription in the same PayPal app |
| `paypal_production` | `0` = sandbox, `1` = live |
| `stripe_secret_key` | Stripe secret key (`sk_test_…` / `sk_live_…`) |
| `stripe_webhook_secret` | Stripe webhook endpoint signing secret (`whsec_…`) |
| `stripe_payment_method_types` | Empty = every method active on the account; or a comma list to restrict, e.g. `card,link,grabpay` |
| `nowpayments_api_key` / `nowpayments_ipn_secret` | NOWPayments API key and IPN secret |
| `checkout_success_url` / `checkout_cancel_url` | Your static pages the player lands on after hosted checkout |
| `webhook_bind` | Local bind address of the plugin webhook server. Keep `127.0.0.1` behind a reverse proxy. |
| `webhook_port` | Local webhook port (default `7780`). Do not expose it directly to the internet when using a proxy. |
| `webhook_path_midtrans` / `webhook_path_xendit` | Paths registered as the Midtrans Payment Notification URL / Xendit webhook URL, e.g. `/qris/midtrans`, `/qris/xendit` |
| `webhook_path_paypal` / `webhook_path_stripe` / `webhook_path_nowpayments` | Same for PayPal / Stripe / NOWPayments, e.g. `/payment/paypal` |
| `poll_interval_seconds` | Polling fallback interval (default `15`, minimum `5`) |
| `default_expiry_seconds` | Default invoice lifetime when `expiry_seconds = 0` (default `900` = 15 minutes) |

## Webhook & reverse proxy

The plugin listens for webhooks on plain HTTP at
`webhook_bind:webhook_port` (default `127.0.0.1:7780`). Providers
require a public **HTTPS** URL, so terminate TLS in a reverse proxy
and forward only the webhook paths. Register the public URLs in each
provider dashboard, for example:

- Midtrans Payment Notification URL:
  `https://pay.example.com/qris/midtrans`
- Xendit webhook URL: `https://pay.example.com/qris/xendit`
- PayPal webhook URL: `https://pay.example.com/payment/paypal`
- Stripe webhook endpoint: `https://pay.example.com/payment/stripe`
- NOWPayments IPN callback URL:
  `https://pay.example.com/payment/nowpayments`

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

    location /payment/ {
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
    reverse_proxy /payment/* 127.0.0.1:7780
}
```

Caddy obtains and renews the TLS certificate automatically. Keep the
plugin port itself firewalled from the internet — only the proxy
should reach it. If webhooks cannot reach the plugin at all, payments
are still confirmed by the polling fallback, just less promptly.

## Security

- **Never commit `payment.cfg` / `qris.cfg`.** They contain your
  provider secret keys — anyone with them can create charges and
  refunds as you. Keep them out of git, out of public repos, and out
  of screenshots/logs. The plugin never logs key values (the startup
  log only reports whether each key is set). If a key leaks, rotate
  it in the provider dashboard immediately.
- **Webhook verification is mandatory and built in** for all five
  providers (see the matrix above), with constant-time signature
  comparisons. Do not bypass it, and keep the Xendit callback token
  secret — it is the only proof of origin (Xendit does not HMAC-sign
  the body), which is another reason the endpoint must be HTTPS.
- **Amount and currency binding.** An invoice only becomes `PAID`
  when the provider-reported amount and currency match the invoice
  exactly; a mismatched notification is rejected.
- **Exactly-once granting.** Duplicate/out-of-order webhooks and
  webhook/polling races are absorbed by the status machine, but your
  reward code should still be idempotent and keyed by
  account/reference. Grant only in `OnPaymentPaid` / `OnQRISPaid` —
  never because an invoice was created or a player claims they paid —
  and persist the grant so a disconnect cannot lose or double it.
- **Card numbers never pass through the plugin.** Only frontend
  `token_id`s and hosted checkout pages are supported.
- Keep `webhook_bind=127.0.0.1` behind the reverse proxy; do not bind
  `0.0.0.0` or open the plugin port to the internet without
  additional protection.
- Start in sandbox/test mode (`midtrans_production=0`,
  `paypal_production=0`, Xendit test key, Stripe `sk_test_…`) and
  only switch to production keys after an end-to-end test.

## Building from source

Requirements: CMake ≥ 3.15 and a C++17 compiler. The plugin must be
**32-bit** to load into the SA-MP/open.mp server. CI builds Linux and
Windows (Debug + Release) on every push, pull request and `v*.*.*`
tag, and runs the host tests on Linux.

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
`-DOPENSSL_ROOT_DIR=<path-to-i386-openssl>` (CI uses
`/usr/lib/i386-linux-gnu` with
`-DCMAKE_LIBRARY_ARCHITECTURE=i386-linux-gnu`). The host running the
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

Current state: **134/134 host tests passing** — signature
verification for all five providers, status machine, idempotency,
amount/currency binding, input validation, provider fixture parsing,
and mock-gateway integration (charge → webhook → paid once, duplicate
webhook, bad signature rejected, amount mismatch rejected, polling
fallback). These are mock tests; what is additionally live-proven is
listed in [Proof status](#proof-status-honest-labels) and
[docs/API-COVERAGE.md](docs/API-COVERAGE.md).

## Limitations

- **v0.1.0 proof is partial by design.** Midtrans QRIS, PayPal and
  Stripe are live-proven in sandbox (24 Dec 2026); Xendit and
  NOWPayments are mock/host-proven only, and public HTTPS webhooks
  for every provider are mock-proven — live detection so far ran via
  polling. See [Proof status](#proof-status-honest-labels).
- **Windows is build-only** and **open.mp loading is not yet
  live-tested**; both paths are built/documented but unverified on a
  live server.
- **QR textdraw is client-proven on mobile, not yet on PC**, and a
  physical camera scan of the screen has not been tested. Queue
  promotion to a second real client is also untested. Geometry is
  compensated for 16:9 screens (on 4:3, modules render taller than
  wide). Keep the QR image URL fallback.
- **Refunds depend on the issuer.** Windows are short (Xendit QRIS
  refund validity is 7 days with per-issuer exceptions; Midtrans
  windows vary by acquirer/issuer), some issuers do not support
  partial refunds, and refunds only return to the original funding
  source. Verify your account's refund capability (it may need
  activation) before promising refunds to players. Midtrans QRIS
  refund/expire and the `airpay shopee` acquirer are not yet
  live-proven.
- **Settlement is not instant cash, and fees (MDR) apply.** The
  plugin confirms payment immediately; when the money reaches your
  bank account, and what percentage the provider keeps, follow your
  merchant contract — check your dashboard before pricing small
  donations.
- **Stripe in Indonesia is invite-only** at the time of writing; an
  Indonesian server owner may not be able to open a Stripe account.
- QRIS amounts are limited to Rp1.500–Rp10.000.000 per invoice (the
  QRIS network maximum is Rp10.000.000). Midtrans expiry scheduling
  is only reliable for expiries of 15 minutes or more; shorter QR
  lifetimes rely on the plugin's own timer plus provider status
  checks, so a QR may remain technically payable at the provider
  slightly longer than your countdown shows.
- One plugin instance serves one server process; invoice state is
  in-memory. If the server restarts with pending invoices, reconcile
  from the provider dashboard (order ids are in your logs/callbacks).

## Documentation

- [wiki/Home.md](wiki/Home.md) — wiki home page with setup and usage
  guides.
- [docs/PANDUAN-ID.md](docs/PANDUAN-ID.md) — step-by-step guide in
  Bahasa Indonesia for server owners (provider signup, config,
  reverse proxy, sandbox testing, troubleshooting).
- [docs/API-COVERAGE.md](docs/API-COVERAGE.md) — per-method coverage
  ledger: what is live-proven, mock-proven, or not yet tested.
- [docs/PROVIDER-RESEARCH.md](docs/PROVIDER-RESEARCH.md) — research
  notes from the official provider docs this plugin is built on,
  including fields marked unverified.
- Examples: [`examples/donasi-qris.pwn`](examples/donasi-qris.pwn)
  (QRIS donation with in-game QR textdraw) and
  [`examples/donasi-multi-metode.pwn`](examples/donasi-multi-metode.pwn)
  (all providers/methods through the `PAY_` API).

## License

MIT — see [LICENSE](LICENSE). Copyright (c) 2026 NathanKanaeru.

The QR encoder in `src/qrcodegen.cpp` / `src/qrcodegen.hpp` is the
vendored [Nayuki QR Code generator](https://www.nayuki.io/page/qr-code-generator-library),
also MIT-licensed; its copyright notice is kept in the source files.
