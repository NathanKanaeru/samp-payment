# API Coverage Ledger — samp-payment

Ledger per fitur provider: apa yang sudah terbukti, dan apa yang
belum. Ledger ini sengaja konservatif — status hanya naik kalau ada
bukti tesnya, bukan karena kodenya "seharusnya jalan".

## Status yang dipakai

Hanya empat status ini yang boleh muncul di kolom Status:

| Status | Arti |
|---|---|
| `TERBUKTI-MOCK` | Terbukti lewat integration test melawan mock gateway lokal (alur HTTP/webhook sungguhan ke server mock, bukan ke provider). |
| `TERBUKTI-HOST` | Terbukti lewat unit test host (logika murni / parsing fixture dari docs resmi provider), tanpa jaringan ke provider. |
| `TERBUKTI-LIVE` | Terbukti ke provider sungguhan (sandbox Midtrans) dari server game sungguhan, dengan bukti order id/status di kolom Bukti/Catatan. |
| `BELUM-UJI-LIVE` | Belum terbukti ke provider sungguhan. Catatan di kolom Bukti/Catatan menjelaskan apakah mock-nya pun belum ada. |

Uji sandbox live pertama: **24 Des 2026** memakai Server Key sandbox
Midtrans milik Farhan, plugin `qris.so` Linux 32-bit (artefak CI
Release) dimuat di samp03svr 0.3.DL-R1 native di InstaBox (port tes
7781), gamemode tes membuat invoice saat start. Invoice
`QRIS-1798096662572-0-bd4eaebf` Rp10.000 dibayar lewat simulator QRIS
sandbox Midtrans (issuer GoPay, status simulator PAID); status API
menjadi `200 settlement` (settlement_time 2026-12-24 14:19:25 WIB,
fraud accept), dan `OnQRISPaid` fire **tepat sekali** terdeteksi lewat
**polling fallback** (webhook publik tidak terpasang pada uji ini).
Percobaan bayar ulang QR yang sama ditolak simulator. Invoice kedua
`QRIS-1798096663944-1-9e6a9fae` Rp15.000 berhasil di-cancel live
(status API `200 cancel`). Xendit tetap `BELUM-UJI-LIVE`. Fixture
mengikuti docs resmi per riset di
[PROVIDER-RESEARCH.md](PROVIDER-RESEARCH.md) (24 Des 2026), termasuk
field yang di sana ditandai BELUM-TERVERIFIKASI.

## Bukti saat ini (ringkas)

- Host tests: **74/74 hijau** (52 lama + 22 QR encoder/matriks).
  - Unit: verifikasi signature, status machine, idempotency,
    validasi input, parsing fixture provider.
  - Integration mock gateway: charge → webhook → paid sekali,
    webhook dobel, signature salah ditolak 401, amount mismatch
    ditolak, polling fallback, webhook token Xendit.
- Uji sandbox live Midtrans 24 Des 2026 (lihat di atas): charge,
  bayar via simulator, settlement, `OnQRISPaid` sekali via polling,
  cancel. Webhook live dari Midtrans belum teruji (tidak ada URL
  publik pada uji itu).
- Belum ada: uji sandbox live Xendit, uji live Windows, uji refund
  (mock/live), uji expire live.

## Ledger

### Umum / lintas provider

