# Provider Research — samp-payment

Research from official docs as of 2026-12-24 for the samp-payment
plugin (originally samp-qris). Primary sources: docs.midtrans.com,
docs.xendit.co, archive.developers.xendit.co (legacy),
midtrans.com/pricing, developer.paypal.com, docs.stripe.com,
nowpayments.io. Fields not verified from official docs are marked
**UNVERIFIED**. Pricing figures that come only from secondary sources
are marked as secondary. Live-proof status per feature is tracked in
[API-COVERAGE.md](API-COVERAGE.md), not here.

## Decision summary

| Provider | Path used by the plugin | Short reason |
|---|---|---|
| Midtrans | Core API `POST /v2/charge` (+ Snap hosted for all-methods) | The documented Core API path today (outside SNAP BI); QRIS via `payment_type=qris`, VA/e-wallet/retail/PayLater/card-token via their Core API payment types, Snap `enabled_payments` where Core API does not offer a method (e.g. DANA, some VA banks). |
| Xendit | **Payments API v3** `POST /v3/payment_requests` | Xendit explicitly directs migration from direct per-channel (`/qr_codes`) and Payment API v2 (`POST /payment_requests` + `payment_method`) to v3. See §2.1. |
| PayPal | Orders v2 (`/v2/checkout/orders`) | Balance/card/Pay Later/Venmo (US) through one approve link; plugin auto-captures after buyer approval. |
| Stripe | Checkout hosted (`/v1/checkout/sessions`) | Every method active on the Stripe account (cards, Apple/Google Pay, Link, local methods by country) behind one hosted page; card numbers never touch the plugin. |
| NOWPayments | `POST /v1/payment` (crypto) | Fiat-priced payment paid in crypto; the ticker (BTC, ETH, USDT, 100+ tickers) is the channel. |

Legacy names that still appear in tutorials — do not mix them in:

- Xendit `payment_method: {type: "QRIS"}`, `actions.qr_checkout_string`,
  status `PENDING`, webhooks `payment_request.succeeded` /
  `payment_request.expired` are **Payment API v2 / old tutorial**
  shapes, not current v3. In v3: `channel_code`, `actions[]`
  (`PRESENT_TO_CUSTOMER`/`QR_STRING`), status `REQUIRES_ACTION`,
  webhooks `payment.capture` / `payment.failure` /
  `payment_request.expiry`.
- Xendit `POST /qr_codes` (`reference_id`/`external_id`, `type=DYNAMIC`,
  `qr_string`, webhook `qr.payment`) is **direct per-channel legacy**
  (§2.6, comparison only).
- Midtrans also has a SNAP BI path (`/{version}/qr/qr-mpm-generate`,
  OAuth B2B, `partnerReferenceNo`, `qrContent`) — out of scope for this
  plugin; do not mix SNAP fields into Core API.

Amounts are **minor units** in the generic `PAY_` API: IDR/JPY/KRW
whole, USD/EUR cents (`1050` = $10.50). Channels must be activated on
the merchant account; an inactive channel returns a clear gateway
error, never a fake success.

---

## 1. Midtrans Core API

### 1.1 Base URL & auth

| Environment | Base URL |
|---|---|
| Sandbox | `https://api.sandbox.midtrans.com` |
| Production | `https://api.midtrans.com` |

- Core API production requires an activation request; sandbox is
  active by default. Snap hosted uses `https://app.sandbox.midtrans.com`
  / `https://app.midtrans.com`.
- Auth: HTTP Basic, username = Server Key, empty password.
  `Authorization: Basic base64("<server_key>:")`
- Headers: `Content-Type: application/json`, `Accept: application/json`.
- Sandbox and production Server Keys differ; do not mix them up.

### 1.2 Charge (QRIS example)

`POST {base}/v2/charge` with `payment_type=qris`,
`transaction_details {order_id, gross_amount}`, optional
`item_details[]` (if sent, sum of `price × quantity` must equal
`gross_amount`), optional `customer_details`, optional
`qris: {acquirer: "gopay" | "airpay shopee"}` (default `gopay`; note
the space in `airpay shopee`), optional `custom_expiry`,
`custom_field1..3`, `metadata` (echoed back in notifications/status).

- `order_id`: unique per merchant, max 50 chars, alphanumeric +
  `- _ ~ .`; cannot be reused while `pending`/`settlement`, reusable
  after cancel/expire.
- `gross_amount` is an **integer** IDR in the request, but a **string**
  `"275000.00"` (two decimals) in responses/webhooks. Never compare as
  float; parse the string as-is for signature verification.
- QRIS acquirers: GoPay and AirPay Shopee (ShopeePay). The generated QR
  can be paid from any QRIS-compatible app (any issuer), not only the
  acquirer's app.
