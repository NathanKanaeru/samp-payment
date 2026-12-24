# Payment API (`payment.inc`)

The generic multi-provider API: Midtrans (all Core API methods + Snap),
Xendit (all Payments API v3 channels), PayPal (Orders v2), Stripe
(Checkout hosted, all methods active on the account) and NOWPayments
(crypto) behind one set of natives. The legacy [QRIS API](QRIS-API.md)
keeps working unchanged, including the in-game QR textdraw, and shares
the same invoice space.

Authoritative signatures: [../pawno/include/payment.inc](../pawno/include/payment.inc).
18 natives, 5 forwards.

## Amounts: minor units

Amounts are **minor units** of the currency:

| Currency | Exponent | Example |
|---|---|---|
| IDR, JPY, KRW | 0 (no minor unit) | `10000` = Rp10.000 |
| USD, EUR, most others | 2 (cents) | `1050` = $10.50 |

`PAY_CreatePayment()` takes `amount_minor` + an ISO currency code
(`"IDR"`, `"USD"`, …); callbacks and `PAY_GetAmount()` report the same
minor-unit amount. Provider/currency combinations are validated — e.g.
Midtrans and the Indonesian Xendit channels are IDR-only — and an invalid
combination fails cleanly instead of charging the wrong amount.

## Flow

1. `PAY_CreatePayment()` returns an invoice id immediately; creation is
   asynchronous.
2. `OnPaymentCreated()` delivers a **structured instruction**: QR string,
   VA number, retail payment code, redirect/deeplink/checkout URL,
   Mandiri bill key, or crypto address. Show it to the player.
3. The player pays; `OnPaymentPaid()` fires **exactly once**. Grant items
   only there, idempotently, keyed by account/reference.
4. `OnPaymentExpired()` / `OnPaymentFailed()` / `OnPaymentStatusChange()`
   cover the other transitions.

## Providers

| Value | Provider | Page |
|---|---|---|
| `PAY_PROVIDER_MIDTRANS` (0) | Midtrans Core API + Snap | [Providers-Midtrans](Providers-Midtrans.md) |
| `PAY_PROVIDER_XENDIT` (1) | Xendit Payments API v3 | [Providers-Xendit](Providers-Xendit.md) |
| `PAY_PROVIDER_PAYPAL` (2) | PayPal Orders v2 | [Providers-PayPal](Providers-PayPal.md) |
| `PAY_PROVIDER_STRIPE` (3) | Stripe Checkout hosted | [Providers-Stripe](Providers-Stripe.md) |
| `PAY_PROVIDER_NOWPAYMENTS` (4) | NOWPayments crypto | [Providers-NOWPayments](Providers-NOWPayments.md) |
| `PAY_PROVIDER_DEFAULT` (-1) | Configured default (`provider=` key). Input only. | [Configuration](Configuration.md) |

`PAY_INVALID_INVOICE` is `0`, returned when a payment could not even
start (bad amount/currency, provider not configured).

## Methods

The `channel` string picks the provider-specific code within a method;
exact strings per provider are listed on each provider page.

| Value | Method | `channel` examples |
|---|---|---|
| `PAY_METHOD_QRIS` (0) | QRIS | `""` (configured acquirer) |
| `PAY_METHOD_VIRTUAL_ACCOUNT` (1) | Virtual account | `bca`, `bni`, `bri`, `permata`, `cimb`, … |
| `PAY_METHOD_MANDIRI_BILL` (2) | Mandiri Bill Payment | Midtrans `echannel` |
| `PAY_METHOD_EWALLET` (3) | E-wallet | `gopay`, `shopeepay`, `ovo`, `dana`, … |
| `PAY_METHOD_RETAIL_OUTLET` (4) | Retail outlet | `indomaret`, `alfamart`, … |
| `PAY_METHOD_CARD` (5) | Card via frontend token | `token_id` argument, never a card number |
| `PAY_METHOD_PAYLATER` (6) | PayLater | `akulaku`, `kredivo` |
| `PAY_METHOD_HOSTED_CHECKOUT` (7) | Hosted checkout | Snap / Stripe Checkout / Xendit invoice |
| `PAY_METHOD_PAYPAL` (8) | PayPal | `""` |
| `PAY_METHOD_CRYPTO` (9) | Crypto | ticker: `btc`, `eth`, `usdttrc20`, … |
| `PAY_METHOD_DIRECT_DEBIT` (10) | Direct debit | Xendit linked-account channels |
| `PAY_METHOD_BANK_TRANSFER` (11) | Bank transfer | Treated as VA where the provider models it that way |

