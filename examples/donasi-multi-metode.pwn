/*
 * donasi-multi-metode.pwn - contoh donasi semua metode (samp-payment)
 * =====================================================================
 * /donasi [nominal]            -> QRIS (Midtrans) + QR textdraw in-game
 * /donasi va bca 50000         -> Virtual Account BCA (Midtrans)
 * /donasi ewallet ovo 50000    -> OVO (Xendit, butuh nomor HP pemain)
 * /donasi retail indomaret 50000 -> kode bayar Indomaret
 * /donasi paypal 5             -> PayPal USD 5.00 (link approve)
 * /donasi stripe 5             -> Stripe Checkout USD 5.00 (semua metode)
 * /donasi snap 50000           -> Midtrans Snap (semua metode aktif)
 * /donasi crypto btc 5         -> NOWPayments BTC, harga USD 5.00
 *
 * VIP hanya diberikan di OnPaymentPaid(). Instruksi pembayaran
 * (nomor VA / kode retail / link) dikirim ke chat pemain.
 */
#include <open.mp>
#include <qris>
#include <payment>
#include <qris_textdraw>

#define COLOR_INFO  0x33CCFFAA
#define COLOR_OK    0x33FF66AA
#define COLOR_ERROR 0xFF4444AA

new bool:g_IsVip[MAX_PLAYERS];
new g_PendingInvoice[MAX_PLAYERS] = {PAY_INVALID_INVOICE, ...};

main() { print("donasi-multi-metode loaded"); }

public OnGameModeInit()
{
	SetGameModeText("Donasi Multi Metode");
	AddPlayerClass(0, 1958.3783, 1343.1572, 15.3746, 269.1425, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);
	return 1;
}

public OnPlayerConnect(playerid)
{
	g_IsVip[playerid] = false;
	g_PendingInvoice[playerid] = PAY_INVALID_INVOICE;
	SendClientMessage(playerid, COLOR_INFO,
		"Ketik /donasi untuk lihat pilihan metode pembayaran.");
	return 1;
}

/* Ambil token ke-n (0-based) dari teks, manual tanpa sscanf. */
stock GetToken(const text[], index, dest[], size = sizeof dest)
{
	new pos = 0, token = 0;
	dest[0] = '\0';
	while (text[pos])
	{
		while (text[pos] == ' ') pos++;
		if (!text[pos]) break;
		new start = pos;
		while (text[pos] && text[pos] != ' ') pos++;
		if (token == index)
		{
			new len = pos - start;
			if (len >= size) len = size - 1;
			for (new i = 0; i < len; i++) dest[i] = text[start + i];
			dest[len] = '\0';
			return 1;
		}
		token++;
	}
	return 0;
}

public OnPlayerCommandText(playerid, cmdtext[])
{
	if (strcmp(cmdtext, "/donasi", true, 7) != 0) return 0;
	new kind[16], channel[32], amountStr[16];
	GetToken(cmdtext[8], 0, kind);
	new name[MAX_PLAYER_NAME + 1];
	GetPlayerName(playerid, name, sizeof name);
	new invoiceid = PAY_INVALID_INVOICE;

	if (!strcmp(kind, "va", true) || !strcmp(kind, "ewallet", true) ||
	    !strcmp(kind, "retail", true) || !strcmp(kind, "crypto", true))
	{
		GetToken(cmdtext[8], 1, channel);
		GetToken(cmdtext[8], 2, amountStr);
		new amount = strval(amountStr);
		if (!strcmp(kind, "va", true))
			invoiceid = PAY_CreatePayment(playerid, amount, "IDR",
				PAY_PROVIDER_MIDTRANS, PAY_METHOD_VIRTUAL_ACCOUNT,
				channel, name, "Donasi VIP", 900, name);
		else if (!strcmp(kind, "ewallet", true))
			invoiceid = PAY_CreatePayment(playerid, amount, "IDR",
				PAY_PROVIDER_XENDIT, PAY_METHOD_EWALLET,
				channel, name, "Donasi VIP", 900, name, "", "081200000000");
		else if (!strcmp(kind, "retail", true))
			invoiceid = PAY_CreatePayment(playerid, amount, "IDR",
				PAY_PROVIDER_MIDTRANS, PAY_METHOD_RETAIL_OUTLET,
				channel, name, "Donasi VIP", 3600, name);
		else
			invoiceid = PAY_CreatePayment(playerid, amount * 100, "USD",
				PAY_PROVIDER_NOWPAYMENTS, PAY_METHOD_CRYPTO,
				channel, name, "Donasi VIP", 3600, name);
	}
	else if (!strcmp(kind, "paypal", true) || !strcmp(kind, "stripe", true) ||
	         !strcmp(kind, "snap", true))
	{
		GetToken(cmdtext[8], 1, amountStr);
		new amount = strval(amountStr);
		if (!strcmp(kind, "paypal", true))
			invoiceid = PAY_CreatePayment(playerid, amount * 100, "USD",
				PAY_PROVIDER_PAYPAL, PAY_METHOD_PAYPAL, "", name,
				"Donasi VIP", 900, name);
		else if (!strcmp(kind, "stripe", true))
			invoiceid = PAY_CreatePayment(playerid, amount * 100, "USD",
				PAY_PROVIDER_STRIPE, PAY_METHOD_HOSTED_CHECKOUT, "", name,
				"Donasi VIP", 1800, name);
		else
			invoiceid = PAY_CreatePayment(playerid, amount, "IDR",
				PAY_PROVIDER_MIDTRANS, PAY_METHOD_HOSTED_CHECKOUT, "",
				name, "Donasi VIP", 900, name);
	}
	else if (kind[0])
	{
		/* /donasi 50000 -> QRIS */
		invoiceid = PAY_CreatePayment(playerid, strval(kind), "IDR",
			PAY_PROVIDER_MIDTRANS, PAY_METHOD_QRIS, "", name,
			"Donasi VIP", 900, name);
	}
	else
	{
		SendClientMessage(playerid, COLOR_INFO,
			"/donasi [nominal] | va [bank] [nominal] | ewallet [ovo/dana] [nominal]");
		SendClientMessage(playerid, COLOR_INFO,
			"/donasi retail [indomaret/alfamart] [nominal] | snap [nominal]");
		SendClientMessage(playerid, COLOR_INFO,
			"/donasi paypal [usd] | stripe [usd] | crypto [btc/eth] [usd]");
		return 1;
	}

	if (invoiceid == PAY_INVALID_INVOICE)
	{
		SendClientMessage(playerid, COLOR_ERROR,
			"Pembayaran gagal dimulai (nominal/provider belum siap).");
		return 1;
	}
	g_PendingInvoice[playerid] = invoiceid;
	SendClientMessage(playerid, COLOR_INFO, "Membuat invoice...");
	return 1;
}

