/*
 * qris_textdraw.inc - render a QRIS QR code as in-game textdraws
 * ===============================================================
 *
 * Optional companion to qris.inc: draws the QR code of an invoice
 * directly on the player's screen with textdraws, so the player can
 * scan it with a banking / e-wallet app without opening a link.
 *
 * Usage:
 *
 *   #include <open.mp>          // or <a_samp>
 *   #include <qris>
 *   #include <qris_textdraw>    // must come AFTER qris.inc
 *
 *   // e.g. inside OnQRISCreated(), once the invoice is payable:
 *   QRIS_ShowQRTextDraw(playerid, invoiceid, 320.0, 224.0, 280.0, 900);
 *
 *   // hide it again (also happens automatically, see below):
 *   QRIS_HideQRTextDraw(playerid);
 *
 * The QR is hidden automatically when the invoice is paid, expires or
 * fails (OnQRISPaid / OnQRIExpired / OnQRISFailed), when the optional
 * countdown runs out, and when the player disconnects. Those callbacks
 * are hooked with the ALS pattern, so your own implementations are
 * still called as usual - just include this file before defining them
 * (the normal place, with the other includes at the top).
 *
 * How it renders (verified in a real client, 2026-12-24)
 * -------------------------------------------------------
 * The plugin exposes the QR module matrix row by row
 * (QRIS_GetQRSize / QRIS_GetQRRow, or QRIS_TextQRSize /
 * QRIS_TextQRRow for arbitrary text). Each row string uses 'I' for a
 * black module and ' ' for a white one, without quiet zone.
 *
 * Every horizontal run of black modules is one GLOBAL textdraw with
 * a black box (TextDrawUseBox) over a white sprite panel, shown only
 * to the paying player. A Midtrans-sized payload (245 chars, QR
 * version 8, 49 modules) needs about 630 runs; the screenshot of
 * this rendering in DjavaLauncher/samptest on a real phone
 * (1920x1080) decodes with ZXing to the exact payload, with every
 * module centre sampling correctly. (Merging runs vertically into
 * taller rectangles was tried and rejected: box height does not
 * scale linearly with LetterSizeY, which corrupted 53 modules.)
 *
 * Why not glyph rows / player textdraws: the first design drew each
 * QR row as font-2 'I' glyphs in player textdraws. Simulated renders
 * decoded fine, but in the real mobile client whole groups of rows
 * silently never rendered (also for a small 25-module QR, one copy,
 * staggered creation), so that design was scrapped. Box textdraws do
 * not go through the font glyph path and render completely.
 *
 * Cost / limits: rectangles are global textdraws because a QR needs
 * far more than the 256 player-textdraw limit, and the global pool
 * is 2048 server-wide - shared with your gamemode's own textdraws.
 * So this include limits QR *sessions* instead of trying to outsmart
 * the pool: at most QRIS_TD_MAX_ACTIVE panels (default 1, settable
 * 1-3 before including this file) are on screen at the same time.
 * While a session is active, further QRIS_ShowQRTextDraw() calls
 * join a FIFO queue (one entry per player) and return
 * QRIS_TD_QUEUED (-1); the panel appears automatically when the
 * active session ends (paid / expired / failed / hidden /
 * disconnect). Queue entries expire with their invoice.
 *
 * If the global pool still cannot fit a panel (your gamemode uses
 * most of the 2048 itself), the partial panel is destroyed, the
 * player gets a clear chat error, and the call returns
 * QRIS_TD_ERR_POOL (-2) so the gamemode can send the QR image URL
 * as fallback. Nothing is leaked and gamemode textdraws are never
 * touched. QR versions above 11 (n > 61) are refused (return 0).
 *
 * Optional: samp-textdraw-streamer (nexquery) mode
 * ------------------------------------------------
 * Define QRIS_USE_TEXTDRAW_STREAMER and include textdraw-streamer.inc
 * BEFORE this file (it redefines the TextDraw* natives this file
 * calls into its dynamic variants):
 *
 *   #include <open.mp>          // or <a_samp>
 *   #include <qris>
 *   #define QRIS_USE_TEXTDRAW_STREAMER
 *   #include <textdraw-streamer>
 *   #include <qris_textdraw>
 *
 * and load the textdraw-streamer plugin next to qris (server.cfg
 * "plugins qris textdraw-streamer", or both names in open.mp
 * pawn.legacy_plugins). Without the define nothing changes and no
 * extra dependency exists.
 *
 * What the streamer does and does not bypass (measured, see
 * docs/API-COVERAGE.md): dynamic textdraws are stored by the plugin
 * and only materialise as real textdraws while shown to someone, so
 * creating panels is no longer pool-bound - but a panel that is
 * actually on screen still occupies ~660 real global textdraws for
 * as long as it is visible. That is exactly why the session limit
 * above exists in both modes. In streamer mode this file verifies
 * after showing that every rectangle really materialised
 * (DynamicTextDrawGetRealID); if the real pool ran out mid-panel it
 * destroys the partial panel, messages the player, and returns
 * QRIS_TD_ERR_POOL, same contract as the plain mode.
 *
 * All geometry constants below are calibration values for the 640x448
 * textdraw canvas; they are #defines so they can be adjusted if a
 * future client change shifts the metrics.
 */

#if defined _qris_textdraw_included
	#endinput
#endif
#define _qris_textdraw_included

#if !defined _qris_included
	#error qris_textdraw.inc must be included after qris.inc
#endif

#if !defined MAX_PLAYERS
	#error qris_textdraw.inc must be included after open.mp / a_samp
#endif

#if defined QRIS_USE_TEXTDRAW_STREAMER && !defined _INC_textdraw_streamer
	#error QRIS_USE_TEXTDRAW_STREAMER needs textdraw-streamer.inc included before qris_textdraw.inc
#endif

