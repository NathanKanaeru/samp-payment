# Provider: PayPal

PayPal is covered through **Orders API v2**: the plugin creates an order,
the player approves it on PayPal's hosted page (balance, cards, Pay
Later, Venmo in the US), and the plugin **auto-captures** once the order
is approved. Generic [Payment API](Payment-API.md) only
(`PAY_PROVIDER_PAYPAL` + `PAY_METHOD_PAYPAL`); amounts are minor units of
a PayPal-supported currency (USD, EUR, …).

## Dashboard setup

1. Go to **developer.paypal.com → Apps & Credentials**. Sandbox and Live
   are separate environments with separate apps/credentials.
2. Create a REST app; copy its **Client ID** and **Secret** into
   `paypal_client_id` / `paypal_client_secret`.
3. On the same app, add a **webhook subscription** pointing at your
   public webhook URL, default path `/payment/paypal`
   (`webhook_path_paypal`), e.g. `https://pay.example.com/payment/paypal`,
   subscribed to checkout-order / payment-capture events. Copy the
   **Webhook ID** into `paypal_webhook_id` — it is required to verify
   webhook signatures.
4. Set `paypal_production=0` for sandbox credentials, `1` for live.

Config keys: [Configuration](Configuration.md#paypal).

## Merchant activation

- Sandbox works immediately with a sandbox business account and sandbox
  buyer accounts for testing.
- Live use needs a verified PayPal business account in a supported
  country, with the app switched to Live credentials. Pay Later / Venmo
  availability depends on the buyer and merchant country and is decided
  by PayPal on the approval page — the plugin does not control it.
- Currency support follows PayPal's supported-currency list; an
  unsupported currency fails cleanly at create time.

## Method and channel

| Method | Channel | Instruction |
|---|---|---|
| `PAY_METHOD_PAYPAL` | `""` | Redirect URL (PayPal approve link, also in `checkout_url`) |

```pawn
// USD 5.00 = 500 minor units
new invoiceid = PAY_CreatePayment(playerid, 500, "USD",
    PAY_PROVIDER_PAYPAL, PAY_METHOD_PAYPAL, "",
    reference, "Donasi VIP", 900, playerName);
```

Flow details:

- OAuth access tokens are fetched and cached by the plugin; you only
  configure client id/secret.
- After the player approves, polling (or a webhook) detects `APPROVED`
  and the plugin captures automatically — there is no separate capture
  native to call. `OnPaymentPaid()` fires once the capture completes.
- Cancel is local: an unpaid order simply lapses at PayPal.
- Refund goes through `PAY_RefundPayment()` against the capture
  (`amount_minor = 0` = full).

## Webhook

- Path: `webhook_path_paypal`, default `/payment/paypal`.
- Verification: the plugin posts the transmission headers, webhook id
  and the **raw body** back to PayPal's `verify-webhook-signature`
  endpoint; only a `SUCCESS` verification is trusted. This is why
  `paypal_webhook_id` must be the ID of the subscription on the same app
  that sends the events, and why your reverse proxy must forward the
  body unmodified.
- Details and reverse proxy: [Webhooks](Webhooks.md).

## Proof status (honest)

- **Live-proven end-to-end in sandbox, 24 Dec 2026**: OAuth + USD 1.00
  order created from Pawn on a real server, approve link issued, buyer
  approval, polling (5 s) detected `APPROVED` → auto-capture →
  `OnPaymentPaid` exactly once; refund of the capture completed
  (`COMPLETED`, cross-checked against the PayPal API).
- **Public webhook delivery not yet live-tested**; webhook verification
  is mock-proven and live detection used polling.
- Live (production) mode has not been run; it uses the same code path
  with live credentials.

Full ledger: [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md).
