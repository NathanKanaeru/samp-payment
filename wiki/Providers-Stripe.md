# Provider: Stripe

Stripe is covered through **Checkout Sessions** (hosted page): the
plugin creates a session, the player pays on Stripe's page with **every
method active on your Stripe account** (cards, Apple Pay, Google Pay,
Link, and local methods by country), and the plugin confirms via webhook
or polling. Generic [Payment API](Payment-API.md) only
(`PAY_PROVIDER_STRIPE` + `PAY_METHOD_HOSTED_CHECKOUT`); amounts are minor
units of a Stripe-supported currency.

> **Indonesia note:** Stripe merchant accounts in Indonesia are
> **invite-only**. If you cannot open an Indonesian Stripe account, use
> [Midtrans](Providers-Midtrans.md) / [Xendit](Providers-Xendit.md) for
> IDR methods, or a Stripe account in a supported country for
> international players.

## Dashboard setup

1. Open **dashboard.stripe.com → Developers → API keys**. Copy the
   **Secret key** into `stripe_secret_key` (`sk_test_…` in test mode,
   `sk_live_…` live). Test/live is decided by the key.
2. **Developers → Webhooks**: add an endpoint at your public webhook
   URL, default path `/payment/stripe` (`webhook_path_stripe`), e.g.
   `https://pay.example.com/payment/stripe`, subscribed to Checkout
   session / payment-intent / charge-refund events. Copy the endpoint's
   **signing secret** (`whsec_…`) into `stripe_webhook_secret`.
3. **Settings → Payments**: activate the payment methods you want
   Checkout to offer. By default the plugin lets Stripe offer all of
   them; set `stripe_payment_method_types` to a comma list
   (e.g. `card,link,grabpay`) to restrict.
4. Set `checkout_success_url` / `checkout_cancel_url` to your own pages
   (see [Configuration](Configuration.md)).

Config keys: [Configuration](Configuration.md#stripe).

## Merchant activation

- Test mode works immediately with test keys and Stripe's test cards.
- Live mode needs an activated Stripe account (business verification,
  payout bank account) in a supported country — **invite-only for
  Indonesia** (see above).
- Individual local methods may need separate activation in
  Settings → Payments; inactive methods simply do not appear on the
  Checkout page.

## Method and channel

| Method | Channel | Instruction |
|---|---|---|
| `PAY_METHOD_HOSTED_CHECKOUT` | `""` | Redirect URL (Checkout session URL, also in `checkout_url`) |

```pawn
// USD 5.00 = 500 minor units
new invoiceid = PAY_CreatePayment(playerid, 500, "USD",
    PAY_PROVIDER_STRIPE, PAY_METHOD_HOSTED_CHECKOUT, "",
    reference, "Donasi VIP", 1800, playerName);
```

Flow details:

- The player pays on Stripe's hosted page; card data never touches the
  plugin or your server.
- Confirmation arrives via webhook, or via polling the session status —
  both paths are idempotent and amount-bound.
- Cancel expires the Checkout session.
- Refund goes through `PAY_RefundPayment()` against the payment intent
  (`amount_minor = 0` = full).

## Webhook

- Path: `webhook_path_stripe`, default `/payment/stripe`.
- Verification: `Stripe-Signature` header, HMAC-SHA256 of
  `"<timestamp>.<raw body>"` with `stripe_webhook_secret`, 300 s
  timestamp tolerance (replay protection). Bad signature → HTTP 401, no
  state change. Your reverse proxy must forward the body unmodified.
- Details and reverse proxy: [Webhooks](Webhooks.md).

## Proof status (honest)

- **Live-proven end-to-end in sandbox/test mode, 24 Dec 2026**:
  Checkout Session USD 1.00 created from Pawn on a real server, test
  card paid, polling (5 s) detected paid → `OnPaymentPaid` exactly once
  (session `complete`/`paid`, payment intent `succeeded`); plugin refund
  then succeeded — after a bug found live (payment intent not stored
  from the polling path) was fixed and retested.
- **Public webhook delivery not yet live-tested**; signature
  verification (including replay and bad-signature rejection) is
  mock/host-proven, and live detection used polling.
- Live mode has not been run; same code path with `sk_live_…`.

Full ledger: [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md).
