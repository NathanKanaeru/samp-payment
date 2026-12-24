/*
 * qris_textdraw.inc - render a QRIS QR code as player textdraws
 * ===============================================================
 *
 * Optional companion to qris.inc: draws the QR code of an invoice
 * directly on the player's screen with player textdraws, so the player
 * can scan it with a banking / e-wallet app without opening a link.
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
 * How it renders
 * --------------
 * The plugin exposes the QR module matrix row by row
 * (QRIS_GetQRSize / QRIS_GetQRRow, or QRIS_TextQRSize /
 * QRIS_TextQRRow for arbitrary text). Each row string uses 'I' for a
 * black module and ' ' for a white one, without quiet zone.
 *
 * Font 2 (the slim "caps" font) is used because its 'I' glyph has the
 * same proportional advance as a space, so white modules are simply
 * spaces over a white panel. The ink of one 'I' is much narrower than
 * its advance, though, so a single copy of a row would render as thin
 * vertical stripes that no scanner can read. Every row is therefore
 * drawn QRIS_TD_COPIES times, offset horizontally by
 * -QRIS_TD_COPY_OFFSET / 0 / +QRIS_TD_COPY_OFFSET module pitches,
 * which fills the gaps between the ink strokes. This was verified by
 * decoding simulated renders (including blur / noise / slight rotation
 * "photo" simulations at 800x600 up to 2560x1440) with ZXing.
 *
 * Cost: 3 textdraws per QR row plus panel, title, hint and countdown,
 * i.e. 3*n+4 player textdraws for an n-module QR. QR versions above 11
 * (n > 61) are refused so the total stays within the 256 player
 * textdraw limit (61*3+4 = 187).
 *
 * All geometry constants below are calibration values for the 640x448
 * textdraw canvas; they are #defines so they can be adjusted if a
 * future client/font change shifts the glyph metrics.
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

/*
 * Calibration constants
 * ---------------------
 * QRIS_TD_COPIES / QRIS_TD_COPY_OFFSET: copies of each row and their
 *   horizontal offset, in module pitches. Offset 0.32 decoded cleanly
 *   for ink widths of 0.32..0.70 of the advance at 800x600..2560x1440
 *   (including photo simulations); 0.30 failed at 1440p with 0.35 ink.
 * QRIS_TD_QUIET_MODULES: quiet zone width around the QR, in modules
 *   (the QR spec wants 4). The panel includes the quiet zone.
 * QRIS_TD_MAX_MODULES: largest QR side accepted (version 11 = 61).
 * QRIS_TD_PITCH_Y_RATIO: vertical module pitch as a multiple of the
 *   horizontal pitch. The 640x448 canvas is stretched to 16:9 on
 *   modern screens, so modules need to be taller than wide in canvas
 *   units to appear square (448/640 * 16/9 = 1.244...).
 * QRIS_TD_GLYPH_ADVANCE: advance of 'I' (and ' ') in font 2, in canvas
 *   units at LetterSizeX = 1. One module pitch = advance*LetterSizeX.
 * QRIS_TD_GLYPH_QUAD_H: glyph quad height in canvas units at
 *   LetterSizeY = 1 (quad height = 10*LetterSizeY).
 * QRIS_TD_INK_FRACTION: assumed fraction of the quad height covered by
 *   the 'I' ink (cap height). Calibration assumption.
 * QRIS_TD_INK_OVERLAP: target ink height as a multiple of the vertical
 *   pitch. Slightly above 1 so neighbouring rows overlap a little
 *   instead of leaving white hairlines between black modules.
 */
#define QRIS_TD_COPIES         3
#define QRIS_TD_COPY_OFFSET    0.32
#define QRIS_TD_QUIET_MODULES  4
#define QRIS_TD_MAX_MODULES    61
#define QRIS_TD_PITCH_Y_RATIO  1.244
#define QRIS_TD_GLYPH_ADVANCE  12.0
#define QRIS_TD_GLYPH_QUAD_H   10.0
#define QRIS_TD_INK_FRACTION   0.70
#define QRIS_TD_INK_OVERLAP    1.05

/* Panel + title + hint + countdown around the rows: 3*n+4, max 187. */
#define QRIS_TD_MAX_DRAWS      (QRIS_TD_MAX_MODULES * QRIS_TD_COPIES + 4)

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
	#define QRIS_TD__SetColor           PlayerTextDrawColour
	#define QRIS_TD__SetBackgroundColor PlayerTextDrawBackgroundColour
#else
	#define QRIS_TD__SetColor           PlayerTextDrawColor
	#define QRIS_TD__SetBackgroundColor PlayerTextDrawBackgroundColor
#endif

/* Hint shown under an invoice QR. */
#define QRIS_TD_HINT_TEXT      "Scan dengan aplikasi bank/e-wallet"