public OnPaymentCreated(invoiceid, playerid, success, provider, method,
	const currency[], amount_minor, const order_id[], instruction_type,
	const instruction_value[], const instruction_label[],
	const checkout_url[])
{
	#pragma unused provider, method, currency, amount_minor, order_id
	if (!IsPlayerConnected(playerid)) return 1;
	if (!success)
	{
		SendClientMessage(playerid, COLOR_ERROR,
			"Invoice gagal dibuat, coba lagi nanti.");
		return 1;
	}
	new msg[256];
	switch (instruction_type)
	{
		case PAY_INSTR_QR_STRING:
		{
			/* QRIS: tampilkan QR textdraw in-game (sesi terbatas). */
			if (QRIS_ShowQRTextDraw(playerid, invoiceid) == QRIS_TD_ERR_POOL)
				SendClientMessage(playerid, COLOR_INFO,
					"Panel QR penuh, pakai link QR dari chat.");
			SendClientMessage(playerid, COLOR_INFO,
				"Scan QR di layar dengan aplikasi bank/e-wallet.");
		}
		case PAY_INSTR_VA_NUMBER:
		{
			format(msg, sizeof msg, "Transfer ke VA %s: %s",
				instruction_label, instruction_value);
			SendClientMessage(playerid, COLOR_OK, msg);
		}
		case PAY_INSTR_PAYMENT_CODE:
		{
			format(msg, sizeof msg, "Bayar di kasir %s, kode: %s",
				instruction_label, instruction_value);
			SendClientMessage(playerid, COLOR_OK, msg);
		}
		case PAY_INSTR_BILL_KEY:
		{
			format(msg, sizeof msg, "Mandiri Bill Payment: %s",
				instruction_value);
			SendClientMessage(playerid, COLOR_OK, msg);
		}
		case PAY_INSTR_CRYPTO_ADDRESS:
		{
			format(msg, sizeof msg, "Kirim %s ke alamat: %s",
				instruction_label, instruction_value);
			SendClientMessage(playerid, COLOR_OK, msg);
		}
		default: /* redirect / deeplink / hosted checkout */
		{
			format(msg, sizeof msg, "Selesaikan pembayaran di: %s",
				checkout_url[0] ? checkout_url : instruction_value);
			SendClientMessage(playerid, COLOR_OK, msg);
		}
	}
	return 1;
}

public OnPaymentPaid(invoiceid, playerid, provider, method,
	const currency[], amount_minor, const order_id[], const reference[])
{
	#pragma unused invoiceid, provider, method, currency, amount_minor
	#pragma unused order_id, reference
	if (!IsPlayerConnected(playerid)) return 1;
	g_IsVip[playerid] = true;
	g_PendingInvoice[playerid] = PAY_INVALID_INVOICE;
	SendClientMessage(playerid, COLOR_OK,
		"Pembayaran diterima, terima kasih! Status VIP aktif.");
	return 1;
}

public OnPaymentExpired(invoiceid, playerid, const order_id[])
{
	#pragma unused invoiceid, order_id
	if (IsPlayerConnected(playerid))
		SendClientMessage(playerid, COLOR_ERROR,
			"Invoice kedaluwarsa, silakan buat lagi dengan /donasi.");
	return 1;
}

public OnPaymentFailed(invoiceid, playerid, const order_id[],
	const reason[])
{
	#pragma unused invoiceid, order_id, reason
	if (IsPlayerConnected(playerid))
		SendClientMessage(playerid, COLOR_ERROR, "Pembayaran gagal.");
	return 1;
}
