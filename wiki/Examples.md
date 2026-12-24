# Examples

Two complete, commented example scripts ship in
[../examples/](../examples/donasi-qris.pwn). Both parse commands manually
(no zcmd/sscanf needed), grant VIP **only** in the paid callback, and
are meant to be adapted — replace the example VIP variables with your
account database, keyed by account/reference rather than `playerid`.

Before running either: install the plugin and includes
([Installation](Installation.md)) and fill in at least one provider's
keys ([Configuration](Configuration.md)). Compile with the include path
pointing at the repo includes, e.g.:

```bash
pawncc donasi-qris.pwn -i../pawno/include
```

## `donasi-qris.pwn` — QRIS donation filterscript

[../examples/donasi-qris.pwn](../examples/donasi-qris.pwn) — the legacy
[QRIS API](QRIS-API.md) end to end, with the in-game
[QR textdraw](QR-TextDraw.md).

Commands:

| Command | What it does |
|---|---|
| `/donasi [nominal]` | Create a QRIS invoice (Rp1.500–Rp10.000.000, 15-minute expiry), show the QR panel on screen with amount title + countdown, and send the QR image URL in chat as fallback. |
| `/cekdonasi` | `QRIS_CheckStatus()` on the pending invoice and report the last known status. |
| `/batalkandonasi` | `QRIS_CancelInvoice()`, hide the QR panel, forget the invoice. |

What to study in it:

- **One pending invoice per player**, with an invoice → player/amount
  mapping, so double donations and duplicate notifications are handled.
- **Input validation** against `QRIS_MIN_AMOUNT` / `QRIS_MAX_AMOUNT`
  with friendly messages, and `QRIS_IsReady()` checks before offering
  payment (also logged at filterscript init).
- **Unique reference** per invoice (`donasi_<playerid>_<time>`; use your
  account id in a real server).
- **`OnQRISCreated()`** shows the textdraw panel and branches on its
  return value: shown (`> 0`), queued (`QRIS_TD_QUEUED`, -1 — the URL
  fallback is offered immediately), pool error (`QRIS_TD_ERR_POOL`, -2)
  or other failure (`0`) — the last two fall back to the chat URL.
- **`OnQRISPaid()`** is the only place VIP is granted, guarded against
  duplicate notification by the mapping, and logs instead of granting
  when the player already disconnected.
- `OnQRIExpired()` / `OnQRISFailed()` / `OnQRISStatusChange()` clean up
  state and log transitions; the optional textdraw callbacks
  (`OnQRISQRTextDrawShown`, `…QueueExpired`, `…PoolError`) message the
  player about queue/pool outcomes.
- Disconnect handling forgets the pending mapping so a late payment
  cannot reward a different player who reuses the `playerid`.
- A commented-out block shows how to enable the optional
  samp-textdraw-streamer mode (define + include order).

Note the chat caveat it documents: SA-MP/open.mp chat truncates at
144 characters, so long QR URLs belong in a dialog or Discord.

## `donasi-multi-metode.pwn` — all-methods donation gamemode

[../examples/donasi-multi-metode.pwn](../examples/donasi-multi-metode.pwn)
— the generic [Payment API](Payment-API.md) across providers, as a
minimal gamemode.

Commands:

| Command | Payment created |
|---|---|
| `/donasi [nominal]` | QRIS via Midtrans (IDR) + in-game QR textdraw |
| `/donasi va bca 50000` | Virtual Account BCA via Midtrans |
| `/donasi ewallet ovo 50000` | OVO via Xendit (needs the player's phone number) |
| `/donasi retail indomaret 50000` | Indomaret payment code via Midtrans |
| `/donasi snap 50000` | Midtrans Snap hosted (all active methods) |
| `/donasi paypal 5` | PayPal USD 5.00 (approve link) |
| `/donasi stripe 5` | Stripe Checkout USD 5.00 (all account methods) |
| `/donasi crypto btc 5` | NOWPayments BTC priced at USD 5.00 |

What to study in it:

- **Minor units**: IDR amounts pass through whole; USD amounts are
  multiplied by 100 (`amount * 100`) before `PAY_CreatePayment()`.
- **Channel strings** per method (`bca`, `ovo`, `indomaret`, `btc`) —
  full lists on the provider pages:
  [Midtrans](Providers-Midtrans.md), [Xendit](Providers-Xendit.md),
  [PayPal](Providers-PayPal.md), [Stripe](Providers-Stripe.md),
  [NOWPayments](Providers-NOWPayments.md).
- **`OnPaymentCreated()` switches on `instruction_type`** and messages
  the player accordingly: QR textdraw for `PAY_INSTR_QR_STRING`
  (with `QRIS_TD_ERR_POOL` fallback message), VA number + bank label,
  retail code + store label, Mandiri bill key, crypto address + ticker,
  and the checkout/redirect URL for everything else.
- **`OnPaymentPaid()`** is the only place VIP is granted;
  `OnPaymentExpired()` / `OnPaymentFailed()` just inform the player.
- Customer name is passed through (some channels require it); the OVO
  branch shows where `customer_phone` goes — replace the placeholder
  number with the player's real number collected by your server.

Both examples assume sandbox/test keys while you experiment; see the
honest proof status per provider on [Home](Home.md) before going live.