/*
 * Per-player state. Draws are only valid below E_QRIS_TD_COUNT; a
 * count of 0 means nothing is shown for that player.
 */
enum E_QRIS_TD_STATE
{
	E_QRIS_TD_COUNT,                  /* textdraws currently created */
	E_QRIS_TD_INVOICE,                /* invoice shown, 0 = plain text */
	E_QRIS_TD_SECONDS,                /* countdown seconds left */
	E_QRIS_TD_TIMER,                  /* countdown timer id, 0 = none */
	PlayerText:E_QRIS_TD_COUNTDOWN    /* countdown textdraw */
}

static g_QRISTDState[MAX_PLAYERS][E_QRIS_TD_STATE];
static PlayerText:g_QRISTDDraws[MAX_PLAYERS][QRIS_TD_MAX_DRAWS];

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
 * Create one player textdraw and register it in the player's state so
 * QRIS_HideQRTextDraw() can destroy it. Returns
 * INVALID_PLAYER_TEXT_DRAW on failure (nothing registered then).
 */
static stock PlayerText:QRIS_TD_Create(playerid, Float:x, Float:y, const text[])
{
	new PlayerText:td = CreatePlayerTextDraw(playerid, x, y, text);
	if (td != PlayerText:INVALID_PLAYER_TEXT_DRAW)
	{
		g_QRISTDDraws[playerid][g_QRISTDState[playerid][E_QRIS_TD_COUNT]++] = td;
	}
	return td;
}

/* ------------------------------------------------------------------ */
/* Hide                                                                */
/* ------------------------------------------------------------------ */

/*
 * QRIS_HideQRTextDraw - hide the QR textdraws shown to a player.
 *
 * Destroys every textdraw created by QRIS_ShowQRTextDraw() /
 * QRIS_ShowTextQRTextDraw() and stops the countdown timer. Safe to
 * call repeatedly and when nothing is shown. Returns 1 if a QR was
 * shown (and is now hidden), 0 otherwise.
 */