Not every provider supports every method; unsupported combinations return
a clear error through `OnPaymentFailed()` / an immediate invalid invoice,
never a fake success.

## Instruction types

Delivered in `OnPaymentCreated()` and readable via
`PAY_GetInstructionType()` / `PAY_GetInstructionValue()` /
`PAY_GetInstructionLabel()`.

| Value | Meaning | `instruction_value` / `instruction_label` |
|---|---|---|
| `PAY_INSTR_NONE` (0) | No player-facing instruction (e.g. OVO push approval in the app) | — |
| `PAY_INSTR_QR_STRING` (1) | Raw QR payload | EMV string; render it or use the textdraw |
| `PAY_INSTR_QR_URL` (2) | QR image URL | URL |
| `PAY_INSTR_VA_NUMBER` (3) | Virtual account number | value = VA number, label = bank |
| `PAY_INSTR_PAYMENT_CODE` (4) | Retail payment code | value = code, label = store |
| `PAY_INSTR_REDIRECT_URL` (5) | Redirect / hosted checkout | URL (also in `checkout_url`) |
| `PAY_INSTR_DEEPLINK` (6) | E-wallet deeplink | URL |
| `PAY_INSTR_BILL_KEY` (7) | Mandiri Bill | value = `"biller_code/bill_key"` |
| `PAY_INSTR_CRYPTO_ADDRESS` (8) | Crypto deposit address | value = address, label = ticker |

## Statuses

Same values as `QRIS_STATUS_*`; `PENDING` is the only non-final state.

| Value | Meaning |
|---|---|
| `PAY_STATUS_NONE` (0) | Unknown invoice / no status yet |
| `PAY_STATUS_PENDING` (1) | Created, waiting for payment |
| `PAY_STATUS_PAID` (2) | Payment confirmed |
| `PAY_STATUS_EXPIRED` (3) | Not paid before expiry |
| `PAY_STATUS_CANCELLED` (4) | Cancelled |
| `PAY_STATUS_FAILED` (5) | Creation or payment failed |
| `PAY_STATUS_REFUNDED` (6) | Paid invoice was refunded |

## Natives (18)

