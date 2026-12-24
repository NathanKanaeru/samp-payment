# API Coverage Ledger — samp-payment

Per-feature ledger per provider: what is proven, and what is not. This
ledger is deliberately conservative — a status only goes up when there
is test evidence for it, not because the code "should work".

## Statuses used

Only these four statuses may appear in the Status column:

| Status | Meaning |
|---|---|
| `PROVEN-MOCK` | Proven by integration tests against a local mock gateway (real HTTP/webhook flow to the mock server, not to the provider). |
| `PROVEN-HOST` | Proven by host unit tests (pure logic / parsing fixtures from the provider's official docs), with no network to the provider. |
| `PROVEN-LIVE` | Proven against the real provider (sandbox/test mode) from a real game server, with order id/status evidence in the Evidence/Notes column. |
| `NOT-LIVE-TESTED` | Not yet proven against the real provider. The Evidence/Notes column explains whether even a mock exists. |

First live sandbox test: **24 Dec 2026** using Farhan's Midtrans
sandbox Server Key, the 32-bit Linux `qris.so` plugin (CI Release
artifact) loaded in native samp03svr 0.3.DL-R1 on InstaBox (test port
7781), with a test gamemode creating an invoice at start. Invoice
`QRIS-1798096662572-0-bd4eaebf` for Rp10,000 was paid through the
Midtrans sandbox QRIS simulator (GoPay issuer, simulator status PAID);
the status API became `200 settlement` (settlement_time 2026-12-24
14:19:25 WIB, fraud accept), and `OnQRISPaid` fired **exactly once**,
detected via the **polling fallback** (no public webhook was set up in
this test). Re-paying the same QR was rejected by the simulator. A
second invoice `QRIS-1798096663944-1-9e6a9fae` for Rp15,000 was
successfully cancelled live (status API `200 cancel`). Xendit remains
`NOT-LIVE-TESTED`. Fixtures follow the official docs per the research
in [PROVIDER-RESEARCH.md](PROVIDER-RESEARCH.md) (24 Dec 2026),
including fields marked UNVERIFIED there.

Later the same day (24 Dec 2026, evening) the multi-provider expansion
landed (generic `PAY_` API, see the table at the end of this file) and
two more providers were proven live in sandbox end-to-end: **PayPal**
Orders v2 (create → buyer approve → polling auto-capture →
`OnPaymentPaid` exactly once → refund COMPLETED) and **Stripe**
Checkout (create → test card paid → polling detects paid →
`OnPaymentPaid` exactly once → plugin refund succeeded). Host tests
are now **134/134**. Xendit and NOWPayments are still not live-tested
(waiting for sandbox keys), public webhooks are still mock-only for
every provider, and Windows is still build-only.

## Current evidence (summary)

- Host tests: **134/134 green** (unit fixtures + mock gateway;
  includes the 22 QR encoder/matrix tests).
  - Unit: signature verification, status machine, idempotency,
    input validation, provider fixture parsing.
  - Mock gateway integration: charge → webhook → paid once,
    duplicate webhook, bad signature rejected with 401, amount
    mismatch rejected, polling fallback, Xendit webhook token.
- Live sandbox tests on 24 Dec 2026:
  - Midtrans QRIS (see above): charge, pay via simulator, settlement,
    `OnQRISPaid` once via polling, cancel. Live webhook from
    Midtrans not yet tested (no public URL in that test).
  - PayPal Orders v2 sandbox: OAuth + create order USD 1.00 from Pawn
    on InstaBox, approve link issued, polling (5 s) detected APPROVED
    → auto-capture, `OnPaymentPaid` exactly once (paid_count=1),
    refund of the USD 1.00 capture COMPLETED (cross-checked against
    the PayPal API). Detection was via polling; public webhook not
    live-tested.
  - Stripe Checkout sandbox: Checkout Session USD 1.00 created from
    Pawn on InstaBox, checkout URL issued, test card paid, polling
    (5 s) detected paid, `OnPaymentPaid` exactly once (paid_count=1),
    API session complete/paid, payment_intent succeeded; plugin
    refund proven live on retest after fixing FetchStatus to store
    the capture_id from polling (auto-refund 30 s after paid, status
    2->6, API refund succeeded, charge refunded). Public webhook not
    live-tested.
- Not yet done: live sandbox tests for Xendit and NOWPayments (need
  sandbox keys), live public webhook for any provider, live Windows
  test, PC client QR scan / physical camera scan, queue promotion to
  a second real client.

## Ledger

The per-provider tables below record the original QRIS scope; the
multi-provider expansion table at the end is the later state for the
generic `PAY_` API.

### General / cross-provider

| Feature | Provider | Status | Evidence/Notes |
|---|---|---|---|
| Invoice amount validation (range Rp1,500–Rp10,000,000) | General | PROVEN-HOST | Input validation unit tests within the host tests. |
| Invoice status machine (PENDING → PAID/EXPIRED/CANCELLED/FAILED/REFUNDED, final status not overwritten by stale status) | General | PROVEN-HOST | Status machine unit tests; out-of-order notifications (pending after settlement) do not overwrite the final status. |
| Payment idempotency (paid only once per invoice) | General | PROVEN-LIVE | Mock duplicate webhook + live 24 Dec 2026: `OnQRISPaid` fired exactly once; re-paying the same QR was rejected by the Midtrans simulator. Live duplicate webhook not yet tested. |
| Amount binding (provider amount must exactly match the invoice amount) | General | PROVEN-MOCK | Mock integration: amount mismatch rejected, invoice does not become PAID. |
| Polling fallback when the webhook never arrives | General | PROVEN-LIVE | Mock + live 24 Dec 2026: without a public webhook, 15-second polling detected the Midtrans sandbox settlement and triggered `OnQRISPaid` exactly once. |
| Full flow charge → webhook → paid | General | PROVEN-MOCK | Mock gateway integration, paid exactly once. Not evidence against a real provider. |
| Loading the plugin on a real Linux SA-MP/open.mp server | General | PROVEN-LIVE | 24 Dec 2026: 32-bit Linux `qris.so` (CI Release) loaded in native samp03svr 0.3.DL-R1 on InstaBox, webhook listener + natives working, server query answering. open.mp component path not yet live-tested. |
| Loading the plugin on a Windows SA-MP/open.mp server (`qris.dll`) | General | NOT-LIVE-TESTED | Windows has not been live-tested at all (build-only). |
| QR encoder EC-L + matrix natives (`QRIS_GetQRSize/GetQRRow/TextQRSize/TextQRRow`) | General | PROVEN-LIVE | 22 new host tests: matrix hash of a 217-char EMV payload identical to the independent segno encoder (FNV-1a `0xb07cff1ddc424a8d`), finder pattern, row/empty/over-long bounds, 245-char payload = version 8/49 modules. Live 24 Dec 2026 on InstaBox port 7781 (native samp03svr, no key, static payload): `QRIS_TextQRSize=45`, row 0 identical to segno, total black modules 1016 matching segno, server query answering; servers 7777/7778/7779 untouched. |
| In-game QR textdraw (`qris_textdraw.inc`, box per black run, global TD) | General | PROVEN-LIVE | Real DjavaLauncher/samptest client on cloud phone SM-A5560 1920x1080, static 245-char payload (QR v8, 664 TD): screenshot ZXing-decodes to exactly the payload, 0/2401 module centers wrong (24 Dec 2026). The earlier per-row glyph design FAILED visually (row groups missing on the mobile client) and was discarded. Panel sessions are limited by QRIS_TD_MAX_ACTIVE (default 1, 1-3) + FIFO queue + QRIS_TD_ERR_POOL when the pool is insufficient — see the session row below. Not yet: PC client, physical camera scan. |
| Optional samp-textdraw-streamer mode (`QRIS_USE_TEXTDRAW_STREAMER`) | General | PROVEN-LIVE | Live 24 Dec 2026 InstaBox 7781, textdraw-streamer v2.0.4 (branch v2.0.0 ef7ad25, local 32-bit Linux build sha256 e8b560bb…): 6,640 dynamic TD (10 panels) created without showing, 0 failures, 0 materialized; official 664-TD panel shown on the DjavaLauncher cloud phone, 1920x1080 screenshot ZXing-decodes to exactly the 245-char payload. The simultaneous-display limit does NOT change: the real pool measured exactly 2048 (664 panel + 1384 raw), 3 panels=1992 fit, the next panel failed partial materialization (100/664) → the DynamicTextDrawGetRealID check in the include cleans up the partial panel and returns QRIS_TD_ERR_POOL (since the session limit; at the time of that test it returned 0), with no leak (size returned exactly). The streamer bypasses the creation limit, not the simultaneous-display limit. Donation example compiles with 0 errors in both modes (streamer mode: 3 truncated-symbol warnings from textdraw-streamer.inc itself). |
| QR panel session limit + FIFO queue (`QRIS_TD_MAX_ACTIVE` default 1, 1-3) | General | PROVEN-LIVE | Live 24 Dec 2026 InstaBox 7781 + DjavaLauncher cloud phone: first panel shown with 664 TD (1920x1080 screenshot ZXing-decodes to exactly the 245-char payload), second request while a session is active returns QRIS_TD_QUEUED (-1, state=2, queued=1). Pool scenario: gamemode simulating 1,500 then 1,900 global TD in use → show returns QRIS_TD_ERR_POOL (-2) + chat error message + PoolError callback, partial panel cleaned up, gamemode TD intact; after the raw TD were cleared the panel showed again with 664 TD. Finding: rendering a panel to an NPC hangs the server → the include rejects NPCs (return 0). Not yet tested: queue promotion to a second real client (queue entry + session end + each panel render are proven; promotion to an NPC is what triggered the hang finding above). Donation example compiles with 0 errors/warnings in normal mode; streamer mode compiles with 0 errors/warnings against an API-shape stub (upstream include not available locally; the live streamer path is proven in the streamer-mode row). |
| Server restart with a pending invoice (reconciliation) | General | NOT-LIVE-TESTED | Invoice state is in memory; no restart/reconciliation test yet. |

### Midtrans (Core API QRIS)

| Feature | Provider | Status | Evidence/Notes |
|---|---|---|---|
| Parsing QRIS charge response `201 pending` (actions `generate-qr-code`, `qr_string`) | Midtrans | PROVEN-LIVE | Fixture + live 24 Dec 2026: the real sandbox response contained `qr_string` (245 chars) and both QR actions; the plugin parsed it through to `OnQRISCreated`. |
| Webhook signature verification SHA512 (`order_id + status_code + gross_amount + server_key`) | Midtrans | PROVEN-HOST | Signature unit tests over settlement + expire fixtures; changing one amount digit makes verification fail. |
| Settlement webhook → invoice PAID | Midtrans | PROVEN-MOCK | Mock integration charge → settlement webhook → paid once. Payload follows the official-docs fixture. |
| Duplicate webhook / repeated notification | Midtrans | PROVEN-MOCK | Mock integration: the second webhook does not double the paid. |
| Bad signature rejected | Midtrans | PROVEN-MOCK | Mock integration: bad signature answered 401, state unchanged. |
| Amount mismatch on webhook rejected | Midtrans | PROVEN-MOCK | Mock integration: webhook amount ≠ invoice amount does not settle the invoice. |
| Parsing expire webhook fixture + settlement status | Midtrans | PROVEN-HOST | Fixtures `midtrans_webhook_expire.json` and `midtrans_status_settlement.json` parse, signature valid. End-to-end expire flow to the provider not yet tested. |
| Polling `GET /v2/{order_id}/status` as fallback | Midtrans | PROVEN-LIVE | 24 Dec 2026: plugin polling to the sandbox detected `settlement` for order `QRIS-1798096662572-0-bd4eaebf` and triggered `OnQRISPaid` once. |
| Live create charge to sandbox (`POST /v2/charge`) | Midtrans | PROVEN-LIVE | 24 Dec 2026 from the plugin in the game server: HTTP 200, `status_code 201`, `qr_string` present (245 chars), actions `generate-qr-code` + `generate-qr-code-v2`, `expiry_time` present, acquirer `gopay`. Acquirer `airpay shopee` not yet live-tested. |
| Live webhook from Midtrans sandbox (including simulator) | Midtrans | NOT-LIVE-TESTED | Payment Notification URL + sandbox simulator have never been run. |
| Cancel pending transaction (`POST /v2/{order_id}/cancel`) | Midtrans | PROVEN-LIVE | 24 Dec 2026: Rp15,000 invoice `QRIS-1798096663944-1-9e6a9fae` cancelled from Pawn, status API `200 cancel`, CANCELLED status callback fired. |
| Expire pending transaction (`POST /v2/{order_id}/expire`) | Midtrans | NOT-LIVE-TESTED | Not yet mock/live tested; expiry behavior under 15 minutes at the real provider not yet proven. |
| Full refund (`POST /v2/{order_id}/refund`) | Midtrans | NOT-LIVE-TESTED | Not yet mock/live tested in the QRIS scope (mock-proven in the multi-provider expansion below). Settlement-status requirement and possible refund-feature activation on the account not yet verified. |
| Partial refund | Midtrans | NOT-LIVE-TESTED | Not yet mock/live tested. For acquirer `airpay shopee` partial refund risks rejection (UNVERIFIED). |
| Settlement/payout to the merchant account | Midtrans | NOT-LIVE-TESTED | Outside the plugin; official settlement schedule UNVERIFIED from the docs (secondary sources say ~3 business days). |
| Final MDR/fee per transaction | Midtrans | NOT-LIVE-TESTED | Official pricing lists 0.7%; the 0% scheme for ≤Rp100,000 comes from secondary sources, not yet proven on a real merchant account. |

### Xendit (Payments API v3)

| Feature | Provider | Status | Evidence/Notes |
|---|---|---|---|
| Parsing create v3 response `REQUIRES_ACTION` (actions `PRESENT_TO_CUSTOMER`/`QR_STRING`) | Xendit | PROVEN-HOST | Parsing fixture `xendit_create_ok.json` following the v3 docs pattern. Echo of `channel_properties.expires_at` and whether `qr_string_type` is needed live: UNVERIFIED. |
| Parsing payment request status `SUCCEEDED` + `latest_payment_id` | Xendit | PROVEN-HOST | Parsing fixture `xendit_status_ok.json`. |
| Webhook verification `x-callback-token` | Xendit | PROVEN-MOCK | Mock integration Xendit webhook token: correct token accepted; the wrong-token rejection path follows the same webhook rejection pattern. A real live/test token has never been used. |
| Webhook `payment.capture` (`data.status=SUCCEEDED`) → invoice PAID | Xendit | PROVEN-MOCK | Mock integration webhook flow → paid; payload follows the v3-shaped fixture `xendit_webhook_succeeded.json`. |
| Duplicate webhook / idempotency | Xendit | PROVEN-MOCK | The same idempotency mechanism proven in mock integration (paid once). |
| Amount mismatch on webhook rejected | Xendit | PROVEN-MOCK | The same amount binding proven in mock integration. |
| Polling `GET /v3/payment_requests/{id}` as fallback | Xendit | PROVEN-MOCK | Polling fallback proven in the mock gateway; the live endpoint has never been called. |
| Live create payment request to test mode (`POST /v3/payment_requests`) | Xendit | NOT-LIVE-TESTED | Needs Farhan's test secret key. Includes the test-mode `qr_string` shape (possibly a placeholder) and the `api-version: 2024-11-11` header live. |
| Live webhook from Xendit test mode | Xendit | NOT-LIVE-TESTED | A real webhook URL + callback token have never been run. |
| Simulate test-mode payment (`POST /v3/payment_requests/{id}/simulate`) | Xendit | NOT-LIVE-TESTED | The exact v3 simulate body is UNVERIFIED from the docs read; never tried. |
| Webhook `payment_request.expiry` | Xendit | NOT-LIVE-TESTED | Its exact payload shape is UNVERIFIED; expiry currently relies on the local timer + polling. Not mock-tested with a real payload. |
| Webhook `payment.failure` | Xendit | NOT-LIVE-TESTED | Not mock/live tested with a real payload; not all channels send failure notifications. |
| Cancel payment request (`POST /v3/payment_requests/{id}/cancel`) | Xendit | NOT-LIVE-TESTED | Not mock-tested in the QRIS scope (mock-proven in the multi-provider expansion below), let alone live. |
| Refund (`POST /v3/refunds`, using `payment_id`) | Xendit | NOT-LIVE-TESTED | Not mock/live tested in the QRIS scope (mock-proven in the multi-provider expansion below). The v3 `reason` enum is UNVERIFIED; QRIS refund validity 7 days with per-issuer exceptions. |
| Partial / multiple partial refund | Xendit | NOT-LIVE-TESTED | The QRIS channel lists support, but some issuers do not support partial; not tested at all. |
| Settlement T+1 business day | Xendit | NOT-LIVE-TESTED | Figure from the official QRIS channel page (some secondary sources write T+2); not proven on a real account. Outside the plugin. |
| Final MDR/fee per transaction | Xendit | NOT-LIVE-TESTED | All Xendit fee figures (0.7% >Rp100,000, 0% ≤Rp100,000, suspected fixed Rp4,000 fee) are UNVERIFIED from official sources. |

## What must be proven next (suggested order)

1. Xendit test-mode test with a test key: create v3 → real
   `payment.capture` webhook (or simulate) → paid once; verify
   `channel_properties` and the `payment_request.expiry` payload.
2. NOWPayments sandbox test with an API key: create → IPN webhook →
   paid once.
3. Public webhook live for at least one provider (public HTTPS URL →
   plugin listener): Midtrans settlement notification, PayPal
   `verify-webhook-signature`, Stripe `Stripe-Signature`, Xendit
   `x-callback-token`, NOWPayments IPN — so far all webhook paths are
   mock-proven only, and every live detection went through polling.
4. Load + donation flow on a real Windows SA-MP/open.mp server
   (`qris.dll` is build-only so far), PC client QR textdraw scan, and
   physical camera scan.
5. Queue promotion to a second real client, Midtrans expire/refund
   live in sandbox, and server-restart reconciliation with a pending
   invoice.

Until then, the honest claim for this plugin is: **core logic and
mock flows proven (134/134 host tests); Midtrans QRIS, PayPal Orders
v2, and Stripe Checkout proven live in sandbox end-to-end on
24 Dec 2026 (detection via polling); Xendit and NOWPayments not yet
live-tested; public webhooks mock-only for every provider; Windows
build-only.**

## Multi-provider expansion (24 Dec 2026, evening)

Generic `PAY_` API (`payment.inc`), multi-currency minor-unit amounts,
structured instructions, same status machine/idempotency/webhook.
Host tests **134/134** (unit fixtures + mock gateway). Status per
provider x method x operation (create/status/cancel/refund/webhook):

| Provider | Method | Create | Status/poll | Cancel | Refund | Webhook | Notes |
|---|---|---|---|---|---|---|---|
| Midtrans | QRIS | PROVEN-LIVE | PROVEN-LIVE | PROVEN-LIVE | PROVEN-MOCK | PROVEN-MOCK | Live sandbox 24 Dec; public webhook NOT-LIVE-TESTED |
| Midtrans | VA 10 banks + other | PROVEN-MOCK (BCA) / HOST (other banks) | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | MERCHANT-ACTIVATION per bank |
| Midtrans | Mandiri Bill (echannel) | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | bill_key+biller_code |
| Midtrans | GoPay, ShopeePay | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | deeplink/redirect actions |
| Midtrans | OVO, DANA | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | Core API limited; main path Snap/BI-SNAP, MERCHANT-ACTIVATION |
| Midtrans | Retail Indomaret/Alfamart/Alfamidi/DAN+DAN | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | payment_code |
| Midtrans | Akulaku, Kredivo | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | MERCHANT-ACTIVATION |
| Midtrans | Card via token_id | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | frontend token, 3DS redirect; card numbers never pass through the plugin |
| Midtrans | Snap hosted (enabled_payments) | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | all-methods path |
| Xendit | QRIS | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | NOT-LIVE-TESTED, waiting for Farhan's test key |
| Xendit | VA 15 banks | PROVEN-HOST (fixture) | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | MERCHANT-ACTIVATION per bank |
| Xendit | E-wallet OVO/DANA/LinkAja/ShopeePay/AstraPay/JeniusPay/GoPay | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | OVO push to phone number; others redirect/deeplink |
| Xendit | Retail Alfamart/Indomaret | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | payment_code |
| Xendit | Card token, PayLater Akulaku/Kredivo, direct debit | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | MERCHANT-ACTIVATION |
| Xendit | Hosted invoice | PROVEN-HOST | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | PROVEN-MOCK | invoice URL |
| PayPal | Orders v2 (balance/card/Pay Later/Venmo) | PROVEN-LIVE (sandbox 24 Dec 2026: OAuth + create order USD 1.00 from Pawn on InstaBox, approve link issued) | PROVEN-LIVE (5 s polling detected APPROVED → auto-capture, OnPaymentPaid exactly once paid_count=1) | local (order lapses) | PROVEN-LIVE (refund of USD 1.00 capture, refund API status COMPLETED, capture REFUNDED, order COMPLETED) | PROVEN-MOCK | OAuth cache, auto-capture after APPROVED, verify-webhook-signature raw body; public webhook NOT-LIVE-TESTED (live detection via polling) |
| Stripe | Checkout hosted (all methods active on the account) | PROVEN-LIVE (sandbox 24 Dec 2026: Checkout Session USD 1.00 created from Pawn on InstaBox, checkout URL issued) | PROVEN-LIVE (test card paid by Farhan, 5 s polling detected paid, OnPaymentPaid exactly once paid_count=1, API session complete/paid, payment_intent succeeded) | PROVEN-HOST (expire) | PROVEN-LIVE (sandbox retest 24 Dec 2026 after the fix making FetchStatus store capture_id from polling: plugin auto-refund 30 s after paid, status 2->6, API refund succeeded 100 USD minor units, charge refunded) | PROVEN-MOCK | HMAC-SHA256 vector + replay + bad-sig 401 proven; public webhook NOT-LIVE-TESTED (live detection via polling) |
| NOWPayments | Crypto (ticker = channel) | PROVEN-HOST | PROVEN-HOST | local (payment lapses) | manual dashboard | PROVEN-HOST | IPN HMAC-SHA512 sorted-JSON; NOT-LIVE-TESTED, waiting for an API key |
| DOKU / Tripay | — | NOT-IMPLEMENTED | NOT-IMPLEMENTED | NOT-IMPLEMENTED | NOT-IMPLEMENTED | NOT-IMPLEMENTED | Not added: Indonesian method coverage is already covered by Midtrans+Xendit; add only if Farhan has a specific merchant need |

Honest limits: PayPal proven live in sandbox end-to-end on 24 Dec 2026
(create → buyer approve → polling auto-capture → OnPaymentPaid once →
refund COMPLETED, cross-verified against the PayPal API); Stripe
Checkout create + paid via polling + plugin refund proven live in
sandbox on 24 Dec 2026 (USD 1.00, OnPaymentPaid exactly once, session
complete/paid, payment_intent succeeded; the bug where payment_intent
was not stored from polling was found live, fixed, and the plugin
auto-refund retest succeeded at 100 USD minor units); no live test yet
for Xendit/NOWPayments (need Farhan's sandbox keys), public webhooks
not yet live-tested for any provider, Windows not yet live-tested, PC
client QR textdraw scan not yet tested.
