# FAQ / Troubleshooting

## The QR panel does not appear / "textdraw server penuh"

The in-game QR needs ~664 global textdraws from the shared 2048 pool.
By design only `QRIS_TD_MAX_ACTIVE` panels (default 1, max 3) show at
once; other players queue FIFO and get the panel automatically, or use
the QR image URL fallback immediately. If the show call returns
`QRIS_TD_ERR_POOL` (-2), your gamemode's own global textdraws leave too
little of the pool free — audit your gamemode's global textdraw usage,
keep `QRIS_TD_MAX_ACTIVE` at 1, and always send the `qr_url` fallback.
The optional textdraw-streamer mode does **not** raise the
simultaneously-visible limit. Full explanation: [QR TextDraw](QR-TextDraw.md).

Also check: the panel only shows after `OnQRISCreated()` succeeds (the
QR must exist), QR versions above 11 are refused, and NPCs are refused
on purpose.

## Payment succeeded at the provider but the player got nothing

1. **Webhook not arriving** — see below. The polling fallback should
   still confirm within `poll_interval_seconds` (default 15 s); if it
   does not, check the server log for provider errors and that the
   plugin can reach the provider API (outbound HTTPS).
2. **Player disconnected** — callbacks carry the original `playerid`;
   if they left, your script must persist the reward by
   account/reference. The [examples](Examples.md) show the pattern.
3. **Amount mismatch** — an invoice only becomes PAID when the
   provider-reported amount matches exactly. A player paying a
   different amount (e.g. editing the amount in their banking app where
   allowed) will not complete the invoice; reconcile from the provider
   dashboard by order id.
4. **Wrong environment** — sandbox keys never see production payments
   and vice versa (see key question below).

## Webhook never arrives

- Dashboard URL must be public **HTTPS**, with the exact path from your
  config (`webhook_path_*`, defaults in [Webhooks](Webhooks.md)), set in
  the correct **test/live mode** of the dashboard.
- Check your reverse proxy access log: is the provider POSTing at all?
  Is it forwarded to `webhook_bind:webhook_port` (default
  `127.0.0.1:7780`) with the body unmodified?
- Is the plugin listening? Check the server log at startup and that no
  other service took port 7780.
- Verification failures are rejected without state change: Midtrans
  signature (wrong server key / sandbox-vs-production mismatch), Xendit
  `x-callback-token` (token from the other mode), Stripe signing secret
  (each endpoint has its own `whsec_…`), PayPal webhook id (must belong
  to the app sending the events), NOWPayments IPN secret.
- Remember public webhook delivery is mock-proven but not yet
  live-tested for any provider; polling covers you meanwhile. Test in
  sandbox and watch both proxy and server logs.

## "Channel not activated" / create fails for one method

Channels must be activated on the merchant account, per method/bank/
wallet: Midtrans production Core API itself needs an activation
request, and each method must be enabled; Xendit channels are enabled
under Dashboard → Configuration → Payment Methods, some after review
(e.g. BCA VA, cards, direct debit, PayLater); Stripe methods under
Settings → Payments; NOWPayments coins need payout wallets configured.
The plugin surfaces the gateway error — it is an account setting, not a
plugin bug. Also verify the channel string is one the provider
supports (e.g. **Xendit has no Danamon VA**; Midtrans DANA and VA
Danamon/BSI/SeaBank/Saqu route through Snap automatically). Lists:
[Midtrans](Providers-Midtrans.md), [Xendit](Providers-Xendit.md),
[PayPal](Providers-PayPal.md), [Stripe](Providers-Stripe.md),
[NOWPayments](Providers-NOWPayments.md).

## Sandbox vs production keys

| Provider | Sandbox/test | Production/live |
|---|---|---|
| Midtrans | `SB-Mid-server-…`, `midtrans_production=0` | `Mid-server-…`, `midtrans_production=1` |
| Xendit | Test-mode secret key + test callback token/URL | Live secret key + live token/URL (same host; the key decides) |
| PayPal | Sandbox app credentials, `paypal_production=0` | Live app credentials, `paypal_production=1` |
| Stripe | `sk_test_…` + test endpoint `whsec_…` | `sk_live_…` + live endpoint `whsec_…` |
| NOWPayments | No separate sandbox in this integration — test with small real amounts | Same API key |

Mixing them (production flag with sandbox key, live webhook URL with
test token, …) is the most common cause of "created but never paid".
Start in sandbox, prove the full flow including your webhook endpoint,
then swap **all** of key + flag + webhook registration together.

## Refund failed / partial refund rejected

Refunds are ultimately decided by the **issuer** (the player's bank/
e-wallet), not just the gateway:

- The invoice must be fully paid/settled first; pending invoices are
  cancelled, not refunded.
- Windows are short: Xendit QRIS refund validity is 7 days with
  per-issuer exceptions; Midtrans windows vary by acquirer/issuer
  (roughly 7 days off-us, longer on-us).
- Some issuers do not support **partial** refunds at all, and some
  reject full refunds within the first 24 hours.
- Refunds return only to the original funding source, and the original
  transaction fee generally does not come back.
- Refund capability may need activation on your merchant account
  (Midtrans/Xendit) — verify with the provider before promising refunds.
- NOWPayments crypto refunds are manual via the dashboard; PayPal and
  Stripe refunds go through `PAY_RefundPayment()` against the
  capture/payment intent.

Verify your account's refund capability in sandbox before advertising
refunds to players.

## Plugin does not load on Linux

Almost always the 32-bit OpenSSL: the plugin links `libssl`/`libcrypto`
dynamically and needs the **i386** build (`libssl3:i386` on current
Debian/Ubuntu), even on a 64-bit host. See
[Installation](Installation.md#runtime-dependencies). Also confirm the
binary is in `plugins/`, named `qris.so`, and listed in `server.cfg` /
open.mp `pawn.legacy_plugins`.

## `QRIS_IsReady()` / `PAY_IsReady()` returns 0

The provider's key is empty or the config file was not found. The config
(`payment.cfg`, or legacy `qris.cfg`) sits next to `server.cfg` /
`config.json`; environment variables (`QRIS_…` / `PAY_…`) override it.
Check for typos in key names against [Configuration](Configuration.md)
and remember a provider you do not use may legitimately be not-ready.

## Invoice state after a server restart

Invoice state is in-memory, one plugin instance per server process. If
the server restarts with pending invoices, reconcile from the provider
dashboard (order ids are in your logs/callbacks) and grant manually if
a payment settled during the downtime.

## How much do I actually receive? (fees/settlement)

The plugin confirms payment immediately; fees and payout timing are
between you and the provider. QRIS MDR is commonly 0.7% per transaction
(with regulatory 0% tiers for small amounts that have changed over
time — check your merchant contract/dashboard, do not hardcode fee
assumptions). Settlement is not instant cash (e.g. Xendit's QRIS channel
lists T+1 working day). Price donations with your real dashboard fees
in mind, especially small ones.

## Where is the proof for all this?

[Home](Home.md) summarises it; [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md)
is the full per-feature ledger with honest labels (live / mock / host /
not-yet-tested).
