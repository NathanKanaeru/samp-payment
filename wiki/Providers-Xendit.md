# Provider: Xendit

Xendit is covered through **Payments API v3**
(`POST /v3/payment_requests`, `api-version: 2024-11-11`) for individual
channels, plus the **Invoice API** (`POST /v2/invoices`) for hosted
all-methods checkout. Indonesian channels are IDR-only; cards and the
hosted invoice also accept other currencies on accounts enabled for them.
Usable from both the [QRIS API](QRIS-API.md) (`QRIS_PROVIDER_XENDIT`) and
the [Payment API](Payment-API.md) (`PAY_PROVIDER_XENDIT`).

## Dashboard setup

1. Create a Xendit account; work in **Test mode** first (dashboard mode
   switch). Test vs live is decided by the API key, not the host — both
   use `https://api.xendit.co`.
2. **Settings → Developers → API Keys**: create a **Secret API Key** and
   put it in `xendit_secret_key`. Give it the money-in permissions your
   channels need.
3. **Settings → Developers → Webhooks**: set the webhook URL to your
   public endpoint, default path `/qris/xendit`
   (`webhook_path_xendit`), e.g. `https://pay.example.com/qris/xendit`,
   and copy the **Callback Verification Token** into
   `xendit_callback_token`. Test-mode and live tokens/URLs are separate.
4. Enable the channels you want (below).

Config keys: [Configuration](Configuration.md#xendit).

## Merchant activation

Every channel must be **activated on the Xendit account**
(Dashboard → Configuration → Payment Methods). Several are non-instant /
eligibility-gated (e.g. BCA VA, cards, direct debit, PayLater) and may
need business verification or a review period. A create against an
inactive channel fails at the gateway and the error is surfaced via
`OnPaymentFailed()` / `OnQRISFailed()` — never a fake success. If a
channel errors with a not-activated message, that is an account setting,
not a plugin bug; see [FAQ](FAQ.md).

## Methods and channel strings

Channel strings are case-insensitive; legacy prefixes/suffixes are
normalised (`ID_DANA` → `dana`, `bca_va` → `bca`).

| Method | Channel | Instruction |
|---|---|---|
| `PAY_METHOD_QRIS` | `""` / `qris` | QR string (render it, or use the [QR textdraw](QR-TextDraw.md)) |
| `PAY_METHOD_VIRTUAL_ACCOUNT` / `PAY_METHOD_BANK_TRANSFER` | `bca`, `bni`, `bri`, `mandiri`, `permata`, `bsi`, `bjb`, `cimb`, `bss` (Sahabat Sampoerna), `bnc`, `muamalat`, `dbs`, `ina` | VA number |
| `PAY_METHOD_EWALLET` | `ovo` (needs `customer_phone`, E.164 e.g. `+62812…`), `dana`, `linkaja`, `shopeepay`, `astrapay`, `jeniuspay`, `gopay` | OVO: push approval; others: redirect/deeplink |
| `PAY_METHOD_RETAIL_OUTLET` | `alfamart`, `indomaret` | Payment code |
| `PAY_METHOD_CARD` | `""` / `cards` + `token_id` | Redirect (3DS) or immediate result |
| `PAY_METHOD_PAYLATER` | `akulaku`, `kredivo` | Redirect URL |
| `PAY_METHOD_DIRECT_DEBIT` | `bri`, `mandiri`, `bca` + `token_id` | OTP / immediate result |
| `PAY_METHOD_HOSTED_CHECKOUT` | `""` | Xendit invoice URL (all enabled methods) |

Notes:

- **VA covers 13 banks; there is no Danamon VA** in Xendit's documented
  v3 channels. If you need Danamon VA, use
  [Midtrans via Snap](Providers-Midtrans.md).
- There is no Xendit Mandiri Bill — use VA channel `mandiri`.
- Cards need a frontend `payment_token_id` passed as `token_id`; the
  plugin never sees card numbers. Direct debit needs a
  `payment_token_id` from the account-linking flow
  (`POST /v3/payment_tokens`), done outside the plugin. JeniusPay's
  `$cashtag` can be passed via `token_id`.
- QRIS amounts: Rp1–Rp10.000.000 at the channel; the plugin's QRIS API
  validates Rp1.500–Rp10.000.000.
- In test mode the QR string may be a placeholder that cannot really be
  scanned; use Xendit's simulate flow for test payments.

## Webhook

- Path: `webhook_path_xendit`, default `/qris/xendit`.
- Verification: the `x-callback-token` header must equal
  `xendit_callback_token`, compared constant-time. Xendit does not
  HMAC-sign the body — the token is the only proof of origin, so the
  endpoint must be HTTPS and the token must stay secret.
- Relevant events: `payment.capture` (paid), `payment.failure`,
  `payment_request.expiry`, refund events. Amount binding and
  idempotency apply as for every provider.
- Details and reverse proxy: [Webhooks](Webhooks.md).

## Proof status (honest)

- **Mock/host-proven only.** Create/status/cancel/refund/webhook flows
  for QRIS and all channels pass against fixtures and the mock gateway
  (part of the 134/134 host tests), including the
  channel-not-activated error shape.
- **Not yet live-tested** against Xendit test mode — waiting on a test
  secret key. Unverified live details include the exact test-mode
  `qr_string` shape, `channel_properties` echo behaviour and the
  `payment_request.expiry` payload; expiry therefore also relies on the
  plugin timer + polling.
- Refund: QRIS refund validity is 7 days with per-issuer exceptions;
  some issuers do not support partial refunds. Refunds return only to
  the original funding source.

Full ledger: [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md).