stock QRIS_HideQRTextDraw(playerid)
{
	if (playerid < 0 || playerid >= MAX_PLAYERS)
	{
		return 0;
	}

	if (g_QRISTDState[playerid][E_QRIS_TD_TIMER] != 0)
	{
		KillTimer(g_QRISTDState[playerid][E_QRIS_TD_TIMER]);
		g_QRISTDState[playerid][E_QRIS_TD_TIMER] = 0;
	}

	new count = g_QRISTDState[playerid][E_QRIS_TD_COUNT];
	for (new i = 0; i < count; i++)
	{
		PlayerTextDrawDestroy(playerid, g_QRISTDDraws[playerid][i]);
		g_QRISTDDraws[playerid][i] = PlayerText:INVALID_PLAYER_TEXT_DRAW;
	}

	g_QRISTDState[playerid][E_QRIS_TD_COUNT] = 0;
	g_QRISTDState[playerid][E_QRIS_TD_INVOICE] = 0;
	g_QRISTDState[playerid][E_QRIS_TD_SECONDS] = 0;
	g_QRISTDState[playerid][E_QRIS_TD_COUNTDOWN] = PlayerText:INVALID_PLAYER_TEXT_DRAW;
	return count > 0;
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
	PlayerTextDrawSetString(playerid,
		g_QRISTDState[playerid][E_QRIS_TD_COUNTDOWN], text);
	return 1;
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

/*
 * Shared renderer. Exactly one of invoiceid (> 0) / text (non-empty)
 * selects the QR source. title/hint may be "" for none (an invisible
 * placeholder textdraw is still created, keeping the count 3*n+4).
 * (x, y) is the centre of the white QR panel, size its width in canvas
 * units. Returns the number of textdraws created, 0 on failure.
 */
static stock QRIS_TD_Render(playerid, invoiceid, const text[],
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
		/* No QR (yet), or a version too large for the TD budget. */
		return 0;
	}

	/* Replacing whatever is shown now; validated first, so a failed
	 * show above leaves the previous QR untouched. */
	QRIS_HideQRTextDraw(playerid);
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

	/*
	 * Glyph scaling. LetterSizeX makes the 'I' advance exactly one
	 * module pitch. LetterSizeY makes the ink (QRIS_TD_INK_FRACTION of
	 * the quad) QRIS_TD_INK_OVERLAP pitches tall.
	 */
	new Float:letterX = pitchX / QRIS_TD_GLYPH_ADVANCE;
	new Float:letterY = (pitchY * QRIS_TD_INK_OVERLAP)
		/ (QRIS_TD_GLYPH_QUAD_H * QRIS_TD_INK_FRACTION);
	new Float:quadH = QRIS_TD_GLYPH_QUAD_H * letterY;
	new Float:inkH = pitchY * QRIS_TD_INK_OVERLAP;

	/* White panel (sprite), drawn first so rows land on top of it. */
	new PlayerText:panel = QRIS_TD_Create(playerid, left, top, "LD_SPAC:white");
	if (panel == PlayerText:INVALID_PLAYER_TEXT_DRAW)
	{
		QRIS_HideQRTextDraw(playerid);
		return 0;
	}
	PlayerTextDrawFont(playerid, panel, TEXT_DRAW_FONT:4);
	PlayerTextDrawAlignment(playerid, panel, TEXT_DRAW_ALIGN:1);
	PlayerTextDrawTextSize(playerid, panel, panelW, panelH);
	QRIS_TD__SetColor(playerid, panel, QRIS_TD_COLOR_PANEL);
	PlayerTextDrawSetOutline(playerid, panel, 0);
	PlayerTextDrawSetShadow(playerid, panel, 0);
	PlayerTextDrawShow(playerid, panel);

	/*
	 * QR rows. The row string is prefixed with a white 'I' sitting in
	 * the quiet zone ("~w~I~l~" + row): it keeps leading spaces of the
	 * row from being trimmed and is invisible on the white panel. The
	 * textdraw origin is therefore one module left of the first QR
	 * module, plus the per-copy offset.
	 */
	new row[QRIS_TD_MAX_MODULES + 1];
	new rowText[QRIS_TD_MAX_MODULES + 8]; /* prefix + row + null */
	new Float:rowBaseX = left + (float(QRIS_TD_QUIET_MODULES - 1) * pitchX);

	for (new r = 0; r < n; r++)
	{
		new copied = (invoiceid > 0)
			? QRIS_GetQRRow(invoiceid, r, row, sizeof row)
			: QRIS_TextQRRow(text, r, row, sizeof row);
		if (copied < n)
		{
			QRIS_HideQRTextDraw(playerid);
			return 0;
		}
		format(rowText, sizeof rowText, "~w~I~l~%s", row);

		/*
		 * Centre the ink band on this row's module band: the ink is
		 * assumed centred in the glyph quad, so shift the quad up by
		 * half the difference between quad and ink height.
		 */
		new Float:rowY = top + (float(QRIS_TD_QUIET_MODULES + r) * pitchY)
			- ((quadH - inkH) / 2.0);

		for (new copy = 0; copy < QRIS_TD_COPIES; copy++)
		{
			/* copy 0/1/2 -> offset -0.32 / 0 / +0.32 pitches. */
			new Float:offset = float(copy - 1)
				* QRIS_TD_COPY_OFFSET * pitchX;
			new PlayerText:td = QRIS_TD_Create(playerid,
				rowBaseX + offset, rowY, rowText);
			if (td == PlayerText:INVALID_PLAYER_TEXT_DRAW)
			{
				QRIS_HideQRTextDraw(playerid);
				return 0;
			}
			PlayerTextDrawFont(playerid, td, TEXT_DRAW_FONT:2);
			PlayerTextDrawAlignment(playerid, td, TEXT_DRAW_ALIGN:1);
			PlayerTextDrawLetterSize(playerid, td, letterX, letterY);
			QRIS_TD__SetColor(playerid, td, QRIS_TD_COLOR_MODULE);
			PlayerTextDrawSetProportional(playerid, td, true);
			PlayerTextDrawSetOutline(playerid, td, 0);
			PlayerTextDrawSetShadow(playerid, td, 0);
			PlayerTextDrawShow(playerid, td);
		}
	}

	/* Title above the panel, centred on it. */
	new PlayerText:titleTd = QRIS_TD_Create(playerid, x,
		top - QRIS_TD_TITLE_OFFSET_Y, (title[0] != '\0') ? title : " ");
	if (titleTd == PlayerText:INVALID_PLAYER_TEXT_DRAW)
	{
		QRIS_HideQRTextDraw(playerid);
		return 0;
	}
	PlayerTextDrawFont(playerid, titleTd, TEXT_DRAW_FONT:1);
	PlayerTextDrawAlignment(playerid, titleTd, TEXT_DRAW_ALIGN:2);
	PlayerTextDrawLetterSize(playerid, titleTd,
		QRIS_TD_TITLE_LETTER_X, QRIS_TD_TITLE_LETTER_Y);
	QRIS_TD__SetColor(playerid, titleTd, QRIS_TD_COLOR_TITLE);
	QRIS_TD__SetBackgroundColor(playerid, titleTd, QRIS_TD_COLOR_TITLE_BG);
	PlayerTextDrawSetProportional(playerid, titleTd, true);
	PlayerTextDrawSetOutline(playerid, titleTd, 1);
	PlayerTextDrawSetShadow(playerid, titleTd, 0);
	PlayerTextDrawShow(playerid, titleTd);

	/* Hint below the panel, centred on it. */
	new PlayerText:hintTd = QRIS_TD_Create(playerid, x,
		top + panelH + QRIS_TD_HINT_OFFSET_Y,
		(hint[0] != '\0') ? hint : " ");
	if (hintTd == PlayerText:INVALID_PLAYER_TEXT_DRAW)
	{
		QRIS_HideQRTextDraw(playerid);
		return 0;
	}
	PlayerTextDrawFont(playerid, hintTd, TEXT_DRAW_FONT:1);
	PlayerTextDrawAlignment(playerid, hintTd, TEXT_DRAW_ALIGN:2);
	PlayerTextDrawLetterSize(playerid, hintTd,
		QRIS_TD_HINT_LETTER_X, QRIS_TD_HINT_LETTER_Y);
	QRIS_TD__SetColor(playerid, hintTd, QRIS_TD_COLOR_HINT);
	QRIS_TD__SetBackgroundColor(playerid, hintTd, QRIS_TD_COLOR_HINT_BG);
	PlayerTextDrawSetProportional(playerid, hintTd, true);
	PlayerTextDrawSetOutline(playerid, hintTd, 1);
	PlayerTextDrawSetShadow(playerid, hintTd, 0);
	PlayerTextDrawShow(playerid, hintTd);

	/* Countdown below the hint (blank when no expiry was given). */
	new countdownText[16] = " ";
	if (expiry_seconds > 0)
	{
		QRIS_TD_FormatCountdown(expiry_seconds, countdownText);
	}
	new PlayerText:countTd = QRIS_TD_Create(playerid, x,
		top + panelH + QRIS_TD_COUNT_OFFSET_Y, countdownText);
	if (countTd == PlayerText:INVALID_PLAYER_TEXT_DRAW)
	{
		QRIS_HideQRTextDraw(playerid);
		return 0;
	}
	PlayerTextDrawFont(playerid, countTd, TEXT_DRAW_FONT:1);
	PlayerTextDrawAlignment(playerid, countTd, TEXT_DRAW_ALIGN:2);
	PlayerTextDrawLetterSize(playerid, countTd,
		QRIS_TD_COUNT_LETTER_X, QRIS_TD_COUNT_LETTER_Y);
	QRIS_TD__SetColor(playerid, countTd, QRIS_TD_COLOR_COUNT);
	QRIS_TD__SetBackgroundColor(playerid, countTd, QRIS_TD_COLOR_COUNT_BG);
	PlayerTextDrawSetProportional(playerid, countTd, true);
	PlayerTextDrawSetOutline(playerid, countTd, 1);
	PlayerTextDrawSetShadow(playerid, countTd, 0);
	PlayerTextDrawShow(playerid, countTd);
	g_QRISTDState[playerid][E_QRIS_TD_COUNTDOWN] = countTd;

	if (expiry_seconds > 0)
	{
		g_QRISTDState[playerid][E_QRIS_TD_SECONDS] = expiry_seconds;
		g_QRISTDState[playerid][E_QRIS_TD_TIMER] = SetTimerEx(
			"QRIS_TD_CountdownTick", 1000, true, "i", playerid);
	}

	return g_QRISTDState[playerid][E_QRIS_TD_COUNT];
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
 * Returns the number of player textdraws created (3*n+4 for an
 * n-module QR), or 0 when nothing was shown: unknown invoice / QR not
 * ready yet, QR version above 11, player not connected, or the player
 * textdraw limit was hit.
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

	return QRIS_TD_Render(playerid, invoiceid, "", title,
		QRIS_TD_HINT_TEXT, x, y, size, expiry_seconds);
}

