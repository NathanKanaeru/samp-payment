/*
 * donasi-qris.pwn - contoh filterscript donasi QRIS (samp-qris)
 * ==============================================================
 *
 * Contoh lengkap pemakaian plugin samp-qris untuk donasi server:
 *
 *   /donasi [nominal]  Buat invoice QRIS, tampilkan QR di layar pemain.
 *   /cekdonasi         Cek status invoice donasi yang sedang pending.
 *   /batalkandonasi    Batalkan invoice donasi yang sedang pending.
 *
 * QR digambar langsung di layar pemain sebagai textdraw (include
 * qris_textdraw.inc), lengkap dengan judul nominal dan hitung mundur;
 * link gambar QR tetap dikirim lewat chat sebagai cadangan. QR hilang
 * sendiri begitu invoice dibayar / kedaluwarsa / gagal, hitung mundur
 * habis, atau pemain keluar.
 *
 * Pemain membayar dengan memindai (scan) QRIS memakai aplikasi bank /
 * e-wallet. Begitu pembayaran terkonfirmasi, OnQRISPaid() dipanggil dan
 * di contoh ini pemain langsung diberi status VIP (variabel contoh -
 * ganti dengan sistem VIP / database akun server kamu).
 *
 * Cara pakai:
 *   1. Pasang plugin samp-qris dan isi API key provider (Midtrans /
 *      Xendit) di konfigurasi plugin.
 *   2. Compile file ini dengan pawncc, pastikan qris.inc dan
 *      qris_textdraw.inc ada di folder include:
 *      pawncc donasi-qris.pwn -i../pawno/include
 *   3. Muat sebagai filterscript (atau salin isinya ke gamemode).
 *
 * Parsing command dilakukan manual di OnPlayerCommandText, jadi contoh
 * ini tidak butuh zcmd / sscanf / include command lain.
 */

#include <open.mp>
#include <qris>
/*
 * Opsional: mode samp-textdraw-streamer (nexquery). Panel QR memakai
 * dynamic textdraw; pembuatan panel tidak lagi terikat pool global,
 * tetapi panel yang sedang tampil tetap memakai textdraw asli selama
 * terlihat. Karena itu sesi panel QR dibatasi: secara bawaan hanya
 * 1 panel tampil bersamaan se-server (QRIS_TD_MAX_ACTIVE, bisa diset
 * 1-3 sebelum include qris_textdraw), pemain lain masuk antrean FIFO
 * dan panelnya tampil otomatis sesudah sesi aktif selesai. Kalau
 * pool textdraw global server tidak cukup untuk panel, pemain dapat
 * pesan error dan link QR cadangan di bawah ini yang dipakai.
 * Untuk mengaktifkan: pasang plugin textdraw-streamer di samping qris
 * (server.cfg: plugins qris textdraw-streamer, atau keduanya di
 * pawn.legacy_plugins open.mp), taruh textdraw-streamer.inc di folder
 * include, lalu hilangkan komentar dua baris di bawah ini. Urutan
 * include penting: textdraw-streamer SEBELUM qris_textdraw.
 */
// #define QRIS_USE_TEXTDRAW_STREAMER
// #include <textdraw-streamer>
#include <qris_textdraw> /* gambar QR di layar; harus sesudah qris.inc */

/* Warna pesan chat. */
#define COLOR_INFO    0x33CCFFAA
#define COLOR_SUKSES  0x00E676AA
#define COLOR_ERROR   0xFF5252AA
#define COLOR_KUNING  0xFFD740AA

/* QR donasi berlaku 15 menit, sesudah itu invoice kedaluwarsa. */
#define DONASI_EXPIRY_SECONDS 900

/*
 * Mapping invoice -> pemain + nominal.
 *
 * Callback QRIS memang membawa playerid, tapi mapping ini tetap disimpan
 * supaya kita tahu nominal yang dijanjikan saat invoice dibuat, bisa
 * menolak donasi kedua selagi satu invoice masih pending, dan bisa
 * mengabaikan notifikasi pembayaran ganda untuk invoice yang sama.
 *
 * Invoice id dari plugin diasumsikan di bawah MAX_DONASI_INVOICE. Kalau
 * suatu saat id-nya lebih besar, mapping tidak disimpan (ada peringatan
 * di log) dan callback tetap memakai playerid dari plugin.
 */
#define MAX_DONASI_INVOICE 2048