/*
 * Calibration constants
 * ---------------------
 * QRIS_TD_QUIET_MODULES: quiet zone width around the QR, in modules
 *   (the QR spec wants 4). The panel includes the quiet zone.
 * QRIS_TD_MAX_MODULES: largest QR side accepted (version 11 = 61).
 * QRIS_TD_PITCH_Y_RATIO: vertical module pitch as a multiple of the
 *   horizontal pitch. The 640x448 canvas is stretched to 16:9 on
 *   modern screens, so modules need to be taller than wide in canvas
 *   units to appear square (448/640 * 16/9 = 1.244...). Verified on a
 *   1920x1080 phone screenshot: modules come out square.
 * QRIS_TD_BOX_LINE_H: canvas units of box height per text line at
 *   LetterSizeY = 1. A box textdraw's height follows its text lines:
 *   the rectangle text is two lines (" ~n~ "), so the letter size is
 *   rectHeight / (2 * QRIS_TD_BOX_LINE_H). Measured in-client:
 *   4 lines at LetterSizeY 1.0 = ~29 canvas units, i.e. ~7.25/line.
 */
#define QRIS_TD_QUIET_MODULES  4
#define QRIS_TD_MAX_MODULES    61
#define QRIS_TD_PITCH_Y_RATIO  1.244
#define QRIS_TD_BOX_LINE_H     7.25

/*
 * Session limit + queue (define before including this file to change)
 * -------------------------------------------------------------------
 * QRIS_TD_MAX_ACTIVE: QR panels allowed on screen at the same time,
 *   server-wide. Default 1; values outside 1-3 are clamped. One
 *   panel is ~660 global textdraws, so 1 leaves the rest of the
 *   2048 pool to your gamemode; raise it only if you know your
 *   gamemode's own global textdraw usage leaves room.
 * QRIS_TD_QUEUE_MAX_WAIT: seconds a queued plain-text QR (no invoice
 *   expiry) waits before it is dropped. Invoice QRs wait at most
 *   until their invoice expiry.
 * Return codes of QRIS_ShowQRTextDraw / QRIS_ShowTextQRTextDraw:
 *   > 0                 panel shown, value = textdraws created
 *   QRIS_TD_QUEUED (-1) queued behind the active session(s)
 *   QRIS_TD_ERR_POOL(-2) global textdraw pool cannot fit the panel;
 *                       player already got QRIS_TD_POOL_ERROR_MSG,
 *                       send the QR image URL as fallback
 *   0                   invalid request (no QR yet, QR too large,
 *                       player not connected)
 * Optional callbacks your gamemode may define (called if present):
 *   OnQRISQRTextDrawShown(playerid, invoiceid, draws)
 *   OnQRISQRTextDrawQueueExpired(playerid, invoiceid)
 *   OnQRISQRTextDrawPoolError(playerid, invoiceid)
 */
#if !defined QRIS_TD_MAX_ACTIVE
	#define QRIS_TD_MAX_ACTIVE 1
#endif
#if !defined QRIS_TD_QUEUE_MAX_WAIT
	#define QRIS_TD_QUEUE_MAX_WAIT 900
#endif
#define QRIS_TD_QUEUED   (-1)
#define QRIS_TD_ERR_POOL (-2)
#if !defined QRIS_TD_POOL_ERROR_MSG
	#define QRIS_TD_POOL_ERROR_MSG "[QRIS] Panel QR tidak bisa ditampilkan (textdraw server penuh). Pakai link QR cadangan yang dikirim sistem."
#endif
#if !defined QRIS_TD_QUEUED_MSG
	#define QRIS_TD_QUEUED_MSG "[QRIS] Panel QR sedang dipakai pemain lain, kamu masuk antrean. QR tampil otomatis sesudah sesi aktif selesai."
#endif
#if !defined QRIS_TD_QUEUE_EXPIRED_MSG
	#define QRIS_TD_QUEUE_EXPIRED_MSG "[QRIS] Antrean panel QR kedaluwarsa, pakai link QR cadangan yang dikirim sistem."
#endif

/*
 * Worst-case run budget: panel + title + hint + countdown plus runs.
 * A 61-module QR has well under 1000 runs; 1024 caps the per-player
 * state array (the global pool itself is the tighter limit).
 */
#define QRIS_TD_MAX_DRAWS      1024

/* Title (above the panel), hint and countdown (below the panel). */
#define QRIS_TD_TITLE_LETTER_X 0.42
#define QRIS_TD_TITLE_LETTER_Y 1.70
#define QRIS_TD_TITLE_OFFSET_Y 24.0 /* title baseline above panel top */
#define QRIS_TD_HINT_LETTER_X  0.30
#define QRIS_TD_HINT_LETTER_Y  1.20
#define QRIS_TD_HINT_OFFSET_Y  3.0  /* hint below panel bottom */
#define QRIS_TD_COUNT_LETTER_X 0.36
#define QRIS_TD_COUNT_LETTER_Y 1.44
#define QRIS_TD_COUNT_OFFSET_Y 17.0 /* countdown below panel bottom */

#define QRIS_TD_COLOR_PANEL    0xFFFFFFFF
#define QRIS_TD_COLOR_MODULE   0x000000FF
#define QRIS_TD_COLOR_TITLE    0x000000FF /* black, white outline */
#define QRIS_TD_COLOR_TITLE_BG 0xFFFFFFFF
#define QRIS_TD_COLOR_HINT     0xFFFFFFFF /* white, black outline */
#define QRIS_TD_COLOR_HINT_BG  0x000000FF
#define QRIS_TD_COLOR_COUNT    0xFFD740FF
#define QRIS_TD_COLOR_COUNT_BG 0x000000FF

/*
 * open.mp deprecates the American spelling of these two natives
 * (warning 234) while classic SA-MP only has that spelling, so pick
 * per environment to compile warning-free on both.
 */
#if defined _INC_open_mp
	#define QRIS_TD__SetColor           TextDrawColour
	#define QRIS_TD__SetBackgroundColor TextDrawBackgroundColour
	#define QRIS_TD__SetBoxColor        TextDrawBoxColour
