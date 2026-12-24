# samp-payment — Wiki

**samp-payment** (formerly **samp-qris**, release **v0.1.0**) is a SA-MP / open.mp
server plugin that lets players pay with all common payment methods —
Indonesian QRIS, virtual accounts, e-wallets and retail outlets, plus
international PayPal, Stripe Checkout and crypto — through one Pawn API.

Create a payment from Pawn, show the player the structured instruction
(QR code, VA number, retail payment code, redirect/checkout URL, Mandiri
bill key, crypto address), and grant the purchased item when the paid
callback fires **exactly once**. Card numbers never touch the plugin —
only frontend card tokens and hosted checkout pages.

The legacy `QRIS_` API (`qris.inc`, `qris_textdraw.inc`, `qris.cfg`,
`qris.so` / `qris.dll` binary names) keeps working unchanged; the generic
multi-provider API is `PAY_` in `payment.inc` with `payment.cfg`.

![QRIS QR code rendered in-game as textdraws](../docs/assets/qr-ingame.png)

*In-game QR textdraw, verified in a real mobile client (1920×1080
screenshot, ZXing decodes to the exact payload). See [QR TextDraw](QR-TextDraw.md).*

## Provider × method matrix

| Provider | Methods | Currencies | Webhook verification | Page |
|---|---|---|---|---|
| **Midtrans** Core API + Snap | QRIS, VA (BCA/BNI/BRI/Permata/CIMB + Danamon/BSI/SeaBank/Saqu/other via Snap), Mandiri Bill, GoPay, ShopeePay, OVO, DANA (via Snap), retail Indomaret/Alfamart group, Akulaku, Kredivo, card via frontend `token_id`, Snap hosted (all active methods) | IDR | SHA512 `signature_key` | [Providers-Midtrans](Providers-Midtrans.md) |
| **Xendit** Payments API v3 | QRIS, VA 13 banks (no Danamon), e-wallet OVO/DANA/LinkAja/ShopeePay/AstraPay/JeniusPay/GoPay, retail Alfamart/Indomaret, card token, PayLater Akulaku/Kredivo, direct debit, hosted invoice | IDR (+ account currencies for cards/invoice) | `x-callback-token` header | [Providers-Xendit](Providers-Xendit.md) |
| **PayPal** Orders v2 | PayPal balance, cards, Pay Later, Venmo (US) via approve link; auto-capture on approval | PayPal-supported (USD, EUR, …) | `verify-webhook-signature` postback, raw body | [Providers-PayPal](Providers-PayPal.md) |
| **Stripe** Checkout hosted | Every method active on the Stripe account (cards, Apple/Google Pay, Link, local methods by country) | Stripe-supported | `Stripe-Signature` HMAC-SHA256, 300 s tolerance | [Providers-Stripe](Providers-Stripe.md) |
| **NOWPayments** | Crypto — 100+ tickers passed as `channel` (BTC, ETH, USDT, …) | Fiat price, crypto payment | IPN HMAC-SHA512 over sorted JSON | [Providers-NOWPayments](Providers-NOWPayments.md) |

Amounts in the generic API are **minor units**: IDR/JPY/KRW are whole
(`10000` = Rp10.000), USD/EUR use cents (`1050` = $10.50). See
[Payment API](Payment-API.md). Channels must be activated on the merchant
account first; an inactive channel returns a clear gateway error, never a
fake success.

## Honest proof status (v0.1.0)

Labels are deliberately conservative — a status only rises with test
evidence. Full ledger: [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md).

| Area | Status |
|---|---|
| Midtrans QRIS sandbox | **Live-proven end-to-end, 24 Dec 2026**: charge created from Pawn on a real SA-MP server, paid via the Midtrans QRIS simulator, `settlement`, `OnQRISPaid` fired exactly once (detected via polling), live cancel proven. |
| PayPal sandbox | **Live-proven end-to-end, 24 Dec 2026**: OAuth + USD 1.00 order created from Pawn, buyer approval, polling detected `APPROVED` → auto-capture → `OnPaymentPaid` exactly once, refund `COMPLETED` verified against the PayPal API. |
| Stripe sandbox | **Live-proven end-to-end, 24 Dec 2026**: Checkout Session USD 1.00 created from Pawn, test card paid, polling detected paid → `OnPaymentPaid` exactly once, plugin refund succeeded after a live-found fix. |
| Xendit, NOWPayments | **Mock-proven only** (fixtures + mock gateway). No live sandbox run yet — waiting on sandbox/test keys. |
| Public webhooks | **Mock-proven for every provider; not yet live-tested** against a public HTTPS endpoint for any provider. Live payment detection so far went through the polling fallback. |
| Host tests | **134/134 passing** (unit fixture parsing, signature verification, status machine, idempotency, mock-gateway integration). |
| Windows (`qris.dll`) | Builds (Win32, CI); **not yet live-tested** on a Windows server. |
| QR textdraw | Live-proven on a real mobile client; PC client and physical-camera scan not yet tested. |

## Start here

1. [Installation](Installation.md) — plugin binary, includes, SA-MP vs open.mp.
2. [Configuration](Configuration.md) — every `payment.cfg` / `qris.cfg` key and environment variable.
3. [QRIS API](QRIS-API.md) — the legacy QRIS-only API (16 natives, 5 forwards).
4. [Payment API](Payment-API.md) — the generic multi-provider API (18 natives, 5 forwards).
5. [QR TextDraw](QR-TextDraw.md) — draw the QR on the player's screen.
6. [Webhooks](Webhooks.md) — paths, signature verification, reverse proxy, polling fallback.
7. [Examples](Examples.md) — the two bundled donation scripts.
8. [FAQ / Troubleshooting](FAQ.md).

## Core guarantees

- **Idempotent**: duplicate webhooks, out-of-order notifications and
  webhook/polling races never grant a payment twice.
- **Amount binding**: an invoice becomes `PAID` only when the
  provider-reported amount matches the invoice amount exactly.
- **Verified webhooks**: every provider's signature/token is checked
  before any state changes; a failed verification changes nothing.
- **Polling fallback**: if a webhook never arrives, the plugin polls the
  provider status endpoint until the invoice reaches a final state.
- **Explicit status machine**: `PENDING` is the only non-final state;
  `PAID`, `EXPIRED`, `CANCELLED`, `FAILED`, `REFUNDED` are terminal.

Grant rewards **only** in the paid callback, idempotently, keyed by
account/reference — never because an invoice was created or a player
claims they paid.

## More documentation

- [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md) — per-feature proof ledger.
- [../docs/PANDUAN-ID.md](../docs/PANDUAN-ID.md) — step-by-step guide in Bahasa Indonesia.
- [../docs/PROVIDER-RESEARCH.md](../docs/PROVIDER-RESEARCH.md) — research notes from the official Midtrans/Xendit docs.
- [../pawno/include/qris.inc](../pawno/include/qris.inc),
  [../pawno/include/payment.inc](../pawno/include/payment.inc),
  [../pawno/include/qris_textdraw.inc](../pawno/include/qris_textdraw.inc) — the authoritative Pawn signatures.
