# Webhooks

Providers confirm payments by POSTing to a public HTTPS URL. The plugin
runs a small embedded HTTP server (default `127.0.0.1:7780`) that only
accepts the configured paths; you terminate TLS in a reverse proxy and
forward the webhook paths to it.

> **Proof status:** webhook handling (verification, idempotency, amount
> binding) is mock-proven for every provider, but public webhook
> delivery has **not yet been live-tested** for any provider — live
> sandbox runs so far detected payment through the polling fallback
> below. Test your endpoint in sandbox before production.

## Paths

Configured in [Configuration](Configuration.md#webhook-server); register
the full public URL in each provider dashboard.

| Provider | Config key | Default path | Register as |
|---|---|---|---|
| Midtrans | `webhook_path_midtrans` | `/qris/midtrans` | Payment Notification URL |
| Xendit | `webhook_path_xendit` | `/qris/xendit` | Webhook URL (per test/live mode) |
| PayPal | `webhook_path_paypal` | `/payment/paypal` | Webhook subscription URL on the REST app |
| Stripe | `webhook_path_stripe` | `/payment/stripe` | Webhook endpoint URL |
| NOWPayments | `webhook_path_nowpayments` | `/payment/nowpayments` | IPN callback URL |

Example public URLs: `https://pay.example.com/qris/midtrans`,
`https://pay.example.com/payment/stripe`, …

## Verification per provider

Verification runs **before** any state change; a failed verification is
rejected (HTTP 401 where applicable) and changes nothing. Comparisons
are constant-time. Amount binding and idempotency then apply on top:
the provider-reported amount must match the invoice exactly, and the
paid callback fires once even if the same webhook arrives twice or out
of order.

| Provider | Verification |
|---|---|
| Midtrans | `signature_key` = `SHA512(order_id + status_code + gross_amount + server_key)`, string concatenation with `gross_amount` exactly as sent (e.g. `"10000.00"`). Paid requires `status_code = "200"`, `fraud_status = "accept"`, `transaction_status = settlement` (or `capture` for cards). |
| Xendit | `x-callback-token` header equals `xendit_callback_token`. No body HMAC — the token is the only proof of origin, so HTTPS + token secrecy are essential. |
| PayPal | Transmission headers + `paypal_webhook_id` + **raw body** are posted back to PayPal's `verify-webhook-signature` endpoint; only `SUCCESS` is trusted. |
| Stripe | `Stripe-Signature` header: HMAC-SHA256 of `"<timestamp>.<raw body>"` with `stripe_webhook_secret` (`whsec_…`), 300 s tolerance against replays. |
| NOWPayments | `x-nowpayments-sig` header: HMAC-SHA512 with `nowpayments_ipn_secret` over the JSON body **re-serialised with keys sorted alphabetically (recursively)** — the raw body is not signed as-is. |

Because PayPal and Stripe sign the raw body, your reverse proxy must
forward request bodies **unmodified** (a plain `proxy_pass` /
`reverse_proxy` does).

## Reverse proxy

Keep the plugin bound to `127.0.0.1` (`webhook_bind`) and firewalled
from the internet — only the proxy should reach `webhook_port`
(default 7780). Do not bind `0.0.0.0` or open the plugin port directly
without additional protection.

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

Caddy obtains and renews the TLS certificate automatically.

If you changed the webhook paths in the config, forward those paths
instead. Only forward the webhook paths — nothing else on the plugin
port is meant to be public.

## Polling fallback

Webhooks can be lost (proxy down, URL misconfigured, provider retry
exhausted). The plugin therefore also **polls** each pending invoice's
provider status endpoint every `poll_interval_seconds` (default 15,
minimum 5) until the invoice reaches a final state. This is not a
second-class path: the live Midtrans/PayPal/Stripe sandbox proofs on
24 Dec 2026 all detected payment through polling, with the paid
callback firing exactly once.

- Without any public webhook URL the plugin still works, just with
  confirmation latency up to the poll interval.
- `QRIS_CheckStatus()` / `PAY_CheckStatus()` trigger the same check on
  demand (e.g. a `/cekdonasi` command).
- Webhook + polling races are safe: whichever confirms first wins, the
  other is absorbed by idempotency.

## Troubleshooting

Webhook never arrives: check the dashboard URL (exact path, HTTPS,
correct test/live mode), proxy access logs, that the plugin port is
listening (`webhook_bind:webhook_port`), and that the path in the
dashboard matches the config key. More in [FAQ](FAQ.md).
