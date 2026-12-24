# API Coverage Ledger — samp-qris

Ledger per fitur provider: apa yang sudah terbukti, dan apa yang
belum. Ledger ini sengaja konservatif — status hanya naik kalau ada
bukti tesnya, bukan karena kodenya "seharusnya jalan".

## Status yang dipakai

Hanya tiga status ini yang boleh muncul di kolom Status:

| Status | Arti |
|---|---|
| `TERBUKTI-MOCK` | Terbukti lewat integration test melawan mock gateway lokal (alur HTTP/webhook sungguhan ke server mock, bukan ke provider). |
| `TERBUKTI-HOST` | Terbukti lewat unit test host (logika murni / parsing fixture dari docs resmi provider), tanpa jaringan ke provider. |
| `BELUM-UJI-LIVE` | Belum terbukti ke provider sungguhan. Catatan di kolom Bukti/Catatan menjelaskan apakah mock-nya pun belum ada. |

Tidak ada status "terbukti live" di ledger ini karena memang belum
ada uji sandbox live: itu butuh key Midtrans/Xendit milik owner
(Farhan), yang belum dipakai untuk pengujian. Fixture mengikuti docs
resmi per riset di [PROVIDER-RESEARCH.md](PROVIDER-RESEARCH.md)
(24 Des 2026), termasuk field yang di sana ditandai
BELUM-TERVERIFIKASI.

## Bukti saat ini (ringkas)

- Host tests: **52/52 hijau**.
  - Unit: verifikasi signature, status machine, idempotency,
    validasi input, parsing fixture provider.
  - Integration mock gateway: charge → webhook → paid sekali,
    webhook dobel, signature salah ditolak 401, amount mismatch
    ditolak, polling fallback, webhook token Xendit.
- Belum ada: uji sandbox live (butuh key Farhan), uji live Windows,
  uji mock refund/cancel.

## Ledger

### Umum / lintas provider

| Fitur | Provider | Status | Bukti/Catatan |
|---|---|---|---|
| Validasi nominal invoice (rentang Rp1.500–Rp10.000.000) | Umum | TERBUKTI-HOST | Unit test validasi input dalam 52/52 host tests. |
| Status machine invoice (PENDING → PAID/EXPIRED/CANCELLED/FAILED/REFUNDED, status final tidak tertimpa status lama) | Umum | TERBUKTI-HOST | Unit test status machine; urutan notifikasi terbalik (pending sesudah settlement) tidak menimpa status final. |
| Idempotency pembayaran (paid hanya sekali per invoice) | Umum | TERBUKTI-MOCK | Unit idempotency + integration mock: webhook dobel tidak menggandakan `OnQRISPaid`. |
| Amount binding (nominal provider harus sama persis dengan nominal invoice) | Umum | TERBUKTI-MOCK | Integration mock: amount mismatch ditolak, invoice tidak menjadi PAID. |
| Polling fallback saat webhook tidak sampai | Umum | TERBUKTI-MOCK | Integration mock: status terkonfirmasi lewat polling tanpa webhook. Interval nyata ke provider live belum diuji. |
| Alur penuh charge → webhook → paid | Umum | TERBUKTI-MOCK | Integration mock gateway, paid tepat sekali. Bukan bukti ke provider sungguhan. |
| Muat plugin di server SA-MP/open.mp Linux sungguhan | Umum | BELUM-UJI-LIVE | Belum ada catatan uji muat di server live dalam bukti saat ini; host tests tidak memuat plugin ke server game. |
| Muat plugin di server SA-MP/open.mp Windows (`qris.dll`) | Umum | BELUM-UJI-LIVE | Windows belum teruji live sama sekali. |
| Restart server dengan invoice pending (rekonsiliasi) | Umum | BELUM-UJI-LIVE | State invoice di memori; belum ada uji restart/rekonsiliasi. |

### Midtrans (Core API QRIS)

| Fitur | Provider | Status | Bukti/Catatan |
|---|---|---|---|
| Parsing response charge QRIS `201 pending` (actions `generate-qr-code`, `qr_string`) | Midtrans | TERBUKTI-HOST | Parsing fixture `midtrans_charge_ok.json` dari bentuk docs resmi. Apakah `qr_string` selalu ada di response live: BELUM-TERVERIFIKASI (docs QRIS tidak mencantumkannya, docs GoPay QRIS POS menunjukkannya). |
| Verifikasi signature webhook SHA512 (`order_id + status_code + gross_amount + server_key`) | Midtrans | TERBUKTI-HOST | Unit test signature atas fixture settlement + expire; mengubah satu digit amount membuat verifikasi gagal. |
| Webhook settlement → invoice PAID | Midtrans | TERBUKTI-MOCK | Integration mock charge → webhook settlement → paid sekali. Payload mengikuti fixture docs resmi. |
| Webhook dobel / notifikasi berulang | Midtrans | TERBUKTI-MOCK | Integration mock: webhook kedua tidak menggandakan paid. |
| Signature salah ditolak | Midtrans | TERBUKTI-MOCK | Integration mock: signature salah dibalas 401, state tidak berubah. |
| Amount mismatch pada webhook ditolak | Midtrans | TERBUKTI-MOCK | Integration mock: nominal webhook ≠ nominal invoice tidak melunaskan invoice. |
| Parsing fixture webhook expire + status settlement | Midtrans | TERBUKTI-HOST | Fixture `midtrans_webhook_expire.json` dan `midtrans_status_settlement.json` terparse, signature valid. Alur expire end-to-end ke provider belum diuji. |
| Polling `GET /v2/{order_id}/status` sebagai fallback | Midtrans | TERBUKTI-MOCK | Polling fallback terbukti di mock gateway; endpoint live belum dipanggil. |
| Create charge live ke sandbox (`POST /v2/charge`) | Midtrans | BELUM-UJI-LIVE | Butuh Server Key sandbox Farhan. Termasuk verifikasi `qr_string`, `expiry_time`, dan acquirer `gopay`/`airpay shopee` di response nyata. |
| Webhook live dari Midtrans sandbox (termasuk simulator) | Midtrans | BELUM-UJI-LIVE | Payment Notification URL + simulator sandbox belum pernah dijalankan. |
| Cancel transaksi pending (`POST /v2/{order_id}/cancel`) | Midtrans | BELUM-UJI-LIVE | Belum teruji mock, apalagi live. |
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
