# QR TextDraw (in-game QR code)

`qris_textdraw.inc` draws an invoice's QR code directly on the player's
screen as textdraws, so the player scans it with a banking/e-wallet app
on a second device instead of opening a link. It is an optional
companion to [qris.inc](../pawno/include/qris.inc) and works for invoices
from both the [QRIS API](QRIS-API.md) and QRIS payments created through
the [Payment API](Payment-API.md).

![QRIS QR code rendered in-game as textdraws](../docs/assets/qr-ingame.png)

*Verified in a real mobile client, 24 Dec 2026: 1920×1080 screenshot
decodes with ZXing to the exact 245-char payload, 0/2401 module centres
wrong. PC client rendering and a physical camera scan of the screen have
not been tested yet.*

## Usage

```pawn
#include <open.mp>          // or <a_samp>
#include <qris>
#include <qris_textdraw>    // must come AFTER qris.inc

// e.g. inside OnQRISCreated(), once the invoice is payable:
QRIS_ShowQRTextDraw(playerid, invoiceid, 320.0, 224.0, 280.0, 900);

// hide it again (also happens automatically, see below):
QRIS_HideQRTextDraw(playerid);
```

The panel auto-hides when the invoice is paid, expires or fails, when
the optional countdown runs out, and when the player disconnects. Those
callbacks are hooked with the ALS pattern, so your own implementations
are still called as usual — just include this file with the other
includes at the top, before defining them.

## Functions

| Function | Description |
|---|---|
| `QRIS_ShowQRTextDraw(playerid, invoiceid, Float:x = 320.0, Float:y = 224.0, Float:size = 280.0, expiry_seconds = 0)` | Show an invoice's QR. `(x, y)` is the centre of the white panel on the 640×448 canvas; `size` is the panel width in canvas units (height = `size × 1.244`, plus title above and hint/countdown below — leave room). The default 280 was verified scannable from a 1920×1080 phone screenshot; do not go much smaller. `expiry_seconds > 0` shows an `mm:ss` countdown and auto-hides at zero — pass the same expiry given at creation. Title shows `QRIS Rp<amount>`. Showing a QR while one is up replaces it. |
| `QRIS_ShowTextQRTextDraw(playerid, const text[], Float:x = 320.0, Float:y = 224.0, Float:size = 280.0)` | Same rendering for arbitrary text (a URL, a code, your own static QRIS payload), without title/countdown. |
| `QRIS_HideQRTextDraw(playerid)` | Destroy the player's panel, stop the countdown, cancel their queued request, promote the next in queue. Safe to call repeatedly. Returns 1 if a QR was shown or queued, else 0. |
| `QRIS_GetQRTextDrawState(playerid)` | 0 = nothing, 1 = panel on screen, 2 = waiting in queue. |
| `QRIS_GetActiveQRTextDraws()` / `QRIS_GetQueuedQRTextDraws()` | Server-wide counts of shown / queued panels. |

Optional callbacks your gamemode may define (called if present):

```pawn
forward OnQRISQRTextDrawShown(playerid, invoiceid, draws);
forward OnQRISQRTextDrawQueueExpired(playerid, invoiceid);
forward OnQRISQRTextDrawPoolError(playerid, invoiceid);
```

## How it renders, and what it costs

The plugin exposes the QR module matrix row by row
(`QRIS_GetQRSize` / `QRIS_GetQRRow`, EC level L, smallest fitting
version). Every horizontal run of black modules is one **global**
textdraw with a black box over a white sprite panel, shown only to the
paying player. A typical Midtrans payload (245 chars, QR version 8,
49 modules) needs **~664 textdraws**. QR versions above 11 (more than
61 modules per side) are refused.

Global textdraws are necessary because a QR needs far more than the
256 player-textdraw limit — but the global pool is **2048 server-wide,
shared with your gamemode's own textdraws**. So the include limits QR
*sessions* instead of trying to outsmart the pool.

## Session limit, FIFO queue, pool error

