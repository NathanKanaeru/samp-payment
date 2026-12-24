/*
 * qris.inc - Pawn include for the samp-qris plugin
 * =================================================
 *
 * samp-qris lets a SA-MP / open.mp server accept QRIS payments (the
 * Indonesian QR payment standard) through a payment gateway. Two
 * providers are supported: Midtrans and Xendit. Which provider is used,
 * and the API keys for it, are configured on the plugin side; this
 * include only declares the Pawn-facing API.
 *
 * Typical flow:
 *
 *   1. Call QRIS_CreateInvoice() when a player wants to pay. It returns
 *      an invoice id immediately, but the invoice is created
 *      asynchronously: wait for OnQRISCreated() to get the order id and
 *      the QR code (qr_string / qr_url) to show to the player.
 *   2. The player scans the QR code with any QRIS-capable app
 *      (mobile banking, e-wallet, ...) and confirms the payment.
 *   3. OnQRISPaid() fires once the payment is confirmed. Grant the
 *      purchased item / VIP / currency there - never before.
 *   4. If the player never pays, OnQRIExpired() fires when the invoice
 *      expires. OnQRISFailed() fires when creation or payment fails.
 *      OnQRISStatusChange() fires on every status transition.
 *
 * All amounts are in Indonesian rupiah (IDR) as whole numbers, e.g.
 * 10000 means Rp10.000. There are no fractional amounts.
 *
 * Invoice ids are positive integers handed out by the plugin. The value
 * QRIS_INVALID_INVOICE (0) is never a valid invoice and is returned by
 * QRIS_CreateInvoice() when the request could not even be started.
 *
 * Callbacks are optional: only implement the ones you need. They must be
 * declared public in your script, matching the forwards below exactly.
 */

#if defined _qris_included
	#endinput
#endif
#define _qris_included

/*
 * Limits
 * ------
 * QRIS_MIN_AMOUNT / QRIS_MAX_AMOUNT bound the amount accepted by
 * QRIS_CreateInvoice(). Validate player input against them before
 * calling, so you can show a friendly message instead of a failure.
 */
#define QRIS_MIN_AMOUNT      1500
#define QRIS_MAX_AMOUNT      10000000

/* Returned by QRIS_CreateInvoice() on immediate failure; never valid. */
#define QRIS_INVALID_INVOICE 0

/*
 * Providers
 * ---------
 * Pass one of these as the provider argument of QRIS_CreateInvoice() /
 * QRIS_IsReady(), or QRIS_PROVIDER_DEFAULT to use whichever provider the
 * plugin is configured with. QRIS_GetProvider() returns the provider an
 * existing invoice was actually created with (never the DEFAULT value).
 */
enum
{
	QRIS_PROVIDER_MIDTRANS = 0, /* Midtrans (Core API QRIS) */
	QRIS_PROVIDER_XENDIT   = 1, /* Xendit (QR Codes API) */
	QRIS_PROVIDER_DEFAULT  = -1 /* Plugin-configured default provider */
};

/*
 * Invoice statuses
 * ----------------
 * Returned by QRIS_GetStatus() and passed to OnQRISStatusChange().
 * PENDING is the only non-final state: every other status is terminal
 * for that invoice (a REFUNDED invoice was PAID first).
 */
enum
{
	QRIS_STATUS_NONE      = 0, /* Unknown invoice / no status yet */
	QRIS_STATUS_PENDING   = 1, /* Created, waiting for payment */
	QRIS_STATUS_PAID      = 2, /* Payment confirmed */
	QRIS_STATUS_EXPIRED   = 3, /* Not paid before the expiry time */
	QRIS_STATUS_CANCELLED = 4, /* Cancelled via QRIS_CancelInvoice() */
	QRIS_STATUS_FAILED    = 5, /* Creation or payment failed */
	QRIS_STATUS_REFUNDED  = 6  /* Paid invoice was refunded */
};

/*
 * Natives
 * -------
 */

