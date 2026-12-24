# Configuration

Copy [../payment.cfg.example](../payment.cfg.example) to `payment.cfg`
next to `server.cfg` / `config.json` and fill in your own keys. The
legacy [../qris.cfg.example](../qris.cfg.example) → `qris.cfg` contains
only the Midtrans/Xendit/webhook subset; both files are read
(`payment.cfg` first, `qris.cfg` overrides), so prefer **one** file —
`payment.cfg` — with everything in it.

Format: one `key=value` per line. Lines starting with `#` or `;` are
comments. Boolean keys accept `1/true/yes/on` and `0/false/no/off`.

> **Never commit the real config.** It holds server/secret keys. Keep it
> out of git and screenshots; rotate immediately if a key leaks.

## Environment variables

Every key can also be set from the environment, which **overrides** the
config file. The variable name is `QRIS_` + the upper-cased key (e.g.
`midtrans_server_key` → `QRIS_MIDTRANS_SERVER_KEY`); a `PAY_` mirror is
also honoured (`PAY_MIDTRANS_SERVER_KEY`). `QRIS_*` wins over `PAY_*`.
Empty environment values are ignored. This is the recommended way to
inject keys on hosts where the config file would end up in a repo or
image layer.

## General

| Key | Default | Meaning |
|---|---|---|
| `provider` | `midtrans` | Default provider for `QRIS_PROVIDER_DEFAULT` / `PAY_PROVIDER_DEFAULT`: `midtrans`, `xendit`, `paypal`, `stripe` or `nowpayments`. Per-invoice provider arguments override it. |
| `poll_interval_seconds` | `15` | Polling fallback interval: how often the plugin asks the provider for the status of pending invoices when no webhook arrives. Minimum enforced: 5. |
| `default_expiry_seconds` | `900` | Default invoice lifetime (15 minutes) when `expiry_seconds = 0` is passed to the create native. |
| `checkout_success_url` | `https://example.com/payment/success` | Your static page the player lands on after paying a hosted checkout (Snap / Stripe / Xendit invoice / e-wallet redirect). Replace the example URL — the placeholder is never sent to Midtrans, but other providers use it as-is. |
| `checkout_cancel_url` | `https://example.com/payment/cancel` | Same, for cancelled/failed hosted checkouts. |

## Midtrans

See [Providers-Midtrans](Providers-Midtrans.md) for dashboard setup.

| Key | Default | Meaning |
|---|---|---|
| `midtrans_server_key` | *(empty)* | Server Key from the Midtrans dashboard (Settings → Access Keys). Sandbox keys start with `SB-Mid-server-`, production with `Mid-server-`. |
| `midtrans_production` | `0` | `0` = sandbox (fake money), `1` = production (real money). Must match the key type. |
| `midtrans_acquirer` | `gopay` | QRIS acquirer requested from Midtrans: `gopay` or `airpay shopee` (note the space). A per-payment channel can override it in the generic API. |

## Xendit

See [Providers-Xendit](Providers-Xendit.md).

| Key | Default | Meaning |
|---|---|---|
| `xendit_secret_key` | *(empty)* | Secret API Key (dashboard → Settings → Developers → API Keys). Test vs live is decided by the key, not the host. |
| `xendit_callback_token` | *(empty)* | Callback Verification Token (Settings → Developers → Webhooks). Used to verify the `x-callback-token` header on incoming webhooks. Keep it secret — it is the only proof of origin. |

## PayPal

See [Providers-PayPal](Providers-PayPal.md).

| Key | Default | Meaning |
|---|---|---|
| `paypal_client_id` | *(empty)* | REST app Client ID (developer.paypal.com → Apps & Credentials; Sandbox and Live are separate apps). |
| `paypal_client_secret` | *(empty)* | REST app Secret for the same app. |
| `paypal_webhook_id` | *(empty)* | Webhook ID from the webhook subscription on the same app. Required to verify webhook signatures. |
| `paypal_production` | `0` | `0` = sandbox, `1` = live. Must match the app the credentials came from. |

## Stripe

See [Providers-Stripe](Providers-Stripe.md).

| Key | Default | Meaning |
|---|---|---|
| `stripe_secret_key` | *(empty)* | Secret key (dashboard.stripe.com → Developers → API keys): `sk_test_…` for test mode, `sk_live_…` for live. |
| `stripe_webhook_secret` | *(empty)* | Signing secret of the webhook endpoint (`whsec_…`). Required to verify `Stripe-Signature`. |
| `stripe_payment_method_types` | *(empty)* | Empty = every method active on the Stripe account. Comma list to restrict, e.g. `card,link,grabpay`. |

## NOWPayments

See [Providers-NOWPayments](Providers-NOWPayments.md).

| Key | Default | Meaning |
|---|---|---|
| `nowpayments_api_key` | *(empty)* | API key from the NOWPayments dashboard. |
| `nowpayments_ipn_secret` | *(empty)* | IPN secret used to verify the `x-nowpayments-sig` HMAC-SHA512 on IPN callbacks. |

## Webhook server

See [Webhooks](Webhooks.md) for reverse-proxy setup and verification
details.

| Key | Default | Meaning |
|---|---|---|
| `webhook_bind` | `127.0.0.1` | Local bind address of the plugin's webhook HTTP server. Keep `127.0.0.1` behind a reverse proxy; do not bind `0.0.0.0` without additional protection. |
| `webhook_port` | `7780` | Local webhook port. Must not clash with another service, and must not be open to the internet directly when using a proxy. |
| `webhook_path_midtrans` | `/qris/midtrans` | Path registered as the Midtrans Payment Notification URL, e.g. `https://pay.example.com/qris/midtrans`. |
| `webhook_path_xendit` | `/qris/xendit` | Path registered as the Xendit webhook URL. |
| `webhook_path_paypal` | `/payment/paypal` | Path registered on the PayPal app's webhook subscription. |
| `webhook_path_stripe` | `/payment/stripe` | Path registered as the Stripe webhook endpoint. |
| `webhook_path_nowpayments` | `/payment/nowpayments` | IPN callback path given to NOWPayments. |

Only the configured paths are accepted; anything else is rejected.

## Advanced keys (not in the example files)

These exist for testing/overrides and normally stay unset:

| Key | Meaning |
|---|---|
| `midtrans_base_url`, `xendit_base_url`, `paypal_base_url`, `stripe_base_url`, `nowpayments_base_url` | Override the provider API base URL (used by the mock-gateway tests). Leave empty in production. |
| `order_prefix` | Prefix for plugin-generated provider order ids. |

They follow the same environment rule (`QRIS_MIDTRANS_BASE_URL`, …).

## Minimal examples

Midtrans QRIS only (sandbox):

```ini
provider=midtrans
midtrans_server_key=SB-Mid-server-xxxxxxxxxxxxxxxx
midtrans_production=0
midtrans_acquirer=gopay
webhook_bind=127.0.0.1
webhook_port=7780
webhook_path_midtrans=/qris/midtrans
poll_interval_seconds=15
default_expiry_seconds=900
```

All providers: start from
[../payment.cfg.example](../payment.cfg.example) and fill every section
you use. A provider with an empty key simply reports not-ready
(`QRIS_IsReady` / `PAY_IsReady` return 0) — you do not need keys for
providers you don't offer.