| Native | Description |
|---|---|
| `PAY_CreatePayment(playerid, amount_minor, const currency[], provider, method, const channel[], const reference[], const description[], expiry_seconds = 0, const customer_name[] = "", const customer_email[] = "", const customer_phone[] = "", const token_id[] = "")` | Create a payment. Returns invoice id > 0, or `PAY_INVALID_INVOICE` (0) when it could not even start. `token_id` is only for `PAY_METHOD_CARD` / tokenised channels (frontend token; **never pass a card number**). `customer_phone` is required by some e-wallets (OVO). `expiry_seconds = 0` = plugin default. `reference` should be unique per invoice. |
| `PAY_CancelPayment(invoiceid)` | Cancel a still-pending payment. Non-zero on success. (PayPal/NOWPayments orders simply lapse locally.) |
| `PAY_CheckStatus(invoiceid)` | Refresh status from the provider now (async; callbacks fire on change). Non-zero if started. |
| `PAY_RefundPayment(invoiceid, amount_minor, const reason[] = "")` | Refund a paid payment; `amount_minor = 0` = full refund. Non-zero if accepted. Provider/issuer rules apply — see [FAQ](FAQ.md). |
| `PAY_GetStatus(invoiceid)` | Last known `PAY_STATUS_*` (local state). |
| `PAY_GetAmount(invoiceid)` | Amount in minor units, 0 if unknown. |
| `PAY_GetProvider(invoiceid)` | `PAY_PROVIDER_*` the invoice was created with. |
| `PAY_GetMethod(invoiceid)` | `PAY_METHOD_*` of the invoice. |
| `PAY_GetCurrency(invoiceid, dest[], size = sizeof dest)` | Copy the currency code into `dest`; returns characters copied. |
| `PAY_GetChannel(invoiceid, dest[], size = sizeof dest)` | Copy the channel string into `dest`; returns characters copied. |
| `PAY_GetOrderId(invoiceid, dest[], size = sizeof dest)` | Copy the provider-side order id into `dest`; returns characters copied. |
| `PAY_GetInstructionType(invoiceid)` | `PAY_INSTR_*` of the stored instruction. |
| `PAY_GetInstructionValue(invoiceid, dest[], size = sizeof dest)` | Copy the instruction value (VA number, code, URL, address, …) into `dest`. |
| `PAY_GetInstructionLabel(invoiceid, dest[], size = sizeof dest)` | Copy the instruction label (bank, store, ticker, …) into `dest`. |
| `PAY_GetCheckoutUrl(invoiceid, dest[], size = sizeof dest)` | Copy the hosted-checkout / redirect URL into `dest`, if any. |
| `PAY_GetQRString(invoiceid, dest[], size = sizeof dest)` | Copy the raw QR payload into `dest`, if the payment has one (QRIS). Size `dest` generously (512). |
| `PAY_GetReference(invoiceid, dest[], size = sizeof dest)` | Copy back the reference passed at creation. |
| `PAY_IsReady(provider = PAY_PROVIDER_DEFAULT)` | Non-zero if the provider is configured (keys present) and ready. |

## Forwards (5)

| Forward | When it fires |
|---|---|
| `OnPaymentCreated(invoiceid, playerid, success, provider, method, const currency[], amount_minor, const order_id[], instruction_type, const instruction_value[], const instruction_label[], const checkout_url[])` | Async result of `PAY_CreatePayment()`. On success, show the instruction to the player. |
| `OnPaymentPaid(invoiceid, playerid, provider, method, const currency[], amount_minor, const order_id[], const reference[])` | Payment confirmed, exactly once. **Grant the reward here.** |
| `OnPaymentExpired(invoiceid, playerid, const order_id[])` | Invoice expired unpaid. |
| `OnPaymentFailed(invoiceid, playerid, const order_id[], const reason[])` | Creation or payment failed; `reason` is human-readable. |
| `OnPaymentStatusChange(invoiceid, playerid, old_status, new_status, const order_id[])` | Every status transition. |

QRIS payments created through `PAY_` can still use the in-game QR
textdraw: the invoice id works with `QRIS_ShowQRTextDraw()` (see
[QR TextDraw](QR-TextDraw.md) and the multi-method example in
[Examples](Examples.md)).

## Example

```pawn
#include <open.mp>
#include <qris>
#include <payment>

// VA BCA, Rp50.000:
new invoiceid = PAY_CreatePayment(playerid, 50000, "IDR",
    PAY_PROVIDER_MIDTRANS, PAY_METHOD_VIRTUAL_ACCOUNT,
    "bca", reference, "Donasi VIP", 900, playerName);

// PayPal, USD 5.00 (minor units!):
new invoiceid2 = PAY_CreatePayment(playerid, 500, "USD",
    PAY_PROVIDER_PAYPAL, PAY_METHOD_PAYPAL,
    "", reference, "Donasi VIP", 900, playerName);
```

Full working script: [../examples/donasi-multi-metode.pwn](../examples/donasi-multi-metode.pwn).