new g_InvoicePemain[MAX_DONASI_INVOICE] = { -1, ... }; /* invoiceid -> playerid, -1 = kosong */
new g_InvoiceNominal[MAX_DONASI_INVOICE];               /* invoiceid -> nominal (IDR) */
new g_DonasiAktif[MAX_PLAYERS];                         /* playerid -> invoiceid pending, 0 = tidak ada */

/* Contoh status VIP hasil donasi. Di server asli simpan ke database akun. */
new bool:g_PemainVIP[MAX_PLAYERS];
new g_TotalDonasi[MAX_PLAYERS]; /* total donasi terkonfirmasi per pemain (IDR) */

/* ------------------------------------------------------------------ */
/* Fungsi bantu                                                        */
/* ------------------------------------------------------------------ */

/* Format nominal jadi "10.000" (pemisah ribuan titik, gaya Indonesia). */
stock FormatRupiah(nominal, dest[], size = sizeof dest)
{
	new digit[16], jumlah = 0, nilai = nominal;

	if (nilai <= 0)
	{
		format(dest, size, "0");
		return 1;
	}

	/* Ambil digit dari belakang. */
	while (nilai > 0 && jumlah < sizeof digit)
	{
		digit[jumlah++] = '0' + (nilai % 10);
		nilai /= 10;
	}

	/* Susun kembali dari depan, sisipkan titik tiap 3 digit. */
	new pos = 0;
	for (new i = jumlah - 1; i >= 0 && pos < size - 1; i--)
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

/* Nama status invoice dalam Bahasa Indonesia, untuk pesan ke pemain. */
stock NamaStatus(status, dest[], size = sizeof dest)
{
	switch (status)
	{
		case QRIS_STATUS_PENDING:   format(dest, size, "menunggu pembayaran");
		case QRIS_STATUS_PAID:      format(dest, size, "sudah dibayar");
		case QRIS_STATUS_EXPIRED:   format(dest, size, "kedaluwarsa");
		case QRIS_STATUS_CANCELLED: format(dest, size, "dibatalkan");
		case QRIS_STATUS_FAILED:    format(dest, size, "gagal");
		case QRIS_STATUS_REFUNDED:  format(dest, size, "sudah di-refund");
		default:                    format(dest, size, "tidak diketahui");
	}
	return 1;
}

/*
 * Parse nominal dari teks sesudah command, manual tanpa sscanf.
 * Hanya menerima digit (spasi di awal/akhir ditoleransi), supaya input
 * seperti "10rb" atau "-5000" ditolak dengan pesan yang jelas.
 */
stock bool:ParseNominal(const text[], &nominal)
{
	new i = 0, nilai = 0;
	new bool:adaDigit = false, bool:terlaluBesar = false;

	while (text[i] == ' ') i++; /* lewati spasi di awal */

	while (text[i] >= '0' && text[i] <= '9')
	{
		adaDigit = true;
		if (nilai > QRIS_MAX_AMOUNT)
		{
			/* Tetap konsumsi digitnya, tapi jangan sampai overflow. */
			terlaluBesar = true;
		}
		else
		{
			nilai = (nilai * 10) + (text[i] - '0');
		}
		i++;
	}

	while (text[i] == ' ') i++; /* lewati spasi di akhir */

	if (!adaDigit || text[i] != '\0')
	{
		return false;
	}

	nominal = terlaluBesar ? (QRIS_MAX_AMOUNT + 1) : nilai;
	return true;
}

/* Simpan mapping invoice -> pemain + nominal. */
stock CatatInvoice(invoiceid, playerid, nominal)
{
	if (invoiceid > 0 && invoiceid < MAX_DONASI_INVOICE)
	{
		g_InvoicePemain[invoiceid] = playerid;
		g_InvoiceNominal[invoiceid] = nominal;
	}
	else
	{
		printf("[donasi-qris] PERINGATAN: invoice %d di luar jangkauan mapping (maks %d), mapping tidak disimpan.",
			invoiceid, MAX_DONASI_INVOICE - 1);
	}
	g_DonasiAktif[playerid] = invoiceid;
	return 1;
}

/* Hapus mapping invoice (sudah dibayar / kedaluwarsa / gagal / batal). */
stock LupakanInvoice(invoiceid)
{
	if (invoiceid > 0 && invoiceid < MAX_DONASI_INVOICE)
	{
		new playerid = g_InvoicePemain[invoiceid];
		if (playerid >= 0 && playerid < MAX_PLAYERS && g_DonasiAktif[playerid] == invoiceid)
		{
			g_DonasiAktif[playerid] = 0;
		}
		g_InvoicePemain[invoiceid] = -1;
		g_InvoiceNominal[invoiceid] = 0;
	}

	/* Jaga-jaga: bersihkan juga penanda pending pemain mana pun. */
	for (new i = 0; i < MAX_PLAYERS; i++)
	{
		if (g_DonasiAktif[i] == invoiceid)
		{
			g_DonasiAktif[i] = 0;
		}
	}
	return 1;
}

/* ------------------------------------------------------------------ */
/* Filterscript                                                        */
/* ------------------------------------------------------------------ */

public OnFilterScriptInit()
{
	print("[donasi-qris] Contoh donasi QRIS dimuat. Command: /donasi, /cekdonasi, /batalkandonasi");

	if (!QRIS_IsReady())
	{
		print("[donasi-qris] PERINGATAN: provider QRIS belum siap. Periksa API key di konfigurasi plugin samp-qris.");
	}
	return 1;
}

public OnPlayerConnect(playerid)
{
	g_DonasiAktif[playerid] = 0;
	g_PemainVIP[playerid] = false;
	g_TotalDonasi[playerid] = 0;
	return 1;
}

public OnPlayerDisconnect(playerid, reason)
{
	#pragma unused reason

	/*
	 * Pemain keluar selagi invoice pending: lupakan mapping-nya supaya
	 * pembayaran yang telat masuk tidak memberi VIP ke pemain lain yang
	 * kebetulan memakai playerid yang sama. Di server asli, catat
	 * pembayaran berdasarkan akun (reference), bukan playerid.
	 */
	if (g_DonasiAktif[playerid] != 0)
	{
		LupakanInvoice(g_DonasiAktif[playerid]);
	}
	g_PemainVIP[playerid] = false;
	g_TotalDonasi[playerid] = 0;
	return 1;
}

/* ------------------------------------------------------------------ */
/* Command                                                             */
/* ------------------------------------------------------------------ */

public OnPlayerCommandText(playerid, cmdtext[])
{
	new pesan[192], rupiah[24];

	/* /donasi [nominal] */
	new panjang = strlen(cmdtext);
	if (panjang >= 7 && !strcmp(cmdtext, "/donasi", true, 7) && (panjang == 7 || cmdtext[7] == ' '))
	{
		/* Satu invoice pending per pemain, supaya tidak bingung bayar yang mana. */
		if (g_DonasiAktif[playerid] != 0)
		{
			SendClientMessage(playerid, COLOR_KUNING,
				"[QRIS] Kamu masih punya invoice donasi yang belum dibayar.");
			SendClientMessage(playerid, COLOR_INFO,
				"[QRIS] Ketik /cekdonasi untuk melihat statusnya, atau /batalkandonasi untuk membatalkannya dulu.");
			return 1;
		}

		if (!QRIS_IsReady())
		{
			SendClientMessage(playerid, COLOR_ERROR,
				"[QRIS] Pembayaran QRIS sedang tidak tersedia, coba lagi nanti atau hubungi admin.");
			return 1;
		}

		new nominal;
		if (panjang <= 8 || !ParseNominal(cmdtext[8], nominal))
		{
			FormatRupiah(QRIS_MIN_AMOUNT, rupiah);
			format(pesan, sizeof pesan,
				"[QRIS] Cara pakai: /donasi [nominal]. Contoh: /donasi 10000 (minimal Rp%s).", rupiah);
			SendClientMessage(playerid, COLOR_INFO, pesan);
			return 1;
		}

		if (nominal < QRIS_MIN_AMOUNT || nominal > QRIS_MAX_AMOUNT)
		{
			new rupiahMaks[24];
			FormatRupiah(QRIS_MIN_AMOUNT, rupiah);
			FormatRupiah(QRIS_MAX_AMOUNT, rupiahMaks);
			format(pesan, sizeof pesan,
				"[QRIS] Nominal harus antara Rp%s sampai Rp%s.", rupiah, rupiahMaks);
			SendClientMessage(playerid, COLOR_ERROR, pesan);
			return 1;
		}

		/*
		 * Reference harus unik per invoice supaya pembayaran bisa
		 * dibedakan dan dicocokkan. Di sini: donasi_<playerid>_<waktu>.
		 * Di server asli pakai id akun pemain, bukan playerid.
		 */
		new reference[64];
		format(reference, sizeof reference, "donasi_%d_%d", playerid, gettime());

		new invoiceid = QRIS_CreateInvoice(playerid, nominal, reference,
			"Donasi server", DONASI_EXPIRY_SECONDS);

		if (invoiceid == QRIS_INVALID_INVOICE)
		{
			SendClientMessage(playerid, COLOR_ERROR,
				"[QRIS] Gagal membuat invoice donasi, coba lagi sebentar lagi.");
			return 1;
		}

		CatatInvoice(invoiceid, playerid, nominal);

		FormatRupiah(nominal, rupiah);
		format(pesan, sizeof pesan,
			"[QRIS] Membuat invoice donasi Rp%s, tunggu sebentar...", rupiah);
		SendClientMessage(playerid, COLOR_INFO, pesan);
		/* QR-nya sendiri dikirim ke pemain di OnQRISCreated(). */
		return 1;
	}

	/* /cekdonasi */
	if (!strcmp(cmdtext, "/cekdonasi", true))
	{
		new invoiceid = g_DonasiAktif[playerid];
		if (invoiceid == 0)
		{
			SendClientMessage(playerid, COLOR_KUNING,
				"[QRIS] Kamu tidak punya invoice donasi yang pending. Ketik /donasi [nominal] untuk membuat.");
			return 1;
		}

		/*
		 * Minta plugin mengecek status terbaru ke provider. Kalau
		 * ternyata sudah dibayar/kedaluwarsa, callback-nya (OnQRISPaid /
		 * OnQRIExpired / OnQRISStatusChange) yang akan memberi tahu.
		 */
		QRIS_CheckStatus(invoiceid);

		new status[32];
		NamaStatus(QRIS_GetStatus(invoiceid), status);
		format(pesan, sizeof pesan,
			"[QRIS] Status invoice donasimu saat ini: %s. Sedang dicek ulang ke provider...", status);
		SendClientMessage(playerid, COLOR_INFO, pesan);
		return 1;
	}

	/* /batalkandonasi */
	if (!strcmp(cmdtext, "/batalkandonasi", true))
	{
		new invoiceid = g_DonasiAktif[playerid];
		if (invoiceid == 0)
		{
			SendClientMessage(playerid, COLOR_KUNING,
				"[QRIS] Kamu tidak punya invoice donasi yang pending.");
			return 1;
		}

		if (QRIS_CancelInvoice(invoiceid))
		{
			/* Pembatalan manual tidak memicu hook auto-hide, jadi
			 * turunkan QR textdraw-nya sendiri. */
			QRIS_HideQRTextDraw(playerid);
			LupakanInvoice(invoiceid);
			SendClientMessage(playerid, COLOR_SUKSES,
				"[QRIS] Invoice donasi dibatalkan, QR-nya sudah tidak bisa dibayar.");
		}
		else
		{
			SendClientMessage(playerid, COLOR_ERROR,
				"[QRIS] Invoice tidak bisa dibatalkan (mungkin sudah dibayar/kedaluwarsa). Ketik /cekdonasi untuk memastikan.");
		}
		return 1;
	}

	return 0; /* bukan command kita, biar script lain yang menangani */
}

/* ------------------------------------------------------------------ */
/* Callback QRIS                                                       */
/* ------------------------------------------------------------------ */

/*
 * Invoice selesai dibuat (atau gagal dibuat). Di sinilah QR ditampilkan
 * ke pemain: digambar di layar sebagai textdraw (qris_textdraw.inc)
 * supaya bisa langsung di-scan, order_id untuk referensi, dan qr_url
 * (link gambar QR) tetap dikirim lewat chat sebagai cadangan.
 * (qr_string adalah payload mentah QRIS kalau kamu mau menggambar QR
 * sendiri dengan cara lain.)
 */
public OnQRISCreated(invoiceid, playerid, success, const order_id[], const qr_string[], const qr_url[])
{
	#pragma unused qr_string

	if (!success)
	{
		LupakanInvoice(invoiceid);
		if (IsPlayerConnected(playerid))
		{
			SendClientMessage(playerid, COLOR_ERROR,
				"[QRIS] Gagal membuat QR donasi, silakan coba /donasi lagi.");
		}
		return 1;
	}

	if (!IsPlayerConnected(playerid))
	{
		return 1; /* pemain sudah keluar; invoice akan kedaluwarsa sendiri */
	}

	new pesan[256], rupiah[24];
	new nominal = (invoiceid > 0 && invoiceid < MAX_DONASI_INVOICE)
		? g_InvoiceNominal[invoiceid] : QRIS_GetAmount(invoiceid);
	FormatRupiah(nominal, rupiah);

	format(pesan, sizeof pesan, "[QRIS] Invoice donasi Rp%s berhasil dibuat.", rupiah);
	SendClientMessage(playerid, COLOR_SUKSES, pesan);

	format(pesan, sizeof pesan, "[QRIS] Order ID: %s", order_id);
	SendClientMessage(playerid, COLOR_INFO, pesan);

	/*
	 * Gambar QR di tengah layar (320, 224), lebar panel 280 unit,
	 * dengan hitung mundur sesuai masa berlaku invoice. QR hilang
	 * sendiri saat dibayar/kedaluwarsa/gagal (hook di qris_textdraw.inc)
	 * atau saat hitung mundur habis. Return > 0 = panel tampil;
	 * QRIS_TD_QUEUED (-1) = sesi QR sedang dipakai pemain lain,
	 * panel tampil otomatis sesudah sesi itu selesai (pemain sudah
	 * diberi tahu include-nya); QRIS_TD_ERR_POOL (-2) = pool
	 * textdraw global tidak cukup (pemain sudah dapat pesan error);
	 * 0 = gagal lain. Untuk -2 dan 0 pemain memakai link di bawah.
	 */
	new jumlahTD = QRIS_ShowQRTextDraw(playerid, invoiceid,
		320.0, 224.0, 280.0, DONASI_EXPIRY_SECONDS);
	if (jumlahTD > 0)
	{
		SendClientMessage(playerid, COLOR_INFO,
			"[QRIS] Scan QR di layar kamu pakai aplikasi bank/e-wallet.");
	}
	else if (jumlahTD == QRIS_TD_QUEUED)
	{
		SendClientMessage(playerid, COLOR_INFO,
			"[QRIS] Atau langsung pakai link cadangan berikut ini tanpa menunggu:");
	}
	else
	{
		SendClientMessage(playerid, COLOR_KUNING,
			"[QRIS] QR di layar gagal ditampilkan, pakai link berikut ini:");
	}

	if (strlen(qr_url) > 0)
	{
		SendClientMessage(playerid, COLOR_INFO,
			"[QRIS] Cadangan: buka link berikut, lalu scan QRIS-nya pakai aplikasi bank/e-wallet kamu:");
		/*
		 * Catatan: chat SA-MP/open.mp memotong pesan di 144 karakter.
		 * Kalau URL provider kamu lebih panjang, tampilkan lewat dialog
		 * atau kirim ke Discord pemain, jangan lewat chat.
		 */
		SendClientMessage(playerid, COLOR_KUNING, qr_url);
	}
	else
	{
		SendClientMessage(playerid, COLOR_KUNING,
			"[QRIS] Link QR belum tersedia, ketik /cekdonasi sebentar lagi atau hubungi admin.");
	}

	format(pesan, sizeof pesan,
		"[QRIS] QR berlaku %d menit. Sesudah membayar, VIP aktif otomatis. Cek status: /cekdonasi",
		DONASI_EXPIRY_SECONDS / 60);
	SendClientMessage(playerid, COLOR_INFO, pesan);
	return 1;
}

/*
 * Pembayaran terkonfirmasi. INI momen memberi hadiah donasi - jangan
 * pernah memberi VIP hanya karena invoice dibuat atau pemain mengaku
 * sudah membayar.
 */
public OnQRISPaid(invoiceid, playerid, amount, const order_id[], const reference[])
{
	#pragma unused order_id, reference

	/*
	 * Anti notifikasi ganda: total donasi hanya ditambah kalau mapping
	 * invoice ini masih ada. Status VIP sendiri aman di-set berulang.
	 */
	new bool:mappingAda = (invoiceid > 0 && invoiceid < MAX_DONASI_INVOICE
		&& g_InvoicePemain[invoiceid] != -1);

	LupakanInvoice(invoiceid);

	if (!IsPlayerConnected(playerid))
	{
		/*
		 * Pemain sudah offline. Di server asli, simpan hak VIP-nya ke
		 * database berdasarkan reference/akun supaya tetap diterima
		 * saat dia login lagi.
		 */
		printf("[donasi-qris] Donasi Rp%d terkonfirmasi tapi pemain %d sudah offline (invoice %d).",
			amount, playerid, invoiceid);
		return 1;
	}

	g_PemainVIP[playerid] = true;
	if (mappingAda)
	{
		g_TotalDonasi[playerid] += amount;
	}

	new pesan[192], rupiah[24], rupiahTotal[24];
	FormatRupiah(amount, rupiah);
	FormatRupiah(g_TotalDonasi[playerid], rupiahTotal);

	format(pesan, sizeof pesan,
		"[QRIS] Pembayaran Rp%s diterima. Terima kasih sudah berdonasi!", rupiah);
	SendClientMessage(playerid, COLOR_SUKSES, pesan);

	format(pesan, sizeof pesan,
		"[QRIS] Status VIP kamu sekarang AKTIF. Total donasi kamu: Rp%s.", rupiahTotal);
	SendClientMessage(playerid, COLOR_SUKSES, pesan);
	return 1;
}

/* Invoice kedaluwarsa tanpa dibayar. */
public OnQRIExpired(invoiceid, playerid, const order_id[])
{
	#pragma unused order_id

	LupakanInvoice(invoiceid);

	if (IsPlayerConnected(playerid))
	{
		SendClientMessage(playerid, COLOR_KUNING,
			"[QRIS] Invoice donasimu kedaluwarsa dan QR-nya tidak bisa dibayar lagi.");
		SendClientMessage(playerid, COLOR_INFO,
			"[QRIS] Ketik /donasi [nominal] kalau mau membuat invoice baru.");
	}
	return 1;
}

/* Pembuatan/pembayaran invoice gagal. */
public OnQRISFailed(invoiceid, playerid, const order_id[], const reason[])
{
	#pragma unused order_id

	printf("[donasi-qris] Invoice %d gagal: %s", invoiceid, reason);
	LupakanInvoice(invoiceid);

	if (IsPlayerConnected(playerid))
	{
		new pesan[192];
		format(pesan, sizeof pesan, "[QRIS] Donasi gagal diproses: %s", reason);
		SendClientMessage(playerid, COLOR_ERROR, pesan);
		SendClientMessage(playerid, COLOR_INFO,
			"[QRIS] Silakan coba lagi dengan /donasi [nominal], atau hubungi admin kalau terus gagal.");
	}
	return 1;
}

/*
 * Semua perubahan status lewat sini, termasuk yang juga memicu
 * OnQRISPaid / OnQRIExpired. Contoh ini hanya mencatatnya ke log;
 * pemberian VIP tetap hanya di OnQRISPaid supaya tidak dobel.
 */
public OnQRISStatusChange(invoiceid, playerid, old_status, new_status, const order_id[])
{
	new statusLama[32], statusBaru[32];
	NamaStatus(old_status, statusLama);
	NamaStatus(new_status, statusBaru);
	printf("[donasi-qris] Invoice %d (order %s, pemain %d): %s -> %s",
		invoiceid, order_id, playerid, statusLama, statusBaru);
	return 1;
}

/*
 * Callback opsional qris_textdraw.inc: panel antrean akhirnya tampil,
 * antrean kedaluwarsa, atau pool textdraw tidak cukup. Di contoh ini
 * cukup beri tahu pemain; link cadangan sudah dikirim saat invoice
 * dibuat, jadi tidak ada yang perlu dilakukan untuk dua yang terakhir
 * selain pesan (yang pertama sudah dikirim include-nya sendiri untuk
 * kasus pool; di sini kita tambahkan pengingat link).
 */
public OnQRISQRTextDrawShown(playerid, invoiceid, draws)
{
	#pragma unused invoiceid, draws
	SendClientMessage(playerid, COLOR_INFO,
		"[QRIS] Giliran kamu: scan QR di layar pakai aplikasi bank/e-wallet.");
	return 1;
}

public OnQRISQRTextDrawQueueExpired(playerid, invoiceid)
{
	#pragma unused invoiceid
	SendClientMessage(playerid, COLOR_KUNING,
		"[QRIS] Antrean QR selesai tanpa panel; pakai link QR cadangan dari chat di atas.");
	return 1;
}

public OnQRISQRTextDrawPoolError(playerid, invoiceid)
{
	#pragma unused invoiceid
	SendClientMessage(playerid, COLOR_KUNING,
		"[QRIS] Pakai link QR cadangan dari chat di atas untuk membayar.");
	return 1;
}