/*
 * QRIS_ShowTextQRTextDraw - show arbitrary text as a QR code.
 *
 * Same rendering as QRIS_ShowQRTextDraw() but encodes any text (a URL,
 * a code, ...) instead of an invoice QR, without title or countdown.
 * Hide with QRIS_HideQRTextDraw(). Returns the number of textdraws
 * created, or 0 on failure (empty/oversized text, player not
 * connected, textdraw limit).
 */
stock QRIS_ShowTextQRTextDraw(playerid, const text[], Float:x = 320.0,
	Float:y = 224.0, Float:size = 280.0)
{
	if (text[0] == '\0')
	{
		return 0;
	}
	return QRIS_TD_Render(playerid, 0, text, "", QRIS_TD_HINT_TEXT,
		x, y, size, 0);
}

/* ------------------------------------------------------------------ */
/* ALS hooks: auto-hide                                                */
/* ------------------------------------------------------------------ */

/* Hide only when the invoice that finished is the one on screen. */
static stock QRIS_TD_HideIfShown(playerid, invoiceid)
{
	if (playerid >= 0 && playerid < MAX_PLAYERS && invoiceid > 0
		&& g_QRISTDState[playerid][E_QRIS_TD_INVOICE] == invoiceid)
	{
		QRIS_HideQRTextDraw(playerid);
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