- Success response: `status_code` string `"201"`, `transaction_status`
  `pending`, `actions[]` with `generate-qr-code` (QR PNG URL, no
  border) and `generate-qr-code-v2` (PNG with ASPI-format border). Take
  URLs from the response (they follow the environment and carry the
  `transaction_id`); do not construct them.
- `qr_string`: the QRIS Core API page does not list it in the example
  response, but the official GoPay QRIS POS page shows a `qr_string`
  field in the charge response. Safe conclusion: it **may be present**;
  the parser must accept either, with `actions generate-qr-code` (image
  URL) or `qr_string` (render it yourself) as display paths. Live
  sandbox proof on 24 Dec 2026: the real response contained both
  `qr_string` (245 chars) and both QR actions (see API-COVERAGE.md).
- `expiry_time`: Midtrans is gradually adding it to charge & status
  responses; merchants must be ready to accept/ignore it. Exact QRIS
  format was **UNVERIFIED** from docs (fixtures use
  `"YYYY-MM-DD HH:MM:SS"` GMT+7 following `transaction_time`); the live
  sandbox response on 24 Dec 2026 did contain `expiry_time`.
- Possible error codes: 400, 401, 402, 406, 410. Error bodies generally
  carry the same `status_code` + `status_message` shape.
- Other Core API payment types used by the plugin (VA banks, Mandiri
  Bill/echannel `bill_key`+`biller_code`, GoPay/ShopeePay deeplink/
  redirect actions, retail `payment_code`, Akulaku/Kredivo, card via
  frontend `token_id` with 3DS redirect) follow the same
  charge/status/cancel/refund/webhook shape; per-bank/per-method
  activation on the merchant account applies (MERCHANT-ACTIVATION in
  the coverage ledger). OVO/DANA are limited on Core API — the main
  path is Snap/BI-SNAP.

### 1.3 Custom expiry

`custom_expiry: {order_time, expiry_duration, unit}` with
`unit: second|minute|hour|day` (default `minute`); `order_time` is
ISO-8601-ish GMT+7, or expiry counts from transaction time.

- Default QRIS/GoPay expiry: **15 minutes**. GoPay docs give a range of
  min 20 seconds, max 7 days; charge docs give max QRIS expiry of
  **5 days** for acquirer AirPay/ShopeePay and **7 days** for GoPay.
  Requests over the max are rejected.
- Docs warning: do not set expiry < 15 minutes — Midtrans's expiry
  scheduler is only reliable for ≥15 minutes and can lag (batch). For
  real-time expiry under 15 minutes, call the cancel/expire API
  yourself. Plugin implication: a local countdown may be shorter, but
  the authoritative status stays webhook/status; call the expire API
  when the local timer ends if the QR must truly die.

### 1.4 Status, cancel, expire, refund

Same Basic auth; identifier may be `order_id` or `transaction_id`.

| Operation | Endpoint | Notes |
|---|---|---|
| Get status | `GET /v2/{order_id}/status` | Same shape as the notification (including `signature_key`, `settlement_time` once settled, `issuer`, `acquirer`). Polling fallback. |
| Cancel | `POST /v2/{order_id}/cancel` | Only before settlement. Cancels a pending QRIS transaction. |
| Expire | `POST /v2/{order_id}/expire` | `pending` → `expire`; afterwards `order_id` can be reused. |
| Refund | `POST /v2/{order_id}/refund` | One endpoint for all refund use cases. Legacy `.../refund/online/direct` still works for old merchants. |

- Cancel/expire responses are the same transaction object
  (`transaction_status` = `cancel`/`expire`, etc.). Exact
  message/status_code per case (e.g. cancelling an already-expired
  transaction) is **UNVERIFIED** — parsers must rely on
  `transaction_status`, not `status_message`.