#else
	#define QRIS_TD__SetColor           TextDrawColor
	#define QRIS_TD__SetBackgroundColor TextDrawBackgroundColor
	#define QRIS_TD__SetBoxColor        TextDrawBoxColor
#endif

/* Hint shown under an invoice QR. */
#define QRIS_TD_HINT_TEXT      "Scan dengan aplikasi bank/e-wallet"

/*
 * Per-player state. Draws are only valid below E_QRIS_TD_COUNT; a
 * count of 0 means nothing is shown for that player. The draws are
 * global textdraws shown only to this player and destroyed on hide.
 */
enum E_QRIS_TD_STATE
{
	E_QRIS_TD_COUNT,                  /* textdraws currently created */
	E_QRIS_TD_INVOICE,                /* invoice shown, 0 = plain text */
	E_QRIS_TD_SECONDS,                /* countdown seconds left */
	E_QRIS_TD_TIMER,                  /* countdown timer id, 0 = none */
	Text:E_QRIS_TD_COUNTDOWN,         /* countdown textdraw */
	bool:E_QRIS_TD_ACTIVE             /* counts as an active session */
}

static g_QRISTDState[MAX_PLAYERS][E_QRIS_TD_STATE];
static Text:g_QRISTDDraws[MAX_PLAYERS][QRIS_TD_MAX_DRAWS];
static g_QRISTDActivePanels;          /* panels on screen right now */

/*
 * FIFO queue: one entry per player. A queued request stores
 * everything needed to render later; invoice entries expire with
 * the invoice, plain-text entries after QRIS_TD_QUEUE_MAX_WAIT.
 */
enum E_QRIS_TD_QUEUE
{
	bool:E_QRIS_TD_Q_QUEUED,
	E_QRIS_TD_Q_INVOICE,
	E_QRIS_TD_Q_EXPIRY,               /* original expiry seconds */
	E_QRIS_TD_Q_DEADLINE,             /* GetTickCount() deadline */
	E_QRIS_TD_Q_SEQ,                  /* FIFO order */
	Float:E_QRIS_TD_Q_X,
	Float:E_QRIS_TD_Q_Y,
	Float:E_QRIS_TD_Q_SIZE
}

static g_QRISTDQueue[MAX_PLAYERS][E_QRIS_TD_QUEUE];
static g_QRISTDQueueText[MAX_PLAYERS][320];
static g_QRISTDQueueTitle[MAX_PLAYERS][64];
static g_QRISTDQueueHint[MAX_PLAYERS][64];
static g_QRISTDQueueSeq;
static g_QRISTDQueueTimer;            /* 1s queue timer, 0 = none */
static bool:g_QRISTDPromoting;        /* re-entrancy guard */

/* Optional gamemode callbacks (called via CallLocalFunction). */
forward OnQRISQRTextDrawShown(playerid, invoiceid, draws);
forward OnQRISQRTextDrawQueueExpired(playerid, invoiceid);
forward OnQRISQRTextDrawPoolError(playerid, invoiceid);

/* Defined below; declared here for the queue/hide code. */
forward QRIS_TD_Render(playerid, invoiceid, const text[],
	const title[], const hint[], Float:x, Float:y, Float:size,
	expiry_seconds);
forward QRIS_TD_QueueTick();

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

/* Format an amount with '.' thousand separators: 10000 -> "10.000". */
static stock QRIS_TD_FormatAmount(amount, dest[], size = sizeof dest)
{
	new digit[16], count = 0, value = amount;

	if (value <= 0)
	{
		format(dest, size, "0");
		return 1;
	}

	while (value > 0 && count < sizeof digit)
	{
		digit[count++] = '0' + (value % 10);
		value /= 10;
	}

	new pos = 0;
	for (new i = count - 1; i >= 0 && pos < size - 1; i--)
	{
		dest[pos++] = digit[i];
		if (i > 0 && (i % 3) == 0 && pos < size - 1)
		{
			dest[pos++] = '.';
		}
	}
	dest[pos] = '\0';
	return 1;
}

/* "mm:ss" for the countdown textdraw. */
static stock QRIS_TD_FormatCountdown(seconds, dest[], size = sizeof dest)
{
	if (seconds < 0)
	{
		seconds = 0;
	}
	format(dest, size, "%02d:%02d", seconds / 60, seconds % 60);
	return 1;
}

/*
 * Create one global textdraw, register it in the player's state so
 * QRIS_HideQRTextDraw() can destroy it, and show it to the player.
 * Returns INVALID_TEXT_DRAW on failure (nothing registered then).
 * Callers set the draw's properties before/after as needed; the draw
 * is shown here so property setters only need to run before the next
 * frame, which they do (same tick).
 */
static stock Text:QRIS_TD_Create(playerid, Float:x, Float:y, const text[])
{
	if (g_QRISTDState[playerid][E_QRIS_TD_COUNT] >= QRIS_TD_MAX_DRAWS)
	{
		return Text:INVALID_TEXT_DRAW;
	}
	new Text:td = TextDrawCreate(x, y, text);
	if (td != Text:INVALID_TEXT_DRAW)
	{
		g_QRISTDDraws[playerid][g_QRISTDState[playerid][E_QRIS_TD_COUNT]++] = td;
	}
	return td;
}

static stock QRIS_TD_Finish(playerid, Text:td, font, Float:letterX,
	Float:letterY, color, background, outline)
{
	TextDrawFont(td, TEXT_DRAW_FONT:font);
	TextDrawAlignment(td, TEXT_DRAW_ALIGN:1);
	TextDrawLetterSize(td, letterX, letterY);
	QRIS_TD__SetColor(td, color);
	QRIS_TD__SetBackgroundColor(td, background);
	TextDrawSetProportional(td, true);
	TextDrawSetOutline(td, outline);
	TextDrawSetShadow(td, 0);
	TextDrawShowForPlayer(playerid, td);
	return 1;
}

/* ------------------------------------------------------------------ */
/* Session limit + queue helpers                                       */
/* ------------------------------------------------------------------ */