Define the limit **before** including the file:

```pawn
#define QRIS_TD_MAX_ACTIVE 2   // default 1, clamped to 1-3
#include <qris_textdraw>
```

- At most `QRIS_TD_MAX_ACTIVE` panels (default **1**, settable **1–3**)
  are on screen at the same time, server-wide. One panel is ~664
  textdraws, so 1 leaves the rest of the 2048 pool to your gamemode;
  raise it only if you know your gamemode's own global textdraw usage
  leaves room (3 panels ≈ 1992).
- While sessions are full, further show calls join a **FIFO queue**
  (one entry per player) and return `QRIS_TD_QUEUED` (**-1**). The
  panel appears automatically when an active session ends (paid /
  expired / failed / hidden / disconnect), firing
  `OnQRISQRTextDrawShown`. Queue entries expire with their invoice
  (plain-text QRs after `QRIS_TD_QUEUE_MAX_WAIT`, default 900 s),
  firing `OnQRISQRTextDrawQueueExpired`. The player is told in chat
  that they are queued.
- If the global pool still cannot fit a panel (your gamemode uses most
  of the 2048 itself), the partial panel is destroyed, the player gets
  a clear chat error, `OnQRISQRTextDrawPoolError` fires, and the call
  returns `QRIS_TD_ERR_POOL` (**-2**) so the gamemode can send the QR
  image URL as fallback. Nothing is leaked and gamemode textdraws are
  never touched.
- Return `> 0` = panel shown, value = textdraws created. Return `0` =
  invalid request (no QR yet, QR too large, player not connected, or
  **NPC** — NPCs are refused: they cannot scan a QR, and rendering
  ~664 textdraws to an NPC client was measured to stall the server).

Always send the QR image URL (`qr_url`) as a fallback as well — queued
players can pay immediately through the link instead of waiting. The
bundled example does exactly this; see [Examples](Examples.md).

Customisable messages (define before including):
`QRIS_TD_POOL_ERROR_MSG`, `QRIS_TD_QUEUED_MSG`,
`QRIS_TD_QUEUE_EXPIRED_MSG`. Geometry calibration constants
(`QRIS_TD_QUIET_MODULES`, `QRIS_TD_PITCH_Y_RATIO`, …) are documented
`#define`s at the top of
[qris_textdraw.inc](../pawno/include/qris_textdraw.inc); the pitch ratio
compensates the 640×448 canvas being stretched to 16:9, so on 4:3
screens modules render taller than wide.

## Optional: samp-textdraw-streamer mode

With the nexquery samp-textdraw-streamer plugin loaded next to `qris`,
panels can be built from dynamic textdraws:

```pawn
#include <open.mp>          // or <a_samp>
#include <qris>
#define QRIS_USE_TEXTDRAW_STREAMER
#include <textdraw-streamer>   // BEFORE qris_textdraw
#include <qris_textdraw>
```

Load both plugins (`plugins qris textdraw-streamer` in `server.cfg`, or
both names in open.mp `pawn.legacy_plugins`). Without the define nothing
changes and no extra dependency exists.

What the streamer does and does not bypass (measured live, 24 Dec 2026):

- Dynamic textdraws are stored by the streamer and only materialise as
  real textdraws while shown, so **creating** panels is no longer
  pool-bound (6,640 dynamic textdraws = 10 panels created, 0 failed).
- But a panel actually **on screen** still occupies ~664 real global
  textdraws while visible, so the simultaneous-panel limit does **not**
  move: the real pool measured exactly 2048, i.e. 3 panels (1992) fit
  and a 4th fails. That is why the session limit applies in both modes.
- In streamer mode the include verifies after showing that every
  rectangle really materialised; if the real pool ran out mid-panel it
  destroys the partial panel, messages the player, and returns
  `QRIS_TD_ERR_POOL` — same contract as plain mode.

Keep the QR image URL fallback either way. Troubleshooting:
[FAQ](FAQ.md).