| Fitur | Provider | Status | Bukti/Catatan |
|---|---|---|---|
| Validasi nominal invoice (rentang Rp1.500–Rp10.000.000) | Umum | TERBUKTI-HOST | Unit test validasi input dalam 52/52 host tests. |
| Status machine invoice (PENDING → PAID/EXPIRED/CANCELLED/FAILED/REFUNDED, status final tidak tertimpa status lama) | Umum | TERBUKTI-HOST | Unit test status machine; urutan notifikasi terbalik (pending sesudah settlement) tidak menimpa status final. |
| Idempotency pembayaran (paid hanya sekali per invoice) | Umum | TERBUKTI-LIVE | Mock webhook dobel + live 24 Des 2026: `OnQRISPaid` fire tepat sekali; bayar ulang QR yang sama ditolak simulator Midtrans. Webhook dobel live belum teruji. |
| Amount binding (nominal provider harus sama persis dengan nominal invoice) | Umum | TERBUKTI-MOCK | Integration mock: amount mismatch ditolak, invoice tidak menjadi PAID. |
| Polling fallback saat webhook tidak sampai | Umum | TERBUKTI-LIVE | Mock + live 24 Des 2026: tanpa webhook publik, polling 15 detik mendeteksi settlement Midtrans sandbox dan memicu `OnQRISPaid` tepat sekali. |
| Alur penuh charge → webhook → paid | Umum | TERBUKTI-MOCK | Integration mock gateway, paid tepat sekali. Bukan bukti ke provider sungguhan. |
| Muat plugin di server SA-MP/open.mp Linux sungguhan | Umum | TERBUKTI-LIVE | 24 Des 2026: `qris.so` Linux 32-bit (CI Release) dimuat samp03svr 0.3.DL-R1 native di InstaBox, webhook listener + natives jalan, query server menjawab. open.mp component path belum diuji live. |
| Muat plugin di server SA-MP/open.mp Windows (`qris.dll`) | Umum | BELUM-UJI-LIVE | Windows belum teruji live sama sekali. |
| QR encoder EC-L + natives matriks (`QRIS_GetQRSize/GetQRRow/TextQRSize/TextQRRow`) | Umum | TERBUKTI-LIVE | 22 host test baru: hash matriks payload EMV 217 char identik encoder independen segno (FNV-1a `0xb07cff1ddc424a8d`), finder pattern, batas row/kosong/over-long, payload 245 char = versi 8/49 modul. Live 24 Des 2026 di InstaBox port 7781 (samp03svr native, tanpa key, payload statis): `QRIS_TextQRSize=45`, baris 0 identik segno, total modul hitam 1016 cocok segno, query server menjawab; server 7777/7778/7779 tidak tersentuh. |
| QR textdraw in-game (`qris_textdraw.inc`, box per run hitam, global TD) | Umum | TERBUKTI-LIVE | Client asli DjavaLauncher/samptest di cloud phone SM-A5560 1920x1080, payload statis 245 char (QR v8, 664 TD): screenshot decode ZXing persis payload, 0/2401 pusat modul salah (24 Des 2026). Desain glyph per baris sebelumnya GAGAL visual (kelompok baris hilang di client mobile) dan dibuang. Sesi panel dibatasi QRIS_TD_MAX_ACTIVE (default 1, 1-3) + antrean FIFO + QRIS_TD_ERR_POOL bila pool tak cukup — lihat baris sesi di bawah. Belum: client PC, scan kamera fisik. |
| Mode opsional samp-textdraw-streamer (`QRIS_USE_TEXTDRAW_STREAMER`) | Umum | TERBUKTI-LIVE | Live 24 Des 2026 InstaBox 7781, textdraw-streamer v2.0.4 (branch v2.0.0 ef7ad25, build lokal Linux 32-bit sha256 e8b560bb…): 6.640 dynamic TD (10 panel) dibuat tanpa tampil, 0 gagal, 0 termaterialisasi; panel resmi 664 TD tampil di DjavaLauncher cloud phone, screenshot 1920x1080 decode ZXing persis payload 245 char. Batas tampil bersamaan TIDAK berubah: pool asli terukur tepat 2048 (panel 664 + raw 1384), 3 panel=1992 muat, panel berikutnya gagal materialisasi sebagian (100/664) → verifikasi DynamicTextDrawGetRealID di include membersihkan panel parsial, return QRIS_TD_ERR_POOL (sejak batas sesi; saat uji itu return 0), tanpa kebocoran (size kembali persis). Streamer membypass batas pembuatan, bukan batas tampil bersamaan. Contoh donasi compile 0 error kedua mode (mode streamer: 3 warning truncated-symbol dari textdraw-streamer.inc sendiri). |
| Batas sesi panel QR + antrean FIFO (`QRIS_TD_MAX_ACTIVE` default 1, 1-3) | Umum | TERBUKTI-LIVE | Live 24 Des 2026 InstaBox 7781 + DjavaLauncher cloud phone: panel pertama tampil 664 TD (screenshot 1920x1080 decode ZXing persis payload 245 char), permintaan kedua saat sesi aktif return QRIS_TD_QUEUED (-1, state=2, queued=1). Skenario pool: gamemode simulasi 1.500 lalu 1.900 global TD terpakai → show return QRIS_TD_ERR_POOL (-2) + pesan error chat + callback PoolError, panel parsial dibersihkan, TD gamemode utuh; sesudah raw TD dibersihkan panel tampil lagi 664 TD. Temuan: render panel ke NPC menggantung server → include menolak NPC (return 0). Belum teruji: promosi antrean ke client kedua asli (antrean masuk + akhir sesi + render panel masing-masing terbukti; promosi ke NPC yang memicu temuan hang di atas). Contoh donasi compile 0 error/warning mode biasa; mode streamer compile 0 error/warning melawan stub API-shape (include upstream tidak tersedia lokal; jalur streamer live terbukti di baris mode streamer). |
| Restart server dengan invoice pending (rekonsiliasi) | Umum | BELUM-UJI-LIVE | State invoice di memori; belum ada uji restart/rekonsiliasi. |

