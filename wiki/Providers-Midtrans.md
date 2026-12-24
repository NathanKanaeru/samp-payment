# Provider: Midtrans

Midtrans is covered through the classic **Core API** (`/v2/charge`) plus
**Snap** hosted checkout for the methods classic Core API does not offer.
IDR only. Usable from both the [QRIS API](QRIS-API.md)
(`QRIS_PROVIDER_MIDTRANS`) and the [Payment API](Payment-API.md)
(`PAY_PROVIDER_MIDTRANS`).

## Dashboard setup

1. Create a Midtrans merchant account and open the dashboard
   (sandbox first: the sandbox dashboard is separate from production).
2. **Settings → Access Keys**: copy the **Server Key** into
   `midtrans_server_key`. Sandbox keys start with `SB-Mid-server-`,
   production keys with `Mid-server-`.
3. Set `midtrans_production=0` for sandbox, `1` for production — it must
   match the key type.
4. **Settings → Configuration**: set the **Payment Notification URL** to
   your public webhook URL, default path `/qris/midtrans`
   (`webhook_path_midtrans`), e.g. `https://pay.example.com/qris/midtrans`.
   See [Webhooks](Webhooks.md).
5. Optionally set `midtrans_acquirer=gopay` (default) or
   `airpay shopee` for QRIS.

Config keys: [Configuration](Configuration.md#midtrans).

## Merchant activation

- Sandbox Core API is on by default; **production Core API needs an
  activation request** to Midtrans.
- Each payment method must also be **activated on the merchant account**
  (dashboard payment-method settings / account manager). A create against
  an inactive method fails at the gateway with a clear error surfaced via
  `OnPaymentFailed()` / `OnQRISFailed()` — it never fake-succeeds.
- Refund capability may need activation on the account; verify before
  promising refunds to players.

## Methods and channel strings

Channel strings are case-insensitive. `PAY_METHOD_*` values are in
[Payment API](Payment-API.md#methods).

| Method | Channel | Route | Instruction |
|---|---|---|---|
| `PAY_METHOD_QRIS` | `""` (configured acquirer), `gopay`, `airpay shopee` / `shopeepay` | Core API | QR string + QR image URL |
| `PAY_METHOD_VIRTUAL_ACCOUNT` / `PAY_METHOD_BANK_TRANSFER` | `bca`, `bni`, `bri`, `permata`, `cimb` | Core API | VA number |
| `PAY_METHOD_VIRTUAL_ACCOUNT` | `mandiri` | Core API `echannel` (Mandiri has no plain VA) | Bill key |
| `PAY_METHOD_VIRTUAL_ACCOUNT` | `danamon`, `bsi`, `seabank`, `saqu`, `other` | **Snap** (not in classic Core API) | Redirect to Snap page |
| `PAY_METHOD_MANDIRI_BILL` | `""` / `mandiri` | Core API `echannel` | `biller_code/bill_key` |
| `PAY_METHOD_EWALLET` | `gopay`, `shopeepay` | Core API | Deeplink / QR |
| `PAY_METHOD_EWALLET` | `ovo` | Core API, needs `customer_phone`, fixed ~65 s approval window, no code/URL | None (push approval in OVO app) |
| `PAY_METHOD_EWALLET` | `dana` | **Snap** (not in classic Core API) | Redirect to Snap page |
| `PAY_METHOD_RETAIL_OUTLET` | `indomaret`, `alfamart`, `alfamidi`, `dan+dan` | Core API `cstore` (Alfamidi/DAN+DAN codes are payable across the Alfamart group) | Payment code |
| `PAY_METHOD_PAYLATER` | `akulaku`, `kredivo` | Core API | Redirect URL |
| `PAY_METHOD_CARD` | `""` + `token_id` | Core API `credit_card`, 3DS enabled | Redirect URL when challenged |
| `PAY_METHOD_HOSTED_CHECKOUT` | `""` = all active methods, or a comma list | Snap | Redirect URL |

Snap channel list accepts friendly names (`bca`, `danamon`, `qris`,
`card`, `mandiri`, `alfamidi`, …) and Snap codes (`bca_va`,
`danamon_va`, `other_va`, `other_qris`, `credit_card`, `echannel`,
`gopay`, `ovo`, `dana`, `shopeepay`, `alfamart`, `indomaret`,
`akulaku`, `kredivo`, `bank_transfer`, `cstore`). Unknown codes are an
error, never passed through.

Notes:

- **DANA and VA Danamon/BSI/SeaBank/Saqu/other go through Snap** — that
  is automatic; you pass the same method/channel and get a Snap redirect
  instruction instead of a VA number. (The alternative BI-SNAP Core API
  is not used by this plugin.)
- Card numbers never touch the plugin: tokenise in a frontend (Midtrans
  JS / your web page) and pass only the `token_id`.
- Akulaku needs item/customer details — the plugin always sends them
  from the description/reference/customer arguments.
- Midtrans expiry scheduling is only reliable for expiries of
  15 minutes or more; shorter QR lifetimes rely on the plugin timer plus
  status checks.

## Webhook

- Path: `webhook_path_midtrans`, default `/qris/midtrans`.
- Verification: `signature_key` must equal
  `SHA512(order_id + status_code + gross_amount + server_key)`
  (string concatenation, `gross_amount` exactly as sent, e.g.
  `"10000.00"`), compared constant-time. Bad signature → HTTP 401, no
  state change.
- Success requires `status_code = "200"`, `fraud_status = "accept"` and
  `transaction_status = settlement` (or `capture` for cards).
- Details and reverse proxy: [Webhooks](Webhooks.md).

## Proof status (honest)

- **QRIS: live-proven in sandbox, 24 Dec 2026** — charge from Pawn on a
  real SA-MP server, simulator payment, `settlement`, `OnQRISPaid`
  exactly once via polling, live cancel. The `airpay shopee` acquirer
  was not live-tested.
- All other methods (VA, Mandiri Bill, e-wallets, retail, PayLater, card
  token, Snap): **mock/host-proven** (fixtures + mock gateway, part of
  the 134/134 host tests), not yet live against the sandbox.
- **Public webhook delivery not yet live-tested**; webhook handling is
  mock-proven and live detection so far used polling.
- Refund: mock-proven; live refund/expire not yet tested. Refund windows
  vary by acquirer/issuer (roughly 7 days off-us, longer on-us); some
  issuers do not support partial refunds; refunds return only to the
  original funding source.

Full ledger: [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md).
