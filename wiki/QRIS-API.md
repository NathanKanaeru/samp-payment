# QRIS API (`qris.inc`)

The legacy QRIS-only API: accept Indonesian QRIS payments through
Midtrans or Xendit. For VA/e-wallet/retail/PayPal/Stripe/crypto use the
generic [Payment API](Payment-API.md) — both APIs share the same invoice
space, status machine and idempotency, and can be used side by side.

Authoritative signatures: [../pawno/include/qris.inc](../pawno/include/qris.inc).
16 natives, 5 forwards. All amounts are whole Indonesian rupiah (IDR):
`10000` means Rp10.000; there are no fractional amounts.

## Flow

1. Call `QRIS_CreateInvoice()` when a player wants to pay. It returns an
   invoice id immediately, but creation is asynchronous — wait for
   `OnQRISCreated()` for the order id and the QR code
   (`qr_string` / `qr_url`) to show the player (or draw it in-game, see
   [QR TextDraw](QR-TextDraw.md)).
2. The player scans the QR with any QRIS-capable app (mobile banking,
   e-wallet) and confirms.
3. `OnQRISPaid()` fires once payment is confirmed. Grant the item/VIP/
   currency there — never before.
4. Unpaid invoices fire `OnQRIExpired()` at expiry; creation/payment
   failures fire `OnQRISFailed()`; every transition fires
   `OnQRISStatusChange()`.

Callbacks are optional — implement only the ones you need, as `public`
functions matching the forwards exactly. `playerid` is the player passed
to `QRIS_CreateInvoice()`; they may have disconnected by the time a
callback fires, so check `IsPlayerConnected()` and persist rewards by
account/reference. Make `OnQRISPaid()` idempotent.

## Constants

| Constant | Value | Meaning |
|---|---|---|
| `QRIS_MIN_AMOUNT` | `1500` | Smallest accepted amount (IDR). |
| `QRIS_MAX_AMOUNT` | `10000000` | Largest accepted amount (IDR, the QRIS network maximum). |
| `QRIS_INVALID_INVOICE` | `0` | Returned by `QRIS_CreateInvoice()` on immediate failure; never a valid invoice id. |

Validate player input against the amount bounds before calling, so you
can show a friendly message instead of a failure.

## Providers

| Value | Meaning |
|---|---|
| `QRIS_PROVIDER_MIDTRANS` (0) | Midtrans Core API QRIS — see [Providers-Midtrans](Providers-Midtrans.md). |
| `QRIS_PROVIDER_XENDIT` (1) | Xendit Payments API v3 QRIS — see [Providers-Xendit](Providers-Xendit.md). |
| `QRIS_PROVIDER_DEFAULT` (-1) | Whichever provider the config selects. Input only: `QRIS_GetProvider()` never returns this for a real invoice. |

## Statuses

Returned by `QRIS_GetStatus()`, passed to `OnQRISStatusChange()`.
`PENDING` is the only non-final state; every other status is terminal
(a `REFUNDED` invoice was `PAID` first).

| Value | Meaning |
|---|---|
| `QRIS_STATUS_NONE` (0) | Unknown invoice / no status yet. |
| `QRIS_STATUS_PENDING` (1) | Created, waiting for payment. |
| `QRIS_STATUS_PAID` (2) | Payment confirmed. |
| `QRIS_STATUS_EXPIRED` (3) | Not paid before the expiry time. |
| `QRIS_STATUS_CANCELLED` (4) | Cancelled via `QRIS_CancelInvoice()`. |
| `QRIS_STATUS_FAILED` (5) | Creation or payment failed. |
| `QRIS_STATUS_REFUNDED` (6) | Paid invoice was refunded. |

## Natives (16)