/*
 * QRIS_CreateInvoice - start creating a QRIS invoice for a player.
 *
 *   playerid       Player the invoice belongs to. Passed back to the
 *                  callbacks so you know who to reward / notify.
 *   amount         Amount in IDR, QRIS_MIN_AMOUNT..QRIS_MAX_AMOUNT.
 *   reference      Your own reference for this payment (e.g.
 *                  "donasi_42_1735000000"). Keep it unique per invoice
 *                  so payments can be told apart and reconciled; it is
 *                  handed back in OnQRISPaid() and QRIS_GetReference().
 *   description    Optional human-readable description shown by the
 *                  provider where supported. "" for none.
 *   expiry_seconds How long the QR code stays payable. 0 uses the
 *                  plugin/provider default.
 *   provider       QRIS_PROVIDER_* value; QRIS_PROVIDER_DEFAULT uses
 *                  the configured provider.
 *
 * Returns the new invoice id (> 0), or QRIS_INVALID_INVOICE if the
 * request was rejected immediately (bad amount, provider not ready,
 * ...). A valid id only means the request started: the QR code itself
 * arrives asynchronously in OnQRISCreated(), which also reports
 * failures that happen after this call returns.
 */
native QRIS_CreateInvoice(playerid, amount, const reference[], const description[] = "", expiry_seconds = 0, provider = QRIS_PROVIDER_DEFAULT);

/*
 * QRIS_CancelInvoice - cancel a still-pending invoice so its QR code
 * can no longer be paid. Returns non-zero on success, 0 if the invoice
 * is unknown or already in a final state (paid, expired, ...).
 */
native QRIS_CancelInvoice(invoiceid);

/*
 * QRIS_CheckStatus - ask the provider for the invoice's current status
 * instead of waiting for a webhook. Useful for a manual "/checkpayment"
 * command or when a webhook may have been missed. The refresh is
 * asynchronous: if the status changed, OnQRISStatusChange() (and
 * OnQRISPaid() / OnQRIExpired() where applicable) fire as usual.
 * Returns non-zero if the check was started, 0 for an unknown invoice.
 */
native QRIS_CheckStatus(invoiceid);

/*
 * QRIS_RefundInvoice - refund a paid invoice, fully or partially.
 *
 *   amount  Amount in IDR to refund; must not exceed the paid amount.
 *   reason  Optional reason recorded with the provider. "" for none.
 *
 * Returns non-zero if the refund was accepted, 0 otherwise (unknown or
 * unpaid invoice, amount too large, provider without refund support).
 * A fully refunded invoice ends in QRIS_STATUS_REFUNDED, reported via
 * OnQRISStatusChange().
 */
native QRIS_RefundInvoice(invoiceid, amount, const reason[] = "");

/*
 * QRIS_GetStatus - last known QRIS_STATUS_* value of an invoice, or
 * QRIS_STATUS_NONE for an unknown invoice. This reads the plugin's
 * local state; use QRIS_CheckStatus() to refresh it from the provider.
 */
native QRIS_GetStatus(invoiceid);

/*
 * QRIS_GetAmount - invoice amount in IDR, or 0 for an unknown invoice.
 */
native QRIS_GetAmount(invoiceid);

/*
 * QRIS_GetProvider - QRIS_PROVIDER_* value the invoice was created
 * with, or QRIS_PROVIDER_DEFAULT for an unknown invoice.
 */
native QRIS_GetProvider(invoiceid);

/*
 * QRIS_GetOrderId - copy the provider-side order id of an invoice into
 * dest. This is the id shown in the provider dashboard and passed to
 * the callbacks. Returns the number of characters copied, 0 if the
 * invoice is unknown or has no order id yet.
 */
native QRIS_GetOrderId(invoiceid, dest[], size = sizeof dest);

/*
 * QRIS_GetQRString - copy the raw QRIS payload (the EMV string encoded
 * in the QR code) into dest. Render it as a QR code yourself, or use
 * QRIS_GetQRUrl() for a ready-made image. Returns the number of
 * characters copied, 0 if unavailable. Note the payload is long
 * (typically 100+ characters): size dest accordingly.
 */
native QRIS_GetQRString(invoiceid, dest[], size = sizeof dest);

/*
 * QRIS_GetQRUrl - copy a URL of the QR code image into dest, ready to
 * send to the player (chat message, dialog, textdraw via a browser,
 * Discord, ...). Returns the number of characters copied, 0 if the
 * provider did not supply a URL for this invoice.
 */
native QRIS_GetQRUrl(invoiceid, dest[], size = sizeof dest);

