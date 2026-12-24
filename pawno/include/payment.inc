/*
 * payment.inc - generic multi-provider payments for samp-payment
 * ================================================================
 * Providers: Midtrans (all Core API methods + Snap), Xendit (all
 * Payments API v3 channels), PayPal (Orders v2), Stripe (Checkout
 * hosted, all methods active on the account), NOWPayments (crypto).
 *
 * Amounts are MINOR units of the currency: IDR/JPY/KRW have no minor
 * unit (10000 = Rp10.000), USD/EUR/etc use cents (1050 = $10.50).
 *
 * Flow: PAY_CreatePayment() -> OnPaymentCreated() with a structured
 * instruction (QR string, VA number, retail payment code, redirect /
 * deeplink / checkout URL, Mandiri bill key, crypto address) ->
 * player pays -> OnPaymentPaid() exactly once. Grant items only in
 * OnPaymentPaid(). The legacy QRIS_ API in qris.inc keeps working
 * unchanged, including the in-game QR textdraw.
 */
#if defined _payment_included
	#endinput
#endif
#define _payment_included

#define PAY_INVALID_INVOICE 0

enum /* providers */
{
	PAY_PROVIDER_MIDTRANS    = 0,
	PAY_PROVIDER_XENDIT      = 1,
	PAY_PROVIDER_PAYPAL      = 2,
	PAY_PROVIDER_STRIPE      = 3,
	PAY_PROVIDER_NOWPAYMENTS = 4,
	PAY_PROVIDER_DEFAULT     = -1
};

enum /* methods; channel string picks the provider-specific code */
{
	PAY_METHOD_QRIS            = 0, /* channel: "" (Midtrans acquirer in cfg) */
	PAY_METHOD_VIRTUAL_ACCOUNT = 1, /* channel: bca/bni/bri/permata/cimb/... */
	PAY_METHOD_MANDIRI_BILL    = 2, /* Midtrans echannel */
	PAY_METHOD_EWALLET         = 3, /* channel: gopay/shopeepay/ovo/dana/... */
	PAY_METHOD_RETAIL_OUTLET   = 4, /* channel: indomaret/alfamart/... */
	PAY_METHOD_CARD            = 5, /* token_id from frontend tokenization */
	PAY_METHOD_PAYLATER        = 6, /* channel: akulaku/kredivo */
	PAY_METHOD_HOSTED_CHECKOUT = 7, /* Snap / Stripe Checkout / Xendit invoice */
	PAY_METHOD_PAYPAL          = 8,
	PAY_METHOD_CRYPTO          = 9, /* channel: btc/eth/usdttrc20/... */
	PAY_METHOD_DIRECT_DEBIT    = 10,
	PAY_METHOD_BANK_TRANSFER   = 11
};

enum /* instruction types in OnPaymentCreated / PAY_GetInstructionType */
{
	PAY_INSTR_NONE           = 0,
	PAY_INSTR_QR_STRING      = 1,
	PAY_INSTR_QR_URL         = 2,
	PAY_INSTR_VA_NUMBER      = 3, /* value = VA number, label = bank */
	PAY_INSTR_PAYMENT_CODE   = 4, /* value = retail code, label = store */
	PAY_INSTR_REDIRECT_URL   = 5,
	PAY_INSTR_DEEPLINK       = 6,
	PAY_INSTR_BILL_KEY       = 7, /* value = "biller_code/bill_key" */
	PAY_INSTR_CRYPTO_ADDRESS = 8  /* value = address, label = ticker */
};

enum /* statuses, same values as QRIS_STATUS_* */
{
	PAY_STATUS_NONE      = 0,
	PAY_STATUS_PENDING   = 1,
	PAY_STATUS_PAID      = 2,
	PAY_STATUS_EXPIRED   = 3,
	PAY_STATUS_CANCELLED = 4,
	PAY_STATUS_FAILED    = 5,
	PAY_STATUS_REFUNDED  = 6
};

/* Create a payment. Returns invoice id > 0, or 0 when it could not
 * even start (bad amount/currency, provider not configured).
 * token_id is only for PAY_METHOD_CARD (frontend card token; never
 * pass a card number). customer_phone is required by some e-wallets
 * (OVO). expiry_seconds 0 = plugin default. */
native PAY_CreatePayment(playerid, amount_minor, const currency[],
	provider, method, const channel[], const reference[],
	const description[], expiry_seconds = 0,
	const customer_name[] = "", const customer_email[] = "",
	const customer_phone[] = "", const token_id[] = "");
native PAY_CancelPayment(invoiceid);
native PAY_CheckStatus(invoiceid);
/* amount_minor 0 = full refund. */
native PAY_RefundPayment(invoiceid, amount_minor, const reason[] = "");
native PAY_GetStatus(invoiceid);
native PAY_GetAmount(invoiceid);
native PAY_GetProvider(invoiceid);
native PAY_GetMethod(invoiceid);
native PAY_GetCurrency(invoiceid, dest[], size = sizeof dest);
native PAY_GetChannel(invoiceid, dest[], size = sizeof dest);
native PAY_GetOrderId(invoiceid, dest[], size = sizeof dest);
native PAY_GetInstructionType(invoiceid);
native PAY_GetInstructionValue(invoiceid, dest[], size = sizeof dest);
native PAY_GetInstructionLabel(invoiceid, dest[], size = sizeof dest);
native PAY_GetCheckoutUrl(invoiceid, dest[], size = sizeof dest);
native PAY_GetQRString(invoiceid, dest[], size = sizeof dest);
native PAY_GetReference(invoiceid, dest[], size = sizeof dest);
native PAY_IsReady(provider = PAY_PROVIDER_DEFAULT);

/* Callbacks (all optional). */
forward OnPaymentCreated(invoiceid, playerid, success, provider, method,
	const currency[], amount_minor, const order_id[], instruction_type,
	const instruction_value[], const instruction_label[],
	const checkout_url[]);
forward OnPaymentPaid(invoiceid, playerid, provider, method,
	const currency[], amount_minor, const order_id[], const reference[]);
forward OnPaymentExpired(invoiceid, playerid, const order_id[]);
forward OnPaymentFailed(invoiceid, playerid, const order_id[],
	const reason[]);
forward OnPaymentStatusChange(invoiceid, playerid, old_status, new_status,
	const order_id[]);