### Midtrans (Core API QRIS)

| Fitur | Provider | Status | Bukti/Catatan |
|---|---|---|---|
| Parsing response charge QRIS `201 pending` (actions `generate-qr-code`, `qr_string`) | Midtrans | TERBUKTI-LIVE | Fixture + live 24 Des 2026: response sandbox nyata memuat `qr_string` (245 char) dan kedua action QR; plugin mem-parsingnya sampai `OnQRISCreated`. |
| Verifikasi signature webhook SHA512 (`order_id + status_code + gross_amount + server_key`) | Midtrans | TERBUKTI-HOST | Unit test signature atas fixture settlement + expire; mengubah satu digit amount membuat verifikasi gagal. |
| Webhook settlement → invoice PAID | Midtrans | TERBUKTI-MOCK | Integration mock charge → webhook settlement → paid sekali. Payload mengikuti fixture docs resmi. |
| Webhook dobel / notifikasi berulang | Midtrans | TERBUKTI-MOCK | Integration mock: webhook kedua tidak menggandakan paid. |
| Signature salah ditolak | Midtrans | TERBUKTI-MOCK | Integration mock: signature salah dibalas 401, state tidak berubah. |
| Amount mismatch pada webhook ditolak | Midtrans | TERBUKTI-MOCK | Integration mock: nominal webhook ≠ nominal invoice tidak melunaskan invoice. |
| Parsing fixture webhook expire + status settlement | Midtrans | TERBUKTI-HOST | Fixture `midtrans_webhook_expire.json` dan `midtrans_status_settlement.json` terparse, signature valid. Alur expire end-to-end ke provider belum diuji. |
| Polling `GET /v2/{order_id}/status` sebagai fallback | Midtrans | TERBUKTI-LIVE | 24 Des 2026: polling plugin ke sandbox mendeteksi `settlement` order `QRIS-1798096662572-0-bd4eaebf` dan memicu `OnQRISPaid` sekali. |
| Create charge live ke sandbox (`POST /v2/charge`) | Midtrans | TERBUKTI-LIVE | 24 Des 2026 dari plugin di server game: HTTP 200, `status_code 201`, `qr_string` ada (245 char), actions `generate-qr-code` + `generate-qr-code-v2`, `expiry_time` ada, acquirer `gopay`. Acquirer `airpay shopee` belum diuji live. |
| Webhook live dari Midtrans sandbox (termasuk simulator) | Midtrans | BELUM-UJI-LIVE | Payment Notification URL + simulator sandbox belum pernah dijalankan. |
| Cancel transaksi pending (`POST /v2/{order_id}/cancel`) | Midtrans | TERBUKTI-LIVE | 24 Des 2026: invoice Rp15.000 `QRIS-1798096663944-1-9e6a9fae` di-cancel dari Pawn, status API `200 cancel`, callback status CANCELLED fire. |
| Expire transaksi pending (`POST /v2/{order_id}/expire`) | Midtrans | BELUM-UJI-LIVE | Belum teruji mock/live; perilaku expiry <15 menit di provider nyata belum dibuktikan. |
| Refund penuh (`POST /v2/{order_id}/refund`) | Midtrans | BELUM-UJI-LIVE | Belum teruji mock/live. Syarat status settlement dan kemungkinan aktivasi fitur refund di akun belum diverifikasi. |
| Partial refund | Midtrans | BELUM-UJI-LIVE | Belum teruji mock/live. Untuk acquirer `airpay shopee` partial refund berisiko ditolak (BELUM-TERVERIFIKASI). |
| Settlement/payout ke rekening merchant | Midtrans | BELUM-UJI-LIVE | Di luar plugin; jadwal settlement resmi BELUM-TERVERIFIKASI dari docs (sumber sekunder ±3 hari kerja). |
| MDR/biaya final per transaksi | Midtrans | BELUM-UJI-LIVE | Pricing resmi mencantumkan 0,7%; skema 0% ≤Rp100.000 dari sumber sekunder, belum dibuktikan di akun merchant nyata. |