| Native | Description |
|---|---|
| `QRIS_CreateInvoice(playerid, amount, const reference[], const description[] = "", expiry_seconds = 0, provider = QRIS_PROVIDER_DEFAULT)` | Start creating an invoice. `amount` in IDR within `QRIS_MIN_AMOUNT..QRIS_MAX_AMOUNT`; `reference` is your own unique-per-invoice string, handed back in `OnQRISPaid()` / `QRIS_GetReference()`; `expiry_seconds = 0` uses the plugin/provider default. Returns invoice id > 0, or `QRIS_INVALID_INVOICE` if rejected immediately (bad amount, provider not ready). A valid id only means the request started — the QR arrives in `OnQRISCreated()`. |
| `QRIS_CancelInvoice(invoiceid)` | Cancel a still-pending invoice so its QR can no longer be paid. Non-zero on success, 0 if unknown or already final. |
| `QRIS_CheckStatus(invoiceid)` | Ask the provider for the current status now instead of waiting for a webhook (manual "/checkpayment", missed webhook). Asynchronous: callbacks fire as usual if the status changed. Non-zero if the check started, 0 for unknown invoice. |
| `QRIS_RefundInvoice(invoiceid, amount, const reason[] = "")` | Refund a paid invoice, fully or partially; `amount` in IDR must not exceed the paid amount. Non-zero if accepted, 0 otherwise (unknown/unpaid, amount too large, provider without refund support). A fully refunded invoice ends in `QRIS_STATUS_REFUNDED` via `OnQRISStatusChange()`. Issuer rules apply — see [FAQ](FAQ.md). |
| `QRIS_GetStatus(invoiceid)` | Last known `QRIS_STATUS_*`, or `QRIS_STATUS_NONE` for unknown. Local state only — use `QRIS_CheckStatus()` to refresh. |
| `QRIS_GetAmount(invoiceid)` | Invoice amount in IDR, 0 if unknown. |
| `QRIS_GetProvider(invoiceid)` | `QRIS_PROVIDER_*` the invoice was created with, or `QRIS_PROVIDER_DEFAULT` for unknown. |
| `QRIS_GetOrderId(invoiceid, dest[], size = sizeof dest)` | Copy the provider-side order id (the id in the provider dashboard) into `dest`. Returns characters copied, 0 if unknown/not yet assigned. |
| `QRIS_GetQRString(invoiceid, dest[], size = sizeof dest)` | Copy the raw QRIS payload (EMV string) into `dest`. Typically 100+ characters — size `dest` accordingly (e.g. 512). Returns characters copied, 0 if unavailable. |
| `QRIS_GetQRUrl(invoiceid, dest[], size = sizeof dest)` | Copy a URL of the QR code image into `dest`, ready to send to the player. Returns characters copied, 0 if the provider supplied no URL. Note SA-MP chat truncates at 144 characters — use a dialog/Discord for long URLs. |
| `QRIS_GetQRSize(invoiceid)` | QR modules per side for the invoice payload (error correction L, smallest fitting version; typical QRIS payload = 45 or 49), 0 if unknown/not ready. Excludes the quiet zone. |
| `QRIS_GetQRRow(invoiceid, row, dest[], size = sizeof dest)` | Copy one matrix row (0..size-1, top to bottom) into `dest` as exactly `QRIS_GetQRSize()` characters: `I` = dark module, space = light. Returns characters copied; unknown invoice / out-of-range row copies `""` and returns 0. Size `dest` larger than the matrix (e.g. `dest[64]`) or the row truncates. |
| `QRIS_TextQRSize(const text[])` | Same module-matrix size for arbitrary text (e.g. your own static QRIS payload). Empty/over-long text gives 0. |
| `QRIS_TextQRRow(const text[], row, dest[], size = sizeof dest)` | Same row format as `QRIS_GetQRRow()` for arbitrary text. |
| `QRIS_GetReference(invoiceid, dest[], size = sizeof dest)` | Copy back the reference passed to `QRIS_CreateInvoice()`. Returns characters copied, 0 if unknown. |
| `QRIS_IsReady(provider = QRIS_PROVIDER_DEFAULT)` | Non-zero if the provider is configured (API key present) and ready. Check before offering payment options, and at script init to log missing keys. |

The module matrix has **no quiet zone**: add a 4-module light margin on
every side when rendering, keep modules square and contrast high, or
scanners may refuse the code. [qris_textdraw.inc](../pawno/include/qris_textdraw.inc)
does all of this for you — see [QR TextDraw](QR-TextDraw.md).

## Forwards (5)

| Forward | When it fires |
|---|---|
| `OnQRISCreated(invoiceid, playerid, success, const order_id[], const qr_string[], const qr_url[])` | Async result of `QRIS_CreateInvoice()`. `success` non-zero = payable; `qr_string` (raw payload) and `qr_url` (image link) may individually be empty depending on provider — handle both. On failure the strings may be empty; tell the player to retry. |
| `OnQRISPaid(invoiceid, playerid, amount, const order_id[], const reference[])` | Payment confirmed, exactly once per invoice. **Grant the reward here.** `amount` in IDR, `reference` as passed at creation. |
| `OnQRIExpired(invoiceid, playerid, const order_id[])` | Invoice expired unpaid; the QR is no longer payable. The player must create a new invoice. |
| `OnQRISFailed(invoiceid, playerid, const order_id[], const reason[])` | Creation or payment failed. `reason` is a short human-readable explanation for logging (and, at your discretion, the player). |
| `OnQRISStatusChange(invoiceid, playerid, old_status, new_status, const order_id[])` | Every status transition, including ones that also fire `OnQRISPaid()` / `OnQRIExpired()`. Handy for logging and for `CANCELLED` / `REFUNDED`, which have no dedicated callback. |

## Minimal example

The full commented donation filterscript is
[../examples/donasi-qris.pwn](../examples/donasi-qris.pwn), explained in
[Examples](Examples.md). Core of it:

```pawn
#include <open.mp>
#include <qris>

new reference[64];
format(reference, sizeof reference, "donasi_%d_%d", playerid, gettime());
new invoiceid = QRIS_CreateInvoice(playerid, 10000, reference,
                                   "Donasi server", 900);
if (invoiceid == QRIS_INVALID_INVOICE) { /* rejected immediately */ }

public OnQRISCreated(invoiceid, playerid, success, const order_id[],
                     const qr_string[], const qr_url[])
{
    if (!success || !IsPlayerConnected(playerid)) return 1;
    if (strlen(qr_url) > 0) SendClientMessage(playerid, -1, qr_url);
    return 1;
}

public OnQRISPaid(invoiceid, playerid, amount, const order_id[],
                  const reference[])
{
    // Grant VIP/item here, idempotently, keyed by account/reference.
    return 1;
}
```