/* QRIS_TD_MAX_ACTIVE clamped to the supported 1-3 range. */
static stock QRIS_TD_MaxActive()
{
	new maxActive = QRIS_TD_MAX_ACTIVE;
	if (maxActive < 1)
	{
		maxActive = 1;
	}
	if (maxActive > 3)
	{
		maxActive = 3;
	}
	return maxActive;
}

static stock QRIS_TD_Notify(playerid, const message[])
{
	if (message[0] != '\0' && IsPlayerConnected(playerid))
	{
		SendClientMessage(playerid, 0xFF5252FF, message);
	}
	return 1;
}

static stock QRIS_TD_ClearQueue(playerid)
{
	new bool:wasQueued = g_QRISTDQueue[playerid][E_QRIS_TD_Q_QUEUED];
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_QUEUED] = false;
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_INVOICE] = 0;
	g_QRISTDQueueText[playerid][0] = '\0';
	return wasQueued;
}

static stock QRIS_TD_QueueCount()
{
	new count = 0;
	for (new i = 0; i < MAX_PLAYERS; i++)
	{
		if (g_QRISTDQueue[i][E_QRIS_TD_Q_QUEUED])
		{
			count++;
		}
	}
	return count;
}

static stock QRIS_TD_EnsureQueueTimer()
{
	if (g_QRISTDQueueTimer == 0 && QRIS_TD_QueueCount() > 0)
	{
		g_QRISTDQueueTimer = SetTimer("QRIS_TD_QueueTick", 1000, true);
	}
	return 1;
}

/*
 * Park a show request in the player's queue slot (replacing any
 * older queued request of theirs, keeping the original FIFO place).
 */
static stock QRIS_TD_Enqueue(playerid, invoiceid, const text[],
	const title[], const hint[], Float:x, Float:y, Float:size,
	expiry_seconds)
{
	if (!g_QRISTDQueue[playerid][E_QRIS_TD_Q_QUEUED])
	{
		g_QRISTDQueue[playerid][E_QRIS_TD_Q_SEQ] = ++g_QRISTDQueueSeq;
	}
	new wait = (expiry_seconds > 0) ? expiry_seconds
		: QRIS_TD_QUEUE_MAX_WAIT;
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_QUEUED] = true;
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_INVOICE] = invoiceid;
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_EXPIRY] = expiry_seconds;
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_DEADLINE] =
		GetTickCount() + (wait * 1000);
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_X] = x;
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_Y] = y;
	g_QRISTDQueue[playerid][E_QRIS_TD_Q_SIZE] = size;
	format(g_QRISTDQueueText[playerid], sizeof g_QRISTDQueueText[], "%s", text);
	format(g_QRISTDQueueTitle[playerid], sizeof g_QRISTDQueueTitle[], "%s", title);
	format(g_QRISTDQueueHint[playerid], sizeof g_QRISTDQueueHint[], "%s", hint);
	QRIS_TD_EnsureQueueTimer();
	QRIS_TD_Notify(playerid, QRIS_TD_QUEUED_MSG);
	return QRIS_TD_QUEUED;
}

/*
 * Show queued panels while session slots are free, oldest first.
 * A queued panel that no longer fits the global pool is dropped
 * with the pool error message + callback (gamemode sends the URL
 * fallback) and the next in line is tried.
 */
static stock QRIS_TD_PromoteQueue()
{
	if (g_QRISTDPromoting)
	{
		return 1;
	}
	g_QRISTDPromoting = true;

	while (g_QRISTDActivePanels < QRIS_TD_MaxActive())
	{
		new best = -1;
		for (new i = 0; i < MAX_PLAYERS; i++)
		{
			if (g_QRISTDQueue[i][E_QRIS_TD_Q_QUEUED]
				&& (best == -1 || g_QRISTDQueue[i][E_QRIS_TD_Q_SEQ]
					< g_QRISTDQueue[best][E_QRIS_TD_Q_SEQ]))
			{
				best = i;
			}
		}
		if (best == -1)
		{
			break;
		}

		new playerid = best;
		new invoiceid = g_QRISTDQueue[playerid][E_QRIS_TD_Q_INVOICE];
		new remaining = (g_QRISTDQueue[playerid][E_QRIS_TD_Q_DEADLINE]
			- GetTickCount()) / 1000;
		new text[320], title[64], hint[64];
		format(text, sizeof text, "%s", g_QRISTDQueueText[playerid]);
		format(title, sizeof title, "%s", g_QRISTDQueueTitle[playerid]);
		format(hint, sizeof hint, "%s", g_QRISTDQueueHint[playerid]);
		new Float:x = g_QRISTDQueue[playerid][E_QRIS_TD_Q_X];
		new Float:y = g_QRISTDQueue[playerid][E_QRIS_TD_Q_Y];
		new Float:size = g_QRISTDQueue[playerid][E_QRIS_TD_Q_SIZE];
		new expiry = g_QRISTDQueue[playerid][E_QRIS_TD_Q_EXPIRY];
		QRIS_TD_ClearQueue(playerid);

		if (!IsPlayerConnected(playerid) || remaining <= 0)
		{
			if (IsPlayerConnected(playerid))
			{
				QRIS_TD_Notify(playerid, QRIS_TD_QUEUE_EXPIRED_MSG);
				CallLocalFunction("OnQRISQRTextDrawQueueExpired",
					"ii", playerid, invoiceid);
			}
			continue;
		}

		new draws = QRIS_TD_Render(playerid, invoiceid, text, title,
			hint, x, y, size, (expiry > 0) ? remaining : 0);
		if (draws > 0)
		{
			CallLocalFunction("OnQRISQRTextDrawShown", "iii",
				playerid, invoiceid, draws);
		}
		else if (draws == QRIS_TD_ERR_POOL)
		{
			QRIS_TD_Notify(playerid, QRIS_TD_POOL_ERROR_MSG);
			CallLocalFunction("OnQRISQRTextDrawPoolError", "ii",
				playerid, invoiceid);
		}
		else
		{
			/* Invoice QR vanished meanwhile: same fallback path. */
			QRIS_TD_Notify(playerid, QRIS_TD_QUEUE_EXPIRED_MSG);
			CallLocalFunction("OnQRISQRTextDrawQueueExpired",
				"ii", playerid, invoiceid);
		}
	}

	g_QRISTDPromoting = false;
	return 1;
}