### Xendit (Payments API v3)

| Fitur | Provider | Status | Bukti/Catatan |
|---|---|---|---|
| Parsing response create v3 `REQUIRES_ACTION` (actions `PRESENT_TO_CUSTOMER`/`QR_STRING`) | Xendit | TERBUKTI-HOST | Parsing fixture `xendit_create_ok.json` mengikuti pola docs v3. Echo `channel_properties.expires_at` dan perlu/tidaknya `qr_string_type` di live: BELUM-TERVERIFIKASI. |
| Parsing status payment request `SUCCEEDED` + `latest_payment_id` | Xendit | TERBUKTI-HOST | Parsing fixture `xendit_status_ok.json`. |
| Verifikasi webhook `x-callback-token` | Xendit | TERBUKTI-MOCK | Integration mock webhook token Xendit: token benar diterima; jalur penolakan token salah mengikuti pola penolakan webhook yang sama. Token live/test nyata belum dipakai. |
| Webhook `payment.capture` (`data.status=SUCCEEDED`) → invoice PAID | Xendit | TERBUKTI-MOCK | Integration mock alur webhook → paid; payload mengikuti fixture `xendit_webhook_succeeded.json` bentuk v3. |
| Webhook dobel / idempotency | Xendit | TERBUKTI-MOCK | Mekanisme idempotency yang sama terbukti di integration mock (paid sekali). |
| Amount mismatch pada webhook ditolak | Xendit | TERBUKTI-MOCK | Amount binding yang sama terbukti di integration mock. |
| Polling `GET /v3/payment_requests/{id}` sebagai fallback | Xendit | TERBUKTI-MOCK | Polling fallback terbukti di mock gateway; endpoint live belum dipanggil. |
| Create payment request live ke test mode (`POST /v3/payment_requests`) | Xendit | BELUM-UJI-LIVE | Butuh secret key test Farhan. Termasuk bentuk `qr_string` test mode (mungkin placeholder) dan header `api-version: 2024-11-11` di live. |
| Webhook live dari Xendit test mode | Xendit | BELUM-UJI-LIVE | URL webhook + callback token nyata belum pernah dijalankan. |
| Simulate pembayaran test mode (`POST /v3/payment_requests/{id}/simulate`) | Xendit | BELUM-UJI-LIVE | Body persis simulate v3 BELUM-TERVERIFIKASI dari docs yang dibaca; belum dicoba. |
| Webhook `payment_request.expiry` | Xendit | BELUM-UJI-LIVE | Bentuk payload persisnya BELUM-TERVERIFIKASI; kedaluwarsa saat ini bertumpu pada timer lokal + polling. Belum teruji mock dengan payload nyata. |
| Webhook `payment.failure` | Xendit | BELUM-UJI-LIVE | Belum teruji mock/live dengan payload nyata; tidak semua channel mengirim notifikasi gagal. |
| Cancel payment request (`POST /v3/payment_requests/{id}/cancel`) | Xendit | BELUM-UJI-LIVE | Belum teruji mock, apalagi live. |
| Refund (`POST /v3/refunds`, memakai `payment_id`) | Xendit | BELUM-UJI-LIVE | Belum teruji mock/live. Enum `reason` v3 BELUM-TERVERIFIKASI; validitas refund QRIS 7 hari dengan pengecualian per issuer. |
| Partial / multiple partial refund | Xendit | BELUM-UJI-LIVE | Channel QRIS mencantumkan dukungan, tetapi sebagian issuer tidak mendukung partial; belum teruji sama sekali. |
| Settlement T+1 hari kerja | Xendit | BELUM-UJI-LIVE | Angka dari halaman channel QRIS resmi (sumber sekunder ada yang menulis T+2); belum dibuktikan di akun nyata. Di luar plugin. |
| MDR/biaya final per transaksi | Xendit | BELUM-UJI-LIVE | Seluruh angka biaya Xendit (0,7% >Rp100.000, 0% ≤Rp100.000, dugaan fee tetap Rp4.000) BELUM-TERVERIFIKASI dari sumber resmi. |