- Refund: QRIS supports the refund API (with credit_card, gopay,
  shopeepay, dana, ovo, kredivo, akulaku per the current Refund
  Transactions page). Requirement: status `settlement`; while
  pending/capture/authorize use cancel instead.
  - Body (all optional): `{refund_key, amount, reason}`.
  - `refund_key`: merchant refund ID; reuse the same key to retry the
    same refund (max 7 days after the first attempt), a new key for a
    new refund. Without it Midtrans generates one and every call is a
    new request (double-refund risk).
  - `amount`: Long; empty = full refund. Partial refund yields
    `partial_refund`. Docs note ShopeePay (and OVO) do not currently
    support partial refund — for QRIS acquirer `airpay shopee` treat
    partial as **UNVERIFIED**/at risk of rejection.
  - `reason`: max 255 chars; mandatory for BNI cards, optional for QRIS.
  - Response carries `transaction_status` `refund`/`partial_refund`,
    `refund_amount` (string), `refund_key`, `gross_amount` (string).
  - Max QRIS refund window (Refund Transactions page): acquirer
    ShopeePay — issuer ShopeePay (on-us) 365 days, other issuers
    (off-us) 7 days; acquirer GoPay — on-us 45 days, off-us 7 days.
    The older Refund API page gives different AirPay figures
    (24 hours / operating hours 06:00–23:30 GMT+7). **Docs conflict
    recorded** — use the conservative figure and verify against the
    dashboard/account before promising refunds to players.
  - Refund may require feature activation on the account (ask Midtrans
    support). GoPay Static QRIS (not this plugin's path) can only
    refund via `transaction_id` since Jan 2024.

### 1.5 Webhook (HTTP notification) & statuses

- POST JSON to the Payment Notification URL set in the dashboard (MAP)
  on every `transaction_status` change. Endpoint must be HTTPS and
  answer fast (Midtrans timeout 30 s; <5 s recommended).
- Idempotent: the same notification can arrive twice; order can be
  reversed (settlement before pending). Never let a late `pending`
  overwrite `settlement`. When in doubt, confirm via GET status.
- Signature verification (mandatory before trusting the body):

```
signature_key = SHA512(order_id + status_code + gross_amount + server_key)
```

  Concatenate the strings as-is — `gross_amount` exactly as in the
  payload (e.g. `"10000.00"`) — lowercase hex output, constant-time
  comparison.
- Payment success is all three: `status_code == "200"`,
  `fraud_status == "accept"`, `transaction_status` `settlement`
  (or `capture` for cards).
- QRIS webhook fields: `transaction_status`, `status_code` (string;
  `201` pending created, `200` settlement, `202` expire in docs
  examples), `status_message` (`"midtrans payment notification"`),
  `signature_key`, `order_id`, `transaction_id`, `merchant_id`,
  `gross_amount` (string), `currency` (`"IDR"`, the only one
  supported), `payment_type` (`"qris"`), `transaction_time`
  (`"YYYY-MM-DD HH:MM:SS"` GMT+7), `settlement_time` (when settled),
  `fraud_status`, `acquirer`, `issuer` (payer app provider),
  `transaction_type` (`on-us`/`off-us`), and for acquirer airpay
  shopee only: `shopeepay_reference_number`, `reference_id`.
- `transaction_status` lifecycle: `pending` → `settlement` / `expire` /
  `cancel` / `deny`; `settlement` → `refund` / `partial_refund` /
  `chargeback` / `partial_chargeback`. For the plugin: `settlement` =
  paid, grant the item/balance; `expire`/`cancel`/`deny` = dead.

### 1.6 Amount limits, MDR, settlement (caveats)

- Midtrans-specific QRIS amount limits (min/max IDR) were not found on
  the official QRIS Core API page: **UNVERIFIED**. The QRIS network
  generally caps at Rp10,000,000 per transaction (see Xendit §2.5);
  the plugin validates its invoice range and treats provider rejection
  as a normal error. A practical donation minimum is a product
  decision, not a verified Midtrans limit.
- MDR/fee: Midtrans's official pricing page lists QRIS at
  **0.7%/transaction** (gaming/digital-product rates may differ; VAT
  wording differs between the EN/ID pages — the EN version states QRIS
  is among those already including VAT). Since 1 Oct 2026 the BI MDR
  for regular merchants is 0% up to Rp100,000 and 0.7% above it
  according to secondary sources; the indexed Midtrans pricing page
  still shows 0.7% flat. **Do not hardcode a 0% assumption** — the
  final fee follows the merchant contract/account.
- Settlement/payout: no QRIS settlement SLA schedule was found in the
  indexed official API/pricing docs: **UNVERIFIED** from official
  sources. Secondary sources say funds can be withdrawn after ~3
  business days. The plugin does not need this (merchant-side only).

### 1.7 Fixture signature vectors

Fixtures use `order_id=QRIS-TEST-0001`, `gross_amount="10000.00"`,
test server key `SB-Mid-server-testkey`:

- settlement (`status_code=200`):
  `SHA512("QRIS-TEST-000120010000.00SB-Mid-server-testkey")`
  = `d7719a35d2eb10c09f43cc6464b4a3fc1b757f052fcebcb8e95f3522229636ca7d35d2731e58507e518a16b5ace5d372807a41a23f7cc67b2048ea5a5fbdd26c`
- expire (`status_code=202`):
  `SHA512("QRIS-TEST-000120210000.00SB-Mid-server-testkey")`
  = `7bb79b03b8cca5faad8dcc196a691b05dcbc66d50aecc844ee25cbca8e89679d03e30800ff5e075ae1f532c08d6777290a1cc9f9b12f9dad5a9d076824763686`

Computed with Python `hashlib.sha512`. The plugin's signature tests
must pass for both webhook fixtures + settlement status, and fail when
one amount digit is changed.

---

## 2. Xendit Payments API v3

### 2.1 Three API generations — decision: v3

| Generation | QRIS endpoint | Characteristic shape | Status per Xendit |
|---|---|---|---|
| Direct per-channel (legacy) | `POST /qr_codes` | `external_id`/`reference_id`, `type=DYNAMIC`, `qr_string`, webhook `qr.payment` | Legacy; official migration guide to v3. |
| Payment API v2 | `POST /payment_requests` (no `/v3`) | mandatory inline `payment_method` (`type`, `reusability`, channel sub-object), `amount`, webhooks `payment.succeeded`/`payment.failed`/`payment_method.expired` | Legacy; official migration guide to v3. `qr_checkout_string` + `payment_request.succeeded` tutorials come from this era. |
| **Payments API v3 (chosen)** | `POST /v3/payment_requests` | `type=PAY`, `channel_code=QRIS`, `request_amount`, `actions[]`, webhook `payment.capture` etc. | The active recommended path; new channels/features land only here. |

Reasons: Xendit's two official migration guides (direct→v3, v2→v3)
state v3 is the unified architecture opening the newest
channels/features, legacy limited to old channels — building on
legacy means a forced migration later (secondary sources also mention
a legacy API maintenance fee — **secondary, UNVERIFIED**); uniform
shape (one endpoint, `channel_code` + `channel_properties`, standard
actions); official cancel/simulate endpoints and QR-supporting refund
in v3; no v2 `payment_method.expired`-after-success webhook trap.

Consequence: repo Xendit fixtures follow v3. The file name stays
`xendit_webhook_succeeded.json`, but the event inside is
`payment.capture` with `data.status=SUCCEEDED` — that is "succeeded"
in v3.

### 2.2 Auth & headers

- Single base URL `https://api.xendit.co` — test vs live is decided by
  the API key (test secret keys start `xnd_development_...`), not the
  host. **UNVERIFIED**: the exact live secret-key prefix was not read
  from official docs in this research; do not validate key prefixes in
  the plugin.
- Auth: HTTP Basic, username = secret API key, empty password:
  `Authorization: Basic base64("<secret_key>:")`.
- Required v3 header: `api-version: 2024-11-11`.
- Optional headers: `for-user-id` (xenPlatform sub-account),
  `with-split-rule`. Out of plugin scope.
- Idempotency: the `X-IDEMPOTENCY-KEY` header exists in the Xendit
  ecosystem (older SDKs); its applicability/exact form on v3
  payment_requests is **UNVERIFIED** from the v3 pages read. The plugin
  relies on a unique `reference_id` + GET status before retrying a
  create, and may send an idempotency key once verified in sandbox.

### 2.3 Create, status, cancel, simulate

`POST https://api.xendit.co/v3/payment_requests` — QRIS body pattern:
`{reference_id, type:"PAY", country:"ID", currency:"IDR",
request_amount, capture_method:"AUTOMATIC", channel_code:"QRIS",
channel_properties:{expires_at}, description?, metadata?}`. The same
endpoint serves the other channels the plugin uses (VA banks,
e-wallets, retail, card token, PayLater, direct debit, hosted
invoice) with their own `channel_code`/`channel_properties`.

- `reference_id`: merchant ID, 1–255 chars; must be unique for CARDS,
  treat as unique per transaction for QRIS (plugin reconciliation key).
- `type`: `PAY` = one payment (dynamic single-pay QR).
  `REUSABLE_PAYMENT_CODE` = static multi-pay QR (out of scope).
- `request_amount`: number (not string); IDR effectively without
  decimals — send an integer.
- `capture_method`: `AUTOMATIC` (default); `MANUAL` is card-only.
- `channel_properties.expires_at`: ISO-8601 UTC (`...Z`). The QRIS
  channel supports setting expiry; `expires_at` + `qr_string_type`
  examples appear for the PromptPay QR channel in the same create
  reference. Whether `qr_string_type: "DYNAMIC"` is required/allowed
  for QRIS: **UNVERIFIED** — do not send it until verified in sandbox;
  `type=PAY` already states single-pay.
- `metadata`: max 50 keys, key ≤40 chars, primitive value ≤500 chars.
- Response: payment request object with `payment_request_id` (`pr-`
  prefix, 39 chars — store as provider ref; `reference_id` is the
  plugin's own ID), `status: "REQUIRES_ACTION"`, and `actions[]`. The
  QR to display is the action with `type=PRESENT_TO_CUSTOMER` and
  `descriptor=QR_STRING`; its `value` is the EMVCo qr_string to render
  yourself. Other known descriptors: `PAYMENT_CODE`,
  `VIRTUAL_ACCOUNT_NUMBER`, `WEB_URL`, `DEEPLINK_URL`, etc. Find by
  descriptor, never by index `[0]`.
- In test mode the qr_string may be an unscannable placeholder (noted
  for the old QR path; for v3 **UNVERIFIED** — assume the same and test
  payments via simulate).
- No top-level `qr_string`/`expires_at` in v3; expiry lives in
  `channel_properties.expires_at` (request echo / effective value). If
  `expires_at` is not sent, the effective value returned is
  **UNVERIFIED** — the plugin always sends it explicitly so the
  countdown is certain.

| Operation | Endpoint | Notes |
|---|---|---|
| Get status | `GET /v3/payment_requests/{payment_request_id}` | Same payment request object; after success carries `latest_payment_id` (`py-...`). Polling fallback. |
| Cancel | `POST /v3/payment_requests/{payment_request_id}/cancel` | Cancels a request still `REQUIRES_ACTION`; status becomes `CANCELED`, QR can no longer be paid. |
| Simulate (test) | `POST /v3/payment_requests/{payment_request_id}/simulate` | Test-only; simulates a completed payment. Exact body **UNVERIFIED** (indexed reference page without a readable body example); verify in sandbox. |

Payment request statuses (PAY flow needing action): `REQUIRES_ACTION`
(QR shown, awaiting payment), `SUCCEEDED` (paid — store `payment_id`
from webhook/`latest_payment_id`; webhook `payment.capture`),
`FAILED` (check `failure_code`; not all channels send failure
notifications; webhook `payment.failure`), `CANCELED` (cancelled via
cancel API), `EXPIRED` (past expiry; webhook `payment_request.expiry`),
`PENDING` (partner has not responded, no-action flow; wait for
webhook), `ACCEPTING_PAYMENTS` (`REUSABLE_PAYMENT_CODE` only),
`AUTHORIZED` (manual-capture cards only; webhook
`payment.authorization`).

### 2.4 Webhook & refund

- Webhook URL is set in the Xendit dashboard (Settings → Webhooks),
  per test/live mode. Relevant Payments API events: `payment.capture`
  (success collected), `payment.failure`, `payment.authorization`,
  `payment.expiry` (authorization expired), `payment_request.expiry`
  (payment request expired), `refund.succeeded`, `refund.failed`.
- Verification: the `x-callback-token` header carries the account's
  webhook verification token (from the dashboard); compare
  constant-time against the configured token. **There is no body
  HMAC/signature** — the static per-account/mode token is the only
  proof of origin, so the endpoint must be HTTPS and the token must
  not leak. Test and live tokens differ; store per mode.
- Answer 200 immediately; process idempotently (key: `payment_id` +
  event/status). Webhooks can fail to arrive — polling GET status is
  the officially recommended fallback.
- `payment.capture` payload envelope: `{event, business_id, created,
  data:{payment_id, business_id, reference_id, payment_request_id,
  type, country, currency, request_amount, capture_method,
  channel_code, status:"SUCCEEDED", captures:[{capture_id,
  capture_timestamp, capture_amount}], payment_details, metadata,
  created, updated}}`.
  - Reconciliation keys: `data.reference_id` (plugin ID) and/or
    `data.payment_request_id`. Store `data.payment_id` (`py-...`) —
    needed for refunds.
  - `data.status`: `AUTHORIZED|CANCELED|SUCCEEDED|FAILED|EXPIRED|PENDING`.
  - Verify `data.captures[].capture_amount` equals `request_amount`
    and the plugin order amount before granting anything.
  - `data.payment_details` is provider-dependent (e.g. `issuer_name`,
    `payer_name`, `receipt_id`, `fund_source`); exact QRIS fields
    **UNVERIFIED** — do not depend on them.
  - `data.failure_code` appears on `payment.failure` (e.g.
    `INSUFFICIENT_BALANCE`, `PAYMENT_REQUEST_EXPIRED`,
    `USER_DECLINED_PAYMENT`, ...).
  - Exact `payment_request.expiry` payload shape is **UNVERIFIED**
    from the pages read; assume the envelope `{event, business_id,
    created, data:{payment_request_id, reference_id, status:"EXPIRED",
    ...}}` with a parser tolerant of extra fields. Never make the
    expiry webhook the only expiry signal — local timer + GET status
    are primary.
- Refund: `POST https://api.xendit.co/v3/refunds` (header
  `api-version: 2024-11-11` following the v3 pattern; the create-refund
  page states Basic security), body `{reference_id, payment_id,
  amount?, reason}`.
  - Uses **`payment_id`** (`py-...` from the capture webhook /
    `latest_payment_id`), **not** `payment_request_id`. The endpoint
    also accepts certain legacy IDs including QR `qrpy_...`.
  - `reference_id` required, unique per refund. `amount` optional
    (empty = full; >0; partial depends on channel). `reason` required
    (string; older docs example `REQUESTED_BY_CUSTOMER`; exact v3 enum
    **UNVERIFIED**).
  - Response: refund object `refund_id` (`rfd-<uuid>`), `payment_id`,
    `status` `PENDING|SUCCEEDED|FAILED`, `amount`, `currency`,
    `reason`, `created`, `failure_code` on failure. If `PENDING`, wait
    for `refund.succeeded`/`refund.failed` or GET the refund.
    `GET /v3/refunds?payment_id=py-...` lists a payment's refunds.
  - QRIS channel: Refund ✓, Partial Refund ✓, Multiple Partial Refund
    ✓, refund validity **7 days*** (QRIS channel page; per-issuer
    details: some issuers do not support partial, e.g. GoPay; some do
    not support full refund under 24 hours, CIMB — see the Limitations
    table on Xendit's QRIS page). Refunds return only to the original
    funding source. The original transaction fee generally does not
    come back.
  - The old refund page's `POST /refunds` with `payment_request_id` +
    `currency` is the pre-v3 shape; the plugin uses `/v3/refunds` +
    `payment_id`.

### 2.5 Amount limits, expiry, settlement, MDR (caveats)

From the official QRIS channel page (Payments API):

| Aspect | Value |
|---|---|
| Min amount | Rp1 |
| Max amount | Rp10,000,000 |
| Set expiry | ✓ supported |
| Payment request expiry | 48 hours (read as channel default/max; whether `expires_at` may exceed 48 hours: **UNVERIFIED** — the plugin sets a short expiry, e.g. 5–15 minutes, far below the limit) |
| Processing time | INSTANT |
| Settlement | **T+1 business day** (channel page; secondary sources say other method tables write T+2 — conflict recorded, official channel figure used) |
| Refund validity | 7 days* (per issuer, §2.4) |
| Fund flow | Aggregator |

MDR/fee: Xendit's pricing page was not read directly in this research.
Secondary sources consistently state QRIS **0.7% including VAT** for
transactions >Rp100,000 (BI MDR; ≤Rp100,000 0% since 1 Oct 2026 for
regular merchants) **plus a fixed processing fee of
Rp4,000/transaction** since 1 Oct 2026. Every Xendit fee figure in
this paragraph is **UNVERIFIED from official sources** — verify
against the pricing page/account dashboard before computing margins
on small donations (a fixed Rp4,000 is very noticeable on a Rp10,000
donation if true).

### 2.6 Legacy `/qr_codes` path (comparison only)

From archive.developers.xendit.co (QR Codes V1) and the migration
guide (`api-version: 2022-07-31` in the help center): create
`POST https://api.xendit.co/qr_codes` (Basic secret key; newer body
`{reference_id, type:"DYNAMIC", currency:"IDR", channel_code, amount,
callback_url, expires_at?}`, old V1 body `{external_id, type:"DYNAMIC",
callback_url, amount, metadata}`; `amount` min Rp1,500 / max
Rp10,000,000 in V1 vs min Rp1 in v3; `STATIC` = multi-pay free-amount
QR). Response `{id:"qr_...", external_id, amount, qr_string,
callback_url, type, status:"ACTIVE"|"INACTIVE", created, updated,
metadata}`; test-mode `qr_string` can be `"some-random-qr-string"`.
Get `GET /qr_codes/{external_id}` (external_id, not the QR id);
payments `GET /qr_codes/payments?external_id=...` (`qrpy_...`,
`COMPLETED`). Simulate differs by version (V1
`POST /qr_codes/{external_id}/payments/simulate` vs help-center
`POST https://api.xendit.co/id/payments/simulate`) — another reason
legacy is avoided. Webhook POST to `callback_url` with
`x-callback-token`, event `qr.payment`, status `COMPLETED`; no expiry
webhook on this path; no documented V1 QR cancel endpoint (existence
**UNVERIFIED**).

---

## 3. PayPal Orders v2

- Base URLs: sandbox `https://api-m.sandbox.paypal.com`, production
  `https://api-m.paypal.com`. Sandbox and Live apps/credentials are
  separate (developer.paypal.com → Apps & Credentials).
- Auth: OAuth2 client credentials — `POST /v1/oauth2/token` with HTTP
  Basic `client_id:client_secret` — then `Authorization: Bearer
  <access_token>` on API calls. The plugin caches the token.
- Create: `POST /v2/checkout/orders` → order with an approve link the
  player opens (PayPal balance, cards, Pay Later, Venmo (US)).
  Status/poll: `GET /v2/checkout/orders/{id}`; when the order reaches
  APPROVED the plugin auto-captures
  (`POST /v2/checkout/orders/{id}/capture`). Cancel is local (an
  unapproved order simply lapses). Refund:
  `POST /v2/payments/captures/{capture_id}/refund`.
- Webhook verification: postback to
  `POST /v1/notifications/verify-webhook-signature` with the raw body
  and the webhook ID from the app's webhook subscription — the raw
  body must be forwarded unmodified.
- Currencies: PayPal-supported (USD, EUR, ...); amounts in minor units
  in the plugin API.
- Live proof (24 Dec 2026, sandbox): OAuth + create USD 1.00 order
  from Pawn, approve link issued, 5 s polling detected APPROVED →
  auto-capture, `OnPaymentPaid` exactly once, refund COMPLETED
  (capture REFUNDED, order COMPLETED), cross-checked against the
  PayPal API. Public webhook is mock-proven only; live detection went
  through polling (see API-COVERAGE.md).
- Pricing/settlement: not covered by this research — **UNVERIFIED**
  here; check the merchant's PayPal fee schedule and payout terms
  before quoting margins. Fees depend on account/country/method.

## 4. Stripe Checkout (hosted)

- Base URL: `https://api.stripe.com`. Test vs live is decided by the
  secret key (`sk_test_...` / `sk_live_...` from dashboard.stripe.com
  → Developers → API keys).
- Auth: `Authorization: Bearer <secret_key>`.
- Create: `POST /v1/checkout/sessions` → hosted checkout URL covering
  every method active on the account (cards, Apple/Google Pay, Link,
  local methods by country; optionally restricted via
  `stripe_payment_method_types`). Success/cancel return URLs are
  static pages the merchant hosts. Status/poll:
  `GET /v1/checkout/sessions/{id}` (session complete/paid,
  payment_intent succeeded = paid). Cancel: expire the session.
  Refund: `POST /v1/refunds` against the payment_intent/charge.
- Webhook verification: `Stripe-Signature` header, HMAC-SHA256 over
  the raw body with the endpoint signing secret (`whsec_...`), 300 s
  timestamp tolerance (replay protection). Proven in host tests
  (vector + replay + bad-signature 401); public webhook not yet
  live-tested.
- Currencies: Stripe-supported; amounts in minor units in the plugin
  API.
- Live proof (24 Dec 2026, sandbox): Checkout Session USD 1.00 created
  from Pawn, checkout URL issued, test card paid, 5 s polling detected
  paid, `OnPaymentPaid` exactly once, session complete/paid,
  payment_intent succeeded; plugin refund proven live on retest after
  fixing FetchStatus to store the capture_id from polling (see
  API-COVERAGE.md).
- Pricing/settlement: not covered by this research — **UNVERIFIED**
  here; Stripe fees and payout schedules vary by country/method and
  account settings, check the Stripe dashboard.

## 5. NOWPayments (crypto)

- Base URL: `https://api.nowpayments.io`.
- Auth: `x-api-key` header with the account API key. IPN callbacks are
  signed with a separate IPN secret.
- Create: `POST /v1/payment` — fiat-priced payment paid in crypto; the
  ticker (BTC, ETH, USDT, 100+ tickers) is the plugin channel, and
  the instruction shown to the player is the crypto pay address/amount.
  Status/poll: `GET /v1/payment/{id}`. Cancel is local (the payment
  lapses). Refund is manual via the NOWPayments dashboard — there is
  no plugin refund call.
- Webhook (IPN) verification: HMAC-SHA512 over the sorted-JSON body
  with the IPN secret, compared against the signature header.
- Status: host-proven only (fixtures + signature vectors);
  **NOT-LIVE-TESTED** — waiting for an API key (see API-COVERAGE.md).
  Exact live status strings/expiry behavior beyond the fixtures are
  **UNVERIFIED** until that test.
- Pricing/settlement: not covered by this research — **UNVERIFIED**
  here; NOWPayments fees, minimum amounts per ticker, and payout
  terms must be checked on the account before quoting margins.

---

## 6. Plugin implementation implications (summary)

1. Provider abstraction with operations: create (→ structured
   instruction: qr_string/image URL, VA number, payment code,
   redirect/checkout URL, crypto address + expiry + provider ref),
   get status, cancel/expire, refund, parse + verify webhook.
   Internal status mapping includes Midtrans
   `pending/settlement/expire/cancel/deny/refund/partial_refund`,
   Xendit v3 `REQUIRES_ACTION/SUCCEEDED/EXPIRED/CANCELED/FAILED`,
   PayPal order APPROVED → capture, Stripe session complete/paid,
   NOWPayments finished.
2. Amounts: minor units in the generic API; Midtrans request integer /
   response string `"10000.00"`, Xendit number. Store the order amount
   as an integer and match exactly before granting rewards. Validate
   the plugin range and treat provider rejection as a normal error.
3. Expiry: always set explicitly (Midtrans `custom_expiry` ≥15 minutes
   for a reliable scheduler, or shorter + call the expire API
   yourself; Xendit `channel_properties.expires_at`). UI countdown
   from the same expiry.
4. Webhook is the primary source of truth, status polling the
   fallback. Idempotent + out-of-order tolerant at every provider;
   paid fires exactly once per invoice.
5. Verification: Midtrans SHA512 signature; Xendit `x-callback-token`
   constant-time; PayPal `verify-webhook-signature` postback with raw
   body; Stripe `Stripe-Signature` HMAC-SHA256 with 300 s tolerance;
   NOWPayments IPN HMAC-SHA512 sorted-JSON. Reject webhooks that fail
   verification without changing state.
6. Store complete provider refs (Midtrans order/transaction ID,
   Xendit reference/payment_request/payment ID, PayPal order/capture
   ID, Stripe session/payment_intent, NOWPayments payment ID).
7. Still to verify in real sandbox tests (with keys): Xendit QRIS
   `channel_properties` (`qr_string_type` needed or not, `expires_at`
   echo), v3 simulate body, `payment_request.expiry` payload, v3
   refund `reason` enum, v3 idempotency header; NOWPayments live
   create/IPN; public webhooks for every provider; final fees at both
   Indonesian providers on a real merchant account. (Midtrans
   `qr_string` presence and `expiry_time`, and the PayPal/Stripe
   sandbox flows, were proven live on 24 Dec 2026 — see
   API-COVERAGE.md.)

## 7. Fixtures

In `tests/fixtures/` (QRIS-scope set; the multi-provider expansion
added per-method fixtures for VA/e-wallet/retail/card/Snap, Xendit
channels, PayPal, Stripe, and NOWPayments alongside these):

| File | Contents |
|---|---|
| `midtrans_charge_ok.json` | QRIS charge response `201 pending` + actions + qr_string. |
| `midtrans_status_settlement.json` | GET status settlement response (valid signature, §1.7). |
| `midtrans_webhook_settlement.json` | Settlement notification (valid signature). |
| `midtrans_webhook_expire.json` | Expire notification `202` (valid signature). |
| `xendit_create_ok.json` | Create v3 response `REQUIRES_ACTION` + QR_STRING action. |
| `xendit_status_ok.json` | GET payment request `SUCCEEDED` + `latest_payment_id`. |
| `xendit_webhook_succeeded.json` | Webhook `payment.capture`, `data.status=SUCCEEDED`. |

Fixture IDs/amounts are consistent across files per provider
(Midtrans `QRIS-TEST-0001`/Rp10,000; Xendit
`samp-qris-test-0001`/Rp10,000) so create→webhook→status flow tests can
be chained. Fixture qr_strings are EMVCo format examples from the
docs, not payable QR codes.

## 8. Sources

Midtrans:
- https://docs.midtrans.com/reference/qris
- https://docs.midtrans.com/reference/qris-object
- https://docs.midtrans.com/docs/gopay-qris-pos-integration
- https://docs.midtrans.com/reference/overview-17
- https://docs.midtrans.com/docs/transaction-status-cycle
- https://docs.midtrans.com/reference/charge-transactions-1
- https://docs.midtrans.com/reference/custom-expiry-object
- https://docs.midtrans.com/docs/coreapi-advanced-features
- https://docs.midtrans.com/docs/api-authorization-headers
- https://docs.midtrans.com/reference/authorization
- https://docs.midtrans.com/reference/refund-transaction
- https://docs.midtrans.com/reference/refund-api-1
- https://docs.midtrans.com/reference/direct-refund-transaction
- https://docs.midtrans.com/reference/get-transaction-status-1 (Handling HTTP Notification)
- https://docs.midtrans.com/reference/mpm-api-qris (SNAP, out of scope)
- https://midtrans.com/pricing

Xendit:
- https://docs.xendit.co/docs/qris
- https://docs.xendit.co/docs/migrate-direct-per-method-apis-to-v3
- https://docs.xendit.co/docs/migrate-payment-api-v2-to-v3
- https://docs.xendit.co/docs/pay-one-off-payment
- https://docs.xendit.co/docs/payments-api-webhooks
- https://docs.xendit.co/apidocs/create-payment-request
- https://docs.xendit.co/apidocs/get-payment-request
- https://docs.xendit.co/apidocs/cancel-payment-request
- https://docs.xendit.co/apidocs/simulate-payment-test-mode
- https://docs.xendit.co/apidocs/payment-webhook-notification
- https://docs.xendit.co/apidocs/create-a-refund
- https://docs.xendit.co/apidocs/list-refunds-for-a-payment
- https://docs.xendit.co/docs/refund-payment-request
- https://docs.xendit.co/docs/available-payment-methods
- https://archive.developers.xendit.co/api-reference/qr-codes/
- https://help.xendit.co/hc/en-us/articles/11663847733785-How-to-create-QR-Code-with-API-in-test-mode
- https://help.xendit.co/hc/en-us/articles/11664497664793-How-to-create-QR-Code-with-API-in-live-mode

PayPal / Stripe / NOWPayments:
- https://developer.paypal.com/docs/api/orders/v2/
- https://developer.paypal.com/docs/api/webhooks/v1/
- https://docs.stripe.com/api/checkout/sessions
- https://docs.stripe.com/webhooks
- https://nowpayments.io (API docs via account dashboard)