/*
 * QR module matrix natives
 * ------------------------
 * QRIS_GetQRSize() / QRIS_GetQRRow() expose the invoice's QR code as a
 * raw module matrix so a script can render it itself (for example as
 * textdraws) instead of linking the player to a QR image. The symbol
 * uses error correction level L and the smallest version that fits the
 * payload, which keeps the module count - and therefore the rendering
 * cost - as low as possible.
 *
 * QRIS_GetQRSize() returns the number of modules per side (21, 25, 29,
 * ...; a typical QRIS payload gives 45 or 49), or 0 when the invoice is
 * unknown or its QR payload is not available yet.
 *
 * QRIS_GetQRRow() copies one row of the matrix into dest as a string of
 * exactly QRIS_GetQRSize() characters: 'I' for a dark module and ' '
 * (space) for a light module. Rows are numbered 0..size-1, top to
 * bottom. Returns the number of characters copied; for an unknown
 * invoice or a row outside that range it copies "" and returns 0. Size
 * dest larger than the matrix (e.g. dest[64] covers size 49) or the
 * row is truncated and the return value is the truncated length.
 *
 * The matrix has NO quiet zone: add your own light margin of 4 modules
 * on every side when rendering, or scanners may refuse to read the
 * code. Keep the modules square and the dark/light contrast high.
 */
native QRIS_GetQRSize(invoiceid);
native QRIS_GetQRRow(invoiceid, row, dest[], size = sizeof dest);

/*
 * QRIS_TextQRSize / QRIS_TextQRRow - the same module matrix for any
 * free text, not tied to an invoice (for example a static QRIS payload
 * of your own, or any other string a player should scan). Encoding,
 * row format and return values match QRIS_GetQRSize() /
 * QRIS_GetQRRow() above; an empty or over-long text (beyond the largest
 * QR version) gives size 0 and empty rows.
 */
native QRIS_TextQRSize(const text[]);
native QRIS_TextQRRow(const text[], row, dest[], size = sizeof dest);

/*
 * QRIS_GetReference - copy back the reference string that was passed
 * to QRIS_CreateInvoice(). Returns the number of characters copied, 0
 * for an unknown invoice.
 */
native QRIS_GetReference(invoiceid, dest[], size = sizeof dest);

/*
 * QRIS_IsReady - non-zero if the given provider is configured (API key
 * present) and ready to create invoices, 0 otherwise. Check this
 * before offering payment options to players, and in OnGameModeInit /
 * OnFilterScriptInit to log a clear warning when keys are missing.
 */
native QRIS_IsReady(provider = QRIS_PROVIDER_DEFAULT);

/*
 * Callbacks
 * ---------
 * Implement the ones you need as public functions with exactly these
 * signatures. playerid is the player passed to QRIS_CreateInvoice();
 * the player may have disconnected by the time a callback fires, so
 * check IsPlayerConnected() before messaging or rewarding them, and
 * make OnQRISPaid() idempotent (a payment must never be granted twice
 * if a notification is somehow delivered more than once).
 */

/*
 * OnQRISCreated - the asynchronous result of QRIS_CreateInvoice().
 * success is non-zero when the invoice is payable; order_id identifies
 * it at the provider, qr_string is the raw QRIS payload and qr_url a
 * link to the QR image (either may be empty depending on provider).
 * When success is 0, creation failed and the string arguments may be
 * empty; tell the player to try again.
 */
forward OnQRISCreated(invoiceid, playerid, success, const order_id[], const qr_string[], const qr_url[]);

/*
 * OnQRISPaid - payment confirmed. This is the moment to grant whatever
 * was bought. amount is the paid amount in IDR, reference is the
 * string passed to QRIS_CreateInvoice().
 */
forward OnQRISPaid(invoiceid, playerid, amount, const order_id[], const reference[]);

/*
 * OnQRIExpired - the invoice expired without being paid. The QR code
 * is no longer payable; the player must create a new invoice.
 */
forward OnQRIExpired(invoiceid, playerid, const order_id[]);

/*
 * OnQRISFailed - creation or payment failed. reason is a short
 * human-readable explanation suitable for logging (and, at your
 * discretion, for showing to the player).
 */
forward OnQRISFailed(invoiceid, playerid, const order_id[], const reason[]);

/*
 * OnQRISStatusChange - fired on every status transition, including the
 * ones that also trigger OnQRISPaid() / OnQRIExpired(). old_status and
 * new_status are QRIS_STATUS_* values. Handy for logging and for
 * states without a dedicated callback (CANCELLED, REFUNDED).
 */
forward OnQRISStatusChange(invoiceid, playerid, old_status, new_status, const order_id[]);