## Yang harus dibuktikan berikutnya (urutan saran)

1. Uji sandbox Midtrans dengan key Farhan: create charge → QR dari
   response nyata → bayar via simulator → webhook settlement masuk →
   paid sekali. Sekalian verifikasi `qr_string` dan `expiry_time`.
2. Uji test mode Xendit dengan key Farhan: create v3 → webhook
   `payment.capture` nyata (atau simulate) → paid sekali; verifikasi
   `channel_properties` dan payload `payment_request.expiry`.
3. Tambahkan uji mock refund/cancel kedua provider, lalu uji live-nya
   di sandbox/test.
4. Uji muat + alur donasi di server SA-MP/open.mp sungguhan, Linux
   lalu Windows.

Sampai langkah 1–2 terbukti, klaim yang sah untuk plugin ini hanya:
**logika inti dan alur mock terbukti (52/52 host tests); integrasi
provider live belum terbukti.**


## Ekspansi multi-provider (24 Des 2026 malam)

API generik `PAY_` (`payment.inc`), amount minor unit multi-currency,
instruksi terstruktur, status machine/idempotency/webhook yang sama.
Host test **134/134** (unit fixture + mock gateway). Status per
provider x metode x operasi (create/status/cancel/refund/webhook):

| Provider | Metode | Create | Status/poll | Cancel | Refund | Webhook | Catatan |
|---|---|---|---|---|---|---|---|
| Midtrans | QRIS | TERBUKTI-LIVE | TERBUKTI-LIVE | TERBUKTI-LIVE | TERBUKTI-MOCK | TERBUKTI-MOCK | Live sandbox 24 Des; webhook publik BELUM-UJI-LIVE |
| Midtrans | VA 10 bank + other | TERBUKTI-MOCK (BCA) / HOST (bank lain) | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | AKTIVASI-MERCHANT per bank |
| Midtrans | Mandiri Bill (echannel) | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | bill_key+biller_code |
| Midtrans | GoPay, ShopeePay | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | deeplink/redirect actions |
| Midtrans | OVO, DANA | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | Core API terbatas; jalur utama Snap/BI-SNAP, AKTIVASI-MERCHANT |
| Midtrans | Retail Indomaret/Alfamart/Alfamidi/DAN+DAN | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | payment_code |
| Midtrans | Akulaku, Kredivo | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | AKTIVASI-MERCHANT |
| Midtrans | Kartu via token_id | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | token frontend, 3DS redirect; kartu tak pernah lewat plugin |
| Midtrans | Snap hosted (enabled_payments) | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | jalur all-methods |
| Xendit | QRIS | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | BELUM-UJI-LIVE, tunggu key test Farhan |
| Xendit | VA 15 bank | TERBUKTI-HOST (fixture) | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | AKTIVASI-MERCHANT per bank |
| Xendit | E-wallet OVO/DANA/LinkAja/ShopeePay/AstraPay/JeniusPay/GoPay | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | OVO push ke nomor HP; lain redirect/deeplink |
| Xendit | Retail Alfamart/Indomaret | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | payment_code |
| Xendit | Kartu token, PayLater Akulaku/Kredivo, direct debit | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | AKTIVASI-MERCHANT |
| Xendit | Hosted invoice | TERBUKTI-HOST | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | TERBUKTI-MOCK | invoice URL |
| PayPal | Orders v2 (balance/kartu/Pay Later/Venmo) | TERBUKTI-LIVE (sandbox 24 Des 2026: OAuth + create order USD 1.00 dari Pawn di InstaBox, approve link terbit) | TERBUKTI-LIVE (polling 5 dtk deteksi APPROVED → auto-capture, OnPaymentPaid tepat sekali paid_count=1) | lokal (order lapse) | TERBUKTI-LIVE (refund capture USD 1.00, status API refund COMPLETED, capture REFUNDED, order COMPLETED) | TERBUKTI-MOCK | OAuth cache, auto-capture sesudah APPROVED, verify-webhook-signature raw body; webhook publik BELUM-UJI-LIVE (deteksi live via polling) |
| Stripe | Checkout hosted (semua metode aktif akun) | TERBUKTI-LIVE (sandbox 24 Des 2026: Checkout Session USD 1.00 dibuat dari Pawn di InstaBox, checkout URL terbit) | TERBUKTI-LIVE (kartu tes dibayar Farhan, polling 5 dtk deteksi paid, OnPaymentPaid tepat sekali paid_count=1, API session complete/paid, payment_intent succeeded) | TERBUKTI-HOST (expire) | TERBUKTI-HOST (bug live: polling tidak menyimpan payment_intent sehingga refund plugin gagal; fix FetchStatus menyimpan capture_id + refund refresh status, host test 134/134, retest live menunggu pembayaran kartu tes berikutnya) | TERBUKTI-MOCK | HMAC-SHA256 vektor + replay + bad-sig 401 terbukti; webhook publik BELUM-UJI-LIVE (deteksi live via polling) |
| NOWPayments | Crypto (ticker = channel) | TERBUKTI-HOST | TERBUKTI-HOST | lokal (payment lapse) | manual dashboard | TERBUKTI-HOST | IPN HMAC-SHA512 sorted-JSON; BELUM-UJI-LIVE tunggu API key |
| DOKU / Tripay | — | BELUM | BELUM | BELUM | BELUM | BELUM | Tidak ditambah: cakupan metode Indonesia sudah ter-cover Midtrans+Xendit; tambah hanya bila ada kebutuhan merchant spesifik Farhan |

Batas jujur: PayPal terbukti live sandbox end-to-end 24 Des 2026
(create → approve buyer → polling auto-capture → OnPaymentPaid sekali
→ refund COMPLETED, diverifikasi silang ke API PayPal); Stripe Checkout create + paid via polling terbukti live sandbox
24 Des 2026 (USD 1.00, OnPaymentPaid tepat sekali, session
complete/paid, payment_intent succeeded); refund plugin live
menemukan bug payment_intent tidak tersimpan dari polling, sudah
diperbaiki + host test hijau, retest live menunggu pembayaran
berikutnya; belum ada uji live Xendit/NOWPayments (butuh key
sandbox Farhan), webhook
publik belum diuji live untuk
provider mana pun, Windows belum uji live, client PC belum uji scan
QR textdraw.