/*
 * 1s queue housekeeping: drop entries past their deadline (invoice
 * expiry), retry promotion (the pool may have freed up), and stop
 * the timer when the queue is empty.
 */
public QRIS_TD_QueueTick()
{
	new now = GetTickCount();
	for (new i = 0; i < MAX_PLAYERS; i++)
	{
		if (g_QRISTDQueue[i][E_QRIS_TD_Q_QUEUED]
			&& (now - g_QRISTDQueue[i][E_QRIS_TD_Q_DEADLINE]) >= 0)
		{
			new invoiceid = g_QRISTDQueue[i][E_QRIS_TD_Q_INVOICE];
			QRIS_TD_ClearQueue(i);
			if (IsPlayerConnected(i))
			{
				QRIS_TD_Notify(i, QRIS_TD_QUEUE_EXPIRED_MSG);
				CallLocalFunction("OnQRISQRTextDrawQueueExpired",
					"ii", i, invoiceid);
			}
		}
	}

	QRIS_TD_PromoteQueue();

	if (QRIS_TD_QueueCount() == 0 && g_QRISTDQueueTimer != 0)
	{
		KillTimer(g_QRISTDQueueTimer);
		g_QRISTDQueueTimer = 0;
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* Hide                                                                */
/* ------------------------------------------------------------------ */

/*
 * Destroy the player's panel without touching the queue or
 * promoting the next session. Frees the active-session slot.
 */
static stock QRIS_TD_HideInternal(playerid)
{
	if (g_QRISTDState[playerid][E_QRIS_TD_TIMER] != 0)
	{
		KillTimer(g_QRISTDState[playerid][E_QRIS_TD_TIMER]);
		g_QRISTDState[playerid][E_QRIS_TD_TIMER] = 0;
	}

	new count = g_QRISTDState[playerid][E_QRIS_TD_COUNT];
	for (new i = 0; i < count; i++)
	{
		TextDrawDestroy(g_QRISTDDraws[playerid][i]);
		g_QRISTDDraws[playerid][i] = Text:INVALID_TEXT_DRAW;
	}

	if (g_QRISTDState[playerid][E_QRIS_TD_ACTIVE])
	{
		g_QRISTDState[playerid][E_QRIS_TD_ACTIVE] = false;
		if (g_QRISTDActivePanels > 0)
		{
			g_QRISTDActivePanels--;
		}
	}

	g_QRISTDState[playerid][E_QRIS_TD_COUNT] = 0;
	g_QRISTDState[playerid][E_QRIS_TD_INVOICE] = 0;
	g_QRISTDState[playerid][E_QRIS_TD_SECONDS] = 0;
	g_QRISTDState[playerid][E_QRIS_TD_COUNTDOWN] = Text:INVALID_TEXT_DRAW;
	return count > 0;
}

/*
 * QRIS_HideQRTextDraw - hide the QR textdraws shown to a player.
 *
 * Destroys every textdraw created by QRIS_ShowQRTextDraw() /
 * QRIS_ShowTextQRTextDraw(), stops the countdown timer, cancels the
 * player's queued request (if any), and lets the next queued panel
 * take the freed session slot. Safe to call repeatedly and when
 * nothing is shown. Returns 1 if a QR was shown or queued (and is
 * now gone), 0 otherwise.
 */
stock QRIS_HideQRTextDraw(playerid)
{
	if (playerid < 0 || playerid >= MAX_PLAYERS)
	{
		return 0;
	}

	new bool:wasShown = bool:QRIS_TD_HideInternal(playerid);
	new bool:wasQueued = bool:QRIS_TD_ClearQueue(playerid);
	QRIS_TD_PromoteQueue();
	return (wasShown || wasQueued) ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* Countdown                                                           */
/* ------------------------------------------------------------------ */

forward QRIS_TD_CountdownTick(playerid);
public QRIS_TD_CountdownTick(playerid)
{
	if (playerid < 0 || playerid >= MAX_PLAYERS
		|| g_QRISTDState[playerid][E_QRIS_TD_COUNT] == 0)
	{
		return 1;
	}

	g_QRISTDState[playerid][E_QRIS_TD_SECONDS]--;
	if (g_QRISTDState[playerid][E_QRIS_TD_SECONDS] <= 0)
	{
		/* Time is up: the QR is no longer payable, take it down. */
		QRIS_HideQRTextDraw(playerid);
		return 1;
	}

	new text[16];
	QRIS_TD_FormatCountdown(g_QRISTDState[playerid][E_QRIS_TD_SECONDS], text);
	TextDrawSetString(g_QRISTDState[playerid][E_QRIS_TD_COUNTDOWN], text);
	return 1;
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

/*
 * Shared renderer. Exactly one of invoiceid (> 0) / text (non-empty)
 * selects the QR source. title/hint may be "" for none (an invisible
 * placeholder textdraw is still created). (x, y) is the centre of the
 * white QR panel, size its width in canvas units. Returns the number
 * of textdraws created, 0 on invalid request, QRIS_TD_ERR_POOL when
 * the global pool cannot fit the panel (partial draws destroyed).
 */
static stock QRIS_TD_Render(playerid, invoiceid, const text[],
	const title[], const hint[], Float:x, Float:y, Float:size,
	expiry_seconds)
{
	if (playerid < 0 || playerid >= MAX_PLAYERS
		|| !IsPlayerConnected(playerid) || IsPlayerNPC(playerid)
		|| size <= 0.0)
	{
		/* NPCs cannot scan a QR; showing ~660 textdraws to an NPC
		 * client can also stall the server (measured live). */
		return 0;
	}

	new n = (invoiceid > 0) ? QRIS_GetQRSize(invoiceid)
		: QRIS_TextQRSize(text);
	if (n <= 0 || n > QRIS_TD_MAX_MODULES)
	{
		/* No QR (yet), or a version too large for the TD budget. */
		return 0;
	}

	/* Fetch the whole matrix first; a failure here leaves any QR
	 * already on screen untouched. */
	new bool:grid[QRIS_TD_MAX_MODULES][QRIS_TD_MAX_MODULES];
	new row[QRIS_TD_MAX_MODULES + 1];
	for (new r = 0; r < n; r++)
	{
		new copied = (invoiceid > 0)
			? QRIS_GetQRRow(invoiceid, r, row, sizeof row)
			: QRIS_TextQRRow(text, r, row, sizeof row);
		if (copied < n)
		{
			return 0;
		}
		for (new c = 0; c < n; c++)
		{
			grid[r][c] = (row[c] == 'I');
		}
	}

	/* Replacing whatever is shown now (session slot re-taken below). */
	QRIS_TD_HideInternal(playerid);
	g_QRISTDState[playerid][E_QRIS_TD_INVOICE] = invoiceid;

	/*
	 * Geometry. The panel covers the QR plus its quiet zone:
	 * (n + 2*quiet) modules wide, size canvas units across.
	 */
	new Float:modules = float(n + (2 * QRIS_TD_QUIET_MODULES));
	new Float:pitchX = size / modules;
	new Float:pitchY = pitchX * QRIS_TD_PITCH_Y_RATIO;
	new Float:panelW = size;
	new Float:panelH = modules * pitchY;
	new Float:left = x - (panelW / 2.0);
	new Float:top = y - (panelH / 2.0);

	/* White panel (sprite), created first so the black rectangle
	 * boxes (higher textdraw ids) draw on top of it. */
	new Text:panel = QRIS_TD_Create(playerid, left, top, "LD_SPAC:white");
	if (panel == Text:INVALID_TEXT_DRAW)
	{
		QRIS_TD_HideInternal(playerid);
		return QRIS_TD_ERR_POOL;
	}
	TextDrawTextSize(panel, panelW, panelH);
	QRIS_TD_Finish(playerid, panel, 4, 0.5, 1.0,
		QRIS_TD_COLOR_PANEL, 0x00000000, 0);

	/*
	 * Black runs: one box textdraw per horizontal run of black
	 * modules. Its width is TextSizeX minus its x origin, its height
	 * comes from two text lines scaled by LetterSizeY (see
	 * QRIS_TD_BOX_LINE_H).
	 */
	for (new r = 0; r < n; r++)
	{
		for (new c = 0; c < n; c++)
		{
			if (!grid[r][c])
			{
				continue;
			}
			new w = 0;
			while (c + w < n && grid[r][c + w])
			{
				w++;
			}
			for (new dx = 0; dx < w; dx++)
			{
				grid[r][c + dx] = false;
			}

			new Float:rx = left + float(QRIS_TD_QUIET_MODULES + c) * pitchX;
			new Float:ry = top + float(QRIS_TD_QUIET_MODULES + r) * pitchY;
			new Text:td = QRIS_TD_Create(playerid, rx, ry, " ~n~ ");
			if (td == Text:INVALID_TEXT_DRAW)
			{
				/* Global pool exhausted: take the partial QR down
				 * rather than showing an unscannable fragment. */
				QRIS_TD_HideInternal(playerid);
				return QRIS_TD_ERR_POOL;
			}
			TextDrawTextSize(td, rx + float(w) * pitchX, 20.0);
			TextDrawUseBox(td, true);
			QRIS_TD__SetBoxColor(td, QRIS_TD_COLOR_MODULE);
			QRIS_TD_Finish(playerid, td, 1, 0.5,
				pitchY / (2.0 * QRIS_TD_BOX_LINE_H),
				QRIS_TD_COLOR_MODULE, 0x00000000, 0);
			c += w - 1;
		}
	}

	/* Title above the panel, centred on it. */
	new Text:titleTd = QRIS_TD_Create(playerid, x,
		top - QRIS_TD_TITLE_OFFSET_Y, (title[0] != '\0') ? title : " ");
	if (titleTd == Text:INVALID_TEXT_DRAW)
	{
		QRIS_TD_HideInternal(playerid);
		return QRIS_TD_ERR_POOL;
	}
	TextDrawAlignment(titleTd, TEXT_DRAW_ALIGN:2);
	QRIS_TD_Finish(playerid, titleTd, 1,
		QRIS_TD_TITLE_LETTER_X, QRIS_TD_TITLE_LETTER_Y,
		QRIS_TD_COLOR_TITLE, QRIS_TD_COLOR_TITLE_BG, 1);
	TextDrawAlignment(titleTd, TEXT_DRAW_ALIGN:2);

	/* Hint below the panel, centred on it. */
	new Text:hintTd = QRIS_TD_Create(playerid, x,
		top + panelH + QRIS_TD_HINT_OFFSET_Y,
		(hint[0] != '\0') ? hint : " ");
	if (hintTd == Text:INVALID_TEXT_DRAW)
	{
		QRIS_TD_HideInternal(playerid);
		return QRIS_TD_ERR_POOL;
	}
	QRIS_TD_Finish(playerid, hintTd, 1,
		QRIS_TD_HINT_LETTER_X, QRIS_TD_HINT_LETTER_Y,
		QRIS_TD_COLOR_HINT, QRIS_TD_COLOR_HINT_BG, 1);
	TextDrawAlignment(hintTd, TEXT_DRAW_ALIGN:2);

	/* Countdown below the hint (blank when no expiry was given). */
	new countdownText[16] = " ";
	if (expiry_seconds > 0)
	{
		QRIS_TD_FormatCountdown(expiry_seconds, countdownText);
	}
	new Text:countTd = QRIS_TD_Create(playerid, x,
		top + panelH + QRIS_TD_COUNT_OFFSET_Y, countdownText);
	if (countTd == Text:INVALID_TEXT_DRAW)
	{
		QRIS_TD_HideInternal(playerid);
		return QRIS_TD_ERR_POOL;
	}
	QRIS_TD_Finish(playerid, countTd, 1,
		QRIS_TD_COUNT_LETTER_X, QRIS_TD_COUNT_LETTER_Y,
		QRIS_TD_COLOR_COUNT, QRIS_TD_COLOR_COUNT_BG, 1);
	TextDrawAlignment(countTd, TEXT_DRAW_ALIGN:2);
	g_QRISTDState[playerid][E_QRIS_TD_COUNTDOWN] = countTd;

#if defined QRIS_USE_TEXTDRAW_STREAMER
	/*
	 * Dynamic textdraws never fail to create; they only fail to
	 * materialise as real textdraws when the 2048 global pool is
	 * exhausted, and the streamer reports that only in the server
	 * log. Verify every draw really exists on screen, otherwise the
	 * player would see an unscannable fragment: take the whole
	 * panel down and report failure, same as the plain mode.
	 */
	for (new i = 0; i < g_QRISTDState[playerid][E_QRIS_TD_COUNT]; i++)
	{
		new Text:realid;
		DynamicTextDrawGetRealID(g_QRISTDDraws[playerid][i], realid);
		if (realid == Text:-1 || realid == Text:INVALID_TEXT_DRAW)
		{
			QRIS_TD_HideInternal(playerid);
			return QRIS_TD_ERR_POOL;
		}
	}
#endif

	g_QRISTDState[playerid][E_QRIS_TD_ACTIVE] = true;
	g_QRISTDActivePanels++;

	if (expiry_seconds > 0)
	{
		g_QRISTDState[playerid][E_QRIS_TD_SECONDS] = expiry_seconds;
		g_QRISTDState[playerid][E_QRIS_TD_TIMER] = SetTimerEx(
			"QRIS_TD_CountdownTick", 1000, true, "i", playerid);
	}

	return g_QRISTDState[playerid][E_QRIS_TD_COUNT];
}

/*
 * Session gate in front of the renderer: render now when a session
 * slot is free (or the player already owns one), queue FIFO when
 * QRIS_TD_MAX_ACTIVE panels are already on screen, and translate a
 * pool failure into the player error message + QRIS_TD_ERR_POOL.
 */
static stock QRIS_TD_Show(playerid, invoiceid, const text[],
	const title[], const hint[], Float:x, Float:y, Float:size,
	expiry_seconds)
{
	if (playerid < 0 || playerid >= MAX_PLAYERS
		|| !IsPlayerConnected(playerid) || size <= 0.0)
	{
		return 0;
	}

	new n = (invoiceid > 0) ? QRIS_GetQRSize(invoiceid)
		: QRIS_TextQRSize(text);
	if (n <= 0 || n > QRIS_TD_MAX_MODULES)
	{
		return 0;
	}

	if (!g_QRISTDState[playerid][E_QRIS_TD_ACTIVE]
		&& g_QRISTDActivePanels >= QRIS_TD_MaxActive())
	{
		return QRIS_TD_Enqueue(playerid, invoiceid, text, title,
			hint, x, y, size, expiry_seconds);
	}

	QRIS_TD_ClearQueue(playerid);
	new draws = QRIS_TD_Render(playerid, invoiceid, text, title,
		hint, x, y, size, expiry_seconds);
	if (draws == QRIS_TD_ERR_POOL)
	{
		QRIS_TD_Notify(playerid, QRIS_TD_POOL_ERROR_MSG);
		CallLocalFunction("OnQRISQRTextDrawPoolError", "ii",
			playerid, invoiceid);
		/* The freed slot may fit a smaller queued panel. */
		QRIS_TD_PromoteQueue();
	}
	return draws;
}

/*
 * QRIS_GetQRTextDrawState - 0 = nothing, 1 = panel on screen,
 * 2 = waiting in the queue. QRIS_GetActiveQRTextDraws /
 * QRIS_GetQueuedQRTextDraws expose the server-wide counts.
 */
stock QRIS_GetQRTextDrawState(playerid)
{
	if (playerid < 0 || playerid >= MAX_PLAYERS)
	{
		return 0;
	}
	if (g_QRISTDState[playerid][E_QRIS_TD_ACTIVE])
	{
		return 1;
	}
	if (g_QRISTDQueue[playerid][E_QRIS_TD_Q_QUEUED])
	{
		return 2;
	}
	return 0;
}

stock QRIS_GetActiveQRTextDraws()
{
	return g_QRISTDActivePanels;
}

stock QRIS_GetQueuedQRTextDraws()
{
	return QRIS_TD_QueueCount();
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

/*
 * QRIS_ShowQRTextDraw - show an invoice's QR code as textdraws.
 *
 *   playerid       Player to show the QR to.
 *   invoiceid      Invoice whose QR to draw. The QR must already exist
 *                  (call this from OnQRISCreated() onwards).
 *   x, y           Centre of the white QR panel on the 640x448 canvas.
 *   size           Panel width in canvas units. The panel height is
 *                  size*QRIS_TD_PITCH_Y_RATIO, plus title above and
 *                  hint/countdown below, so leave room around it.
 *                  The default 280 was verified scannable from a
 *                  1920x1080 phone screenshot; do not go much smaller.
 *   expiry_seconds When > 0, show a mm:ss countdown under the QR and
 *                  hide it automatically when it reaches zero. Pass
 *                  the same expiry given to QRIS_CreateInvoice().
 *
 * The title shows "QRIS Rp<amount>" from QRIS_GetAmount(). Showing a
 * QR while one is already up replaces it. The QR hides itself on
 * OnQRISPaid / OnQRIExpired / OnQRISFailed for this invoice, on
 * countdown expiry, and on disconnect; QRIS_HideQRTextDraw() hides it
 * manually at any time.
 *
 * Returns the number of textdraws created (about 660 for a typical
 * Midtrans QR) when shown, QRIS_TD_QUEUED (-1) when queued behind
 * the active session(s) (panel appears automatically, see
 * OnQRISQRTextDrawShown), QRIS_TD_ERR_POOL (-2) when the global
 * textdraw pool cannot fit the panel (player already messaged; send
 * the QR URL fallback), or 0 for an invalid request (unknown
 * invoice / QR not ready yet, QR version above 11, not connected).
 */
stock QRIS_ShowQRTextDraw(playerid, invoiceid, Float:x = 320.0,
	Float:y = 224.0, Float:size = 280.0, expiry_seconds = 0)
{
	if (invoiceid <= 0)
	{
		return 0;
	}

	new title[40], amount[24];
	new value = QRIS_GetAmount(invoiceid);
	if (value > 0)
	{
		QRIS_TD_FormatAmount(value, amount);
		format(title, sizeof title, "QRIS Rp%s", amount);
	}
	else
	{
		format(title, sizeof title, "QRIS");
	}

	return QRIS_TD_Show(playerid, invoiceid, "", title,
		QRIS_TD_HINT_TEXT, x, y, size, expiry_seconds);
}

/*
 * QRIS_ShowTextQRTextDraw - show arbitrary text as a QR code.
 *
 * Same rendering as QRIS_ShowQRTextDraw() but encodes any text (a URL,
 * a code, ...) instead of an invoice QR, without title or countdown.
 * Hide with QRIS_HideQRTextDraw(). Same return codes as
 * QRIS_ShowQRTextDraw(): draws created, QRIS_TD_QUEUED,
 * QRIS_TD_ERR_POOL, or 0 on an invalid request.
 */
stock QRIS_ShowTextQRTextDraw(playerid, const text[], Float:x = 320.0,
	Float:y = 224.0, Float:size = 280.0)
{
	if (text[0] == '\0')
	{
		return 0;
	}
	return QRIS_TD_Show(playerid, 0, text, "", QRIS_TD_HINT_TEXT,
		x, y, size, 0);
}

/* ------------------------------------------------------------------ */
/* ALS hooks: auto-hide                                                */
/* ------------------------------------------------------------------ */

/*
 * Hide only when the invoice that finished is the one on screen;
 * likewise drop a queued request for that invoice. Either way a
 * session slot may free up for the next in queue.
 */
static stock QRIS_TD_HideIfShown(playerid, invoiceid)
{
	if (playerid < 0 || playerid >= MAX_PLAYERS || invoiceid <= 0)
	{
		return 1;
	}
	if (g_QRISTDState[playerid][E_QRIS_TD_INVOICE] == invoiceid)
	{
		QRIS_HideQRTextDraw(playerid);
	}
	else if (g_QRISTDQueue[playerid][E_QRIS_TD_Q_QUEUED]
		&& g_QRISTDQueue[playerid][E_QRIS_TD_Q_INVOICE] == invoiceid)
	{
		QRIS_TD_ClearQueue(playerid);
	}
	return 1;
}

public OnPlayerDisconnect(playerid, reason)
{
	QRIS_HideQRTextDraw(playerid);
	#if defined QRIS_TD_OnPlayerDisconnect
		return QRIS_TD_OnPlayerDisconnect(playerid, reason);
	#else
		return 1;
	#endif
}
#if defined _ALS_OnPlayerDisconnect
	#undef OnPlayerDisconnect
#else
	#define _ALS_OnPlayerDisconnect
#endif
#define OnPlayerDisconnect QRIS_TD_OnPlayerDisconnect
#if defined QRIS_TD_OnPlayerDisconnect
	forward QRIS_TD_OnPlayerDisconnect(playerid, reason);
#endif

public OnQRISPaid(invoiceid, playerid, amount, const order_id[], const reference[])
{
	QRIS_TD_HideIfShown(playerid, invoiceid);
	#if defined QRIS_TD_OnQRISPaid
		return QRIS_TD_OnQRISPaid(invoiceid, playerid, amount, order_id, reference);
	#else
		return 1;
	#endif
}
#if defined _ALS_OnQRISPaid
	#undef OnQRISPaid
#else
	#define _ALS_OnQRISPaid
#endif
#define OnQRISPaid QRIS_TD_OnQRISPaid
#if defined QRIS_TD_OnQRISPaid
	forward QRIS_TD_OnQRISPaid(invoiceid, playerid, amount, const order_id[], const reference[]);
#endif

public OnQRIExpired(invoiceid, playerid, const order_id[])
{
	QRIS_TD_HideIfShown(playerid, invoiceid);
	#if defined QRIS_TD_OnQRIExpired
		return QRIS_TD_OnQRIExpired(invoiceid, playerid, order_id);
	#else
		return 1;
	#endif
}
#if defined _ALS_OnQRIExpired
	#undef OnQRIExpired
#else
	#define _ALS_OnQRIExpired
#endif
#define OnQRIExpired QRIS_TD_OnQRIExpired
#if defined QRIS_TD_OnQRIExpired
	forward QRIS_TD_OnQRIExpired(invoiceid, playerid, const order_id[]);
#endif

public OnQRISFailed(invoiceid, playerid, const order_id[], const reason[])
{
	QRIS_TD_HideIfShown(playerid, invoiceid);
	#if defined QRIS_TD_OnQRISFailed
		return QRIS_TD_OnQRISFailed(invoiceid, playerid, order_id, reason);
	#else
		return 1;
	#endif
}
#if defined _ALS_OnQRISFailed
	#undef OnQRISFailed
#else
	#define _ALS_OnQRISFailed
#endif
#define OnQRISFailed QRIS_TD_OnQRISFailed
#if defined QRIS_TD_OnQRISFailed
	forward QRIS_TD_OnQRISFailed(invoiceid, playerid, const order_id[], const reason[]);
#endif
