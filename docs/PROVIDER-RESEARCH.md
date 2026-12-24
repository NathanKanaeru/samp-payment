# Provider Research — QRIS (Midtrans & Xendit)

Riset docs resmi per 2026-12-24 untuk plugin samp-qris. Sumber utama:
docs.midtrans.com, docs.xendit.co, archive.developers.xendit.co (legacy),
midtrans.com/pricing. Field yang tidak terverifikasi dari docs resmi ditandai
**BELUM-TERVERIFIKASI**. Angka pricing yang hanya dari sumber sekunder
ditandai sebagai sekunder.

## Ringkasan keputusan

| Provider | Jalur yang dipakai plugin | Alasan singkat |
|---|---|---|
| Midtrans | Core API `POST /v2/charge`, `payment_type=qris` | Jalur QRIS Core API yang didokumentasikan Midtrans saat ini (di luar SNAP BI). |
| Xendit | **Payments API v3** `POST /v3/payment_requests`, `type=PAY`, `channel_code=QRIS` | Xendit secara eksplisit menyuruh migrasi dari direct per-channel (`/qr_codes`) dan Payment API v2 (`POST /payment_requests` + `payment_method`) ke v3. Lihat §2.1. |

Catatan penting soal nama-nama lama yang sering muncul di tutorial:

- Xendit `payment_method: {type: "QRIS"}`, `actions.qr_checkout_string`,
  status `PENDING`, webhook `payment_request.succeeded` /
  `payment_request.expired` adalah bentuk **Payment API v2 / tutorial lama**,
  bukan bentuk v3 saat ini. Di v3: `channel_code`, `actions[]`
  (`PRESENT_TO_CUSTOMER`/`QR_STRING`), status `REQUIRES_ACTION`,
  webhook `payment.capture` / `payment.failure` / `payment_request.expiry`.
- Xendit `POST /qr_codes` (`reference_id`/`external_id`, `type=DYNAMIC`,
  `qr_string`, webhook `qr.payment`) adalah **direct per-channel legacy**.
- Midtrans juga punya jalur SNAP BI (`/{version}/qr/qr-mpm-generate`,
  OAuth B2B, `partnerReferenceNo`, `qrContent`) — di luar scope plugin ini;
  jangan campur field SNAP ke Core API.

---

## 1. Midtrans Core API QRIS

### 1.1 Base URL & auth

| Environment | Base URL |
|---|---|
| Sandbox | `https://api.sandbox.midtrans.com` |
| Production | `https://api.midtrans.com` |

- Core API production butuh request aktivasi; sandbox aktif default.
- Auth: HTTP Basic, username = Server Key, password kosong.
  `Authorization: Basic base64("<server_key>:")`
  Contoh docs: server key `SB-Mid-server-abc123cde456` →
  `Basic U0ItTWlkLXNlcnZlci1hYmMxMjNjZGU0NTY6`.
- Header: `Content-Type: application/json`, `Accept: application/json`.
- Server Key sandbox dan production berbeda; jangan tertukar.

### 1.2 Charge QRIS

`POST {base}/v2/charge`

Request minimum (bentuk persis dari docs QRIS):

```json
{
  "payment_type": "qris",
  "transaction_details": {
    "order_id": "order03",
    "gross_amount": 275000
  },
  "item_details": [
    { "id": "id1", "price": 275000, "quantity": 1, "name": "Bluedio H+ Turbine Headphone with Bluetooth 4.1 -" }
  ],
  "customer_details": {
    "first_name": "Budi",
    "last_name": "Utomo",
    "email": "budi.utomo@midtrans.com",
    "phone": "081223323423"
  },
  "qris": { "acquirer": "gopay" }
}
```

| Field | Wajib | Keterangan |
|---|---|---|
| `payment_type` | ya | `"qris"` |
| `transaction_details.order_id` | ya | Unik per merchant; maks 50 char; alfanumerik + `- _ ~ .` (aturan umum Midtrans). Tidak bisa dipakai ulang selama `pending`/`settlement`; bisa dipakai lagi setelah cancel/expire. |
| `transaction_details.gross_amount` | ya | **Integer** IDR di request (tanpa desimal). |
| `item_details[]` | tidak | Jika dikirim, jumlah `price × quantity` harus sama dengan `gross_amount`. |
| `customer_details` | tidak | — |
| `qris.acquirer` | tidak | `"gopay"` (default) atau `"airpay shopee"` (ShopeePay; perhatikan spasi, bukan underscore). Objek `qris` sendiri opsional. |
| `custom_expiry` | tidak | Lihat §1.3. |
| `custom_field1..3`, `metadata` | tidak | Ikut dikembalikan di notifikasi/status. |

Acquirer yang terintegrasi untuk QRIS: GoPay dan AirPay Shopee (ShopeePay).
QR yang dihasilkan bisa dibayar dari aplikasi QRIS-compatible mana pun
(issuer bebas), bukan hanya aplikasi acquirer.

Response sukses (contoh docs; `status_code` string `"201"`, status `pending`):

```json
{
  "status_code": "201",
  "status_message": "QRIS transaction is created",
  "transaction_id": "0d8178e1-c6c7-4ab4-81a6-893be9d924ab",
  "order_id": "order03",
  "merchant_id": "M099098",
  "gross_amount": "275000.00",
  "currency": "IDR",
  "payment_type": "qris",
  "transaction_time": "2020-09-29 11:46:13",
  "transaction_status": "pending",
  "fraud_status": "accept",
  "acquirer": "gopay",
  "actions": [
    {
      "name": "generate-qr-code",
      "method": "GET",
      "url": "https://api.midtrans.com/v2/qris/0d8178e1-c6c7-4ab4-81a6-893be9d924ab/qr-code"
    },
    {
      "name": "generate-qr-code-v2",
      "method": "GET",
      "url": "https://api.midtrans.com/v4/qris/A120250718094848HaVD2xS9VKID/qr-code"
    }
  ]
}
```

Hal-hal yang harus diperhatikan parser plugin:

- `gross_amount` di **response/webhook adalah string** berformat
  `"275000.00"` (dua desimal), sedangkan di request integer. Jangan
  bandingkan sebagai float; parse string-nya apa adanya untuk signature.
- `actions[].name = "generate-qr-code"` → URL gambar QR PNG tanpa border.
  `generate-qr-code-v2` → PNG dengan border format ASPI. URL mengikuti
  environment (sandbox/production) dan memuat `transaction_id` (v2) —
  ambil dari response, jangan konstruksi sendiri.
- `qr_string`: halaman QRIS Core API di atas **tidak** mencantumkan
  `qr_string` di contoh response, tetapi halaman GoPay QRIS POS resmi
  menunjukkan field `qr_string` di response charge dan menyuruh
  mengonversinya sendiri jadi gambar QR bila perlu. Kesimpulan aman:
  `qr_string` **mungkin ada**; parser harus menerima ada/tidaknya, dan
  jalur utama menampilkan QR adalah `actions generate-qr-code` (URL gambar)
  atau `qr_string` bila tersedia. Fixture `midtrans_charge_ok.json`
  menyertakan keduanya.
- `expiry_time`: Midtrans menyatakan bertahap mengirim `expiry_time` di
  response charge & status; merchant harus siap menerima/mengabaikannya.
  Format persis untuk QRIS: **BELUM-TERVERIFIKASI** (fixture memakai format
  `"YYYY-MM-DD HH:MM:SS"` GMT+7 mengikuti `transaction_time`).
- Kode error yang mungkin: 400, 401, 402, 406, 410 (docs QRIS).
  Body error umumnya `status_code` + `status_message` yang sama bentuknya.

### 1.3 Custom expiry

```json
"custom_expiry": {
  "order_time": "2016-12-07 11:54:12 +0700",
  "expiry_duration": 60,
  "unit": "minute"
}
```

- `order_time`: ISO-8601-ish GMT+7; bila kosong, expiry dihitung dari
  transaction time.
- `expiry_duration`: durasi valid; `unit`: `second|minute|hour|day`
  (default `minute`).
- Default expiry QRIS/GoPay: **15 menit**. Docs GoPay menyebut rentang
  min 20 detik, maks 7 hari; docs charge menyebut maks QRIS acquirer
  AirPay/ShopeePay **5 hari**, GoPay **7 hari**. Request yang melebihi
  maks ditolak.
- Peringatan docs: jangan set expiry < 15 menit — scheduler expiry
  Midtrans hanya andal untuk ≥15 menit dan bisa terlambat (batch).
  Untuk expire real-time <15 menit, panggil API cancel/expire sendiri.
  Implikasi plugin: countdown lokal boleh lebih pendek, tetapi status
  otoritatif tetap dari webhook/status; panggil expire API saat timer
  lokal habis bila ingin QR benar-benar mati.

### 1.4 Status, cancel, expire

Semua memakai auth Basic yang sama; identifier boleh `order_id` atau
`transaction_id`.

| Operasi | Endpoint | Keterangan |
|---|---|---|
| Get status | `GET /v2/{order_id}/status` | Response bentuknya sama seperti notifikasi (termasuk `signature_key`, `settlement_time` bila sudah settlement, `issuer`, `acquirer`). |
| Cancel | `POST /v2/{order_id}/cancel` | Hanya sebelum settlement. Untuk QRIS pending, membatalkan transaksi. |
| Expire | `POST /v2/{order_id}/expire` | Mengubah `pending` → `expire`. Setelah itu `order_id` bisa dipakai ulang. |

Response cancel/expire: objek transaksi yang sama (`status_code`,
`status_message`, `transaction_id`, `order_id`, `payment_type`,
`transaction_time`, `transaction_status` = `cancel`/`expire`,
`gross_amount`, dst). Pesan/status_code persis per kasus
(mis. cancel transaksi yang sudah expire) **BELUM-TERVERIFIKASI** —
parser jangan bergantung pada `status_message`, pakai `transaction_status`.

### 1.5 Refund — QRIS mendukung

Ya, QRIS termasuk metode yang mendukung refund API (bersama credit_card,
gopay, shopeepay, dana, ovo, kredivo, akulaku menurut halaman Refund
Transactions terbaru). Syarat: status `settlement`; bila masih
pending/capture/authorize pakai cancel.

Endpoint utama sekarang (docs: "merchant can now just use 1 refund
endpoint `/refund` for all refund usecases"):

`POST {base}/v2/{order_id OR transaction_id}/refund`

Endpoint lama yang masih jalan untuk merchant lama:
`POST {base}/v2/{order_id OR transaction_id}/refund/online/direct`
(direct refund — kirim langsung ke provider, status update segera).

Body (semua opsional):

```json
{ "refund_key": "order1-ref1", "amount": 10000, "reason": "Item out of stock" }
```

- `refund_key`: ID refund dari merchant; pakai yang sama untuk retry
  refund yang sama (maks 7 hari setelah percobaan pertama), kunci baru
  untuk refund baru. Tanpa `refund_key`, Midtrans membuatkan dan setiap
  panggilan dianggap request baru (risiko double refund).
- `amount`: Long; kosong = refund penuh. Partial refund menghasilkan
  `partial_refund`. Catatan docs: ShopeePay (dan OVO) tidak mendukung
  partial refund saat ini — untuk QRIS acquirer `airpay shopee`,
  perlakukan partial sebagai **BELUM-TERVERIFIKASI**/berisiko ditolak.
- `reason`: maks 255 char; wajib untuk kartu BNI, opsional untuk QRIS.
- Response memuat `transaction_status` = `refund` atau `partial_refund`,
  `refund_amount` (string), `refund_key`, `gross_amount` (string).
- Jendela refund maksimum QRIS (halaman Refund Transactions):
  - acquirer ShopeePay, issuer ShopeePay (on-us): 365 hari;
    issuer lain (off-us): 7 hari.
  - acquirer GoPay, issuer GoPay (on-us): 45 hari; off-us: 7 hari.
  - Halaman Refund API lama menyebut angka berbeda untuk AirPay
    (24 jam / jam operasional 06:00–23:30 GMT+7). Angka yang dipakai
    plugin sebaiknya yang konservatif; verifikasi ke dashboard/akun
    sebelum menjanjikan refund ke pemain. **Konflik docs dicatat.**
- Refund bisa butuh aktivasi fitur di akun (minta ke support Midtrans).
- GoPay Static QRIS (bukan jalur plugin ini) hanya bisa refund via
  `transaction_id` sejak Jan 2024.

### 1.6 Webhook (HTTP notification)

- Dikirim POST JSON ke Payment Notification URL yang diset di dashboard
  (MAP), setiap `transaction_status` berubah. Endpoint harus HTTPS,
  balas cepat (timeout Midtrans 30 detik; rekomendasi <5 detik).
- Idempotent: notifikasi yang sama bisa terkirim dua kali; urutan bisa
  terbalik (settlement sebelum pending). Jangan biarkan `pending` yang
  datang belakangan menimpa `settlement`. Bila ragu, konfirmasi via
  GET status.
- Verifikasi signature (wajib sebelum percaya isi):

```
signature_key = SHA512(order_id + status_code + gross_amount + server_key)
```

  Konkatenasi string apa adanya — `gross_amount` persis seperti di payload
  (mis. `"10000.00"`), hasil hex lowercase. Bandingkan constant-time.
- Sukses pembayaran = tiga-tiganya: `status_code == "200"`,
  `fraud_status == "accept"`, `transaction_status` `settlement`
  (atau `capture` untuk kartu).

Contoh notifikasi settlement QRIS (docs):

```json
{
  "transaction_type": "on-us",
  "transaction_time": "2020-09-29 11:27:33",
  "transaction_status": "settlement",
  "transaction_id": "9f07920a-6145-4d1e-9fc2-66e6fd6bc6fc",
  "status_message": "midtrans payment notification",
  "status_code": "200",
  "signature_key": "155b03b5...",
  "settlement_time": "2020-09-29 11:30:44",
  "payment_type": "qris",
  "order_id": "order03",
  "merchant_id": "M099098",
  "issuer": "gopay",
  "gross_amount": "275000.00",
  "fraud_status": "accept",
  "currency": "IDR",
  "acquirer": "gopay",
  "shopeepay_reference_number": "144854469038383602",
  "reference_id": "QR-ZbbffKucJPEksDmXMFChZa"
}
```

Field webhook QRIS:

| Field | Keterangan |
|---|---|
| `transaction_status` | Lihat §1.7. |
| `status_code` | String. `201` pending dibuat, `200` settlement, `202` expire (contoh docs). |
| `status_message` | `"midtrans payment notification"` di notifikasi. |
| `signature_key` | SHA512 di atas. |
| `order_id`, `transaction_id`, `merchant_id` | — |
| `gross_amount` | String `"275000.00"`. |
| `currency` | `"IDR"` (satu-satunya yang didukung). |
| `payment_type` | `"qris"`. |
| `transaction_time` | `"YYYY-MM-DD HH:MM:SS"` GMT+7. |
| `settlement_time` | Ada saat settlement. |
| `fraud_status` | `"accept"` untuk QRIS contoh docs. |
| `acquirer` | Sama seperti request (`gopay` / `airpay shopee`). |
| `issuer` | Provider aplikasi pembayar (mis. `gopay`). |
| `transaction_type` | `on-us` / `off-us`. |
| `shopeepay_reference_number`, `reference_id` | Hanya acquirer airpay shopee. |

### 1.7 Nilai `transaction_status`

Siklus umum Midtrans: `pending` → `settlement` / `expire` / `cancel` /
`deny`; `settlement` → `refund` / `partial_refund` / `chargeback` /
`partial_chargeback`. Untuk QRIS docs mencantumkan `pending`,
`settlement`, `expire`, `deny` sebagai nilai utama, ditambah
`cancel`, `refund`, `partial_refund` lewat operasi di §1.4–1.5.

| Status | Arti untuk plugin |
|---|---|
| `pending` | QR dibuat, menunggu dibayar. |
| `settlement` | **Lunas.** Beri item/saldo. |
| `expire` | Kedaluwarsa, tidak bisa dibayar lagi. |
| `cancel` | Dibatalkan (merchant/Midtrans) sebelum settlement. |
| `deny` | Ditolak provider/FDS. |
| `refund` / `partial_refund` | Dana dikembalikan penuh/sebagian setelah settlement. |

### 1.8 Batas amount, MDR, settlement

- Batas amount QRIS khusus Midtrans (min/maks IDR) tidak ditemukan di
  halaman QRIS Core API resmi: **BELUM-TERVERIFIKASI**. Batas jaringan
  QRIS umumnya maks Rp10.000.000 per transaksi (terlihat di docs Xendit
  §2.6); plugin sebaiknya memvalidasi `1 .. 10.000.000` dan menangani
  penolakan provider sebagai error biasa. Minimum praktis donasi
  (mis. Rp1.000) adalah keputusan produk, bukan batas Midtrans yang
  terverifikasi.
- MDR/biaya: halaman pricing resmi Midtrans mencantumkan QRIS
  **0,7%/transaksi** (tarif gaming/produk digital bisa berbeda;
  keterangan PPN di halaman EN/ID tidak seragam — versi EN menyatakan
  QRIS termasuk yang sudah termasuk PPN). Sejak 1 Okt 2026 MDR BI untuk
  merchant reguler 0% s.d. Rp100.000 dan 0,7% di atasnya menurut sumber
  sekunder; halaman pricing Midtrans yang terindeks masih menampilkan
  0,7% flat. **Jangan hardcode asumsi 0%** — biaya final mengikuti
  kontrak/akun merchant.
- Settlement/payout: jadwal SLA settlement QRIS tidak tercantum di docs
  API/pricing resmi yang terindeks: **BELUM-TERVERIFIKASI** dari sumber
  resmi. Sumber sekunder menyebut saldo bisa ditarik setelah ±3 hari
  kerja. Plugin tidak perlu tahu ini (hanya urusan merchant), catat saja
  di README pengguna nanti dengan label belum terverifikasi.

### 1.9 Fixture & signature test

Fixture memakai `order_id=QRIS-TEST-0001`, `gross_amount="10000.00"`,
server key test `SB-Mid-server-testkey`:

- settlement (`status_code=200`):
  `SHA512("QRIS-TEST-000120010000.00SB-Mid-server-testkey")`
  = `d7719a35d2eb10c09f43cc6464b4a3fc1b757f052fcebcb8e95f3522229636ca7d35d2731e58507e518a16b5ace5d372807a41a23f7cc67b2048ea5a5fbdd26c`
- expire (`status_code=202`):
  `SHA512("QRIS-TEST-000120210000.00SB-Mid-server-testkey")`
  = `7bb79b03b8cca5faad8dcc196a691b05dcbc66d50aecc844ee25cbca8e89679d03e30800ff5e075ae1f532c08d6777290a1cc9f9b12f9dad5a9d076824763686`

Dihitung dengan Python `hashlib.sha512`. Test verifikasi signature plugin
harus lolos untuk kedua fixture webhook + status settlement, dan gagal
bila satu digit amount diubah.

---

## 2. Xendit

### 2.1 Tiga generasi API — rekomendasi: Payments API v3

| Generasi | Endpoint QRIS | Bentuk khas | Status menurut Xendit |
|---|---|---|---|
| Direct per-channel (legacy) | `POST /qr_codes` | `external_id`/`reference_id`, `type=DYNAMIC`, `qr_string`, webhook `qr.payment` | Legacy; panduan migrasi resmi ke v3. |
| Payment API v2 | `POST /payment_requests` (tanpa `/v3`) | wajib `payment_method` inline (`type`, `reusability`, sub-objek channel), `amount`, webhook `payment.succeeded`/`payment.failed`/`payment_method.expired` | Legacy; panduan migrasi resmi ke v3. Tutorial `qr_checkout_string` + `payment_request.succeeded` berasal dari era ini. |
| **Payments API v3 (dipilih)** | `POST /v3/payment_requests` | `type=PAY`, `channel_code=QRIS`, `request_amount`, `actions[]`, webhook `payment.capture` dll. | Jalur aktif yang direkomendasikan; channel/fitur baru hanya di sini. |

Alasan memilih v3 untuk plugin baru:

1. Dua panduan migrasi resmi Xendit (direct→v3 dan v2→v3) menyatakan v3
   adalah arsitektur terpadu dan membuka channel/fitur terbaru; legacy
   dibatasi channel lama. Membangun di atas legacy berarti migrasi paksa
   nanti (dan sumber sekunder menyebut biaya maintenance API legacy —
   **sekunder, BELUM-TERVERIFIKASI** dari docs resmi yang dibaca).
2. Bentuknya seragam: satu endpoint, `channel_code` + `channel_properties`,
   action terstandar `PRESENT_TO_CUSTOMER`/`REDIRECT_CUSTOMER`.
3. Ada endpoint cancel dan simulate test-mode resmi di v3
   (§2.4), serta refund v3 yang eksplisit mendukung QR (§2.5).
4. Webhook v3 tidak punya jebakan `payment_method.expired` sesudah
   pembayaran sukses seperti v2.

Konsekuensi: fixture Xendit di repo mengikuti v3. Nama file tetap
`xendit_webhook_succeeded.json` sesuai tugas, tetapi isi event-nya
`payment.capture` dengan `data.status=SUCCEEDED` — itulah "succeeded"
di v3.

### 2.2 Auth & header v3

- Base URL tunggal: `https://api.xendit.co` — test vs live dibedakan
  oleh API key (secret key test berawalan `xnd_development_...`,
  live `xnd_public_...`/secret live dari dashboard), bukan host.
  **BELUM-TERVERIFIKASI**: awalan persis secret key live tidak dibaca
  dari docs resmi dalam riset ini; jangan validasi awalan key di plugin.
- Auth: HTTP Basic, username = secret API key, password kosong:
  `Authorization: Basic base64("<secret_key>:")`.
- Header wajib v3: `api-version: 2024-11-11`.
- Header opsional: `for-user-id` (xenPlatform sub-account),
  `with-split-rule`. Di luar scope plugin.
- Idempotency: header `X-IDEMPOTENCY-KEY` dikenal di ekosistem Xendit
  (SDK lama); keberlakuan/persisnya di v3 payment_requests
  **BELUM-TERVERIFIKASI** dari halaman v3 yang dibaca. Plugin sebaiknya
  mengandalkan `reference_id` unik + GET status sebelum retry create,
  dan boleh mengirim idempotency key bila terverifikasi saat uji sandbox.

### 2.3 Create QRIS (v3)

`POST https://api.xendit.co/v3/payment_requests`
Header: `api-version: 2024-11-11`, Basic auth, JSON.

Request (pola resmi migrasi QR Codes → v3, ditambah `channel_properties`
expiry mengikuti pola channel QR di referensi create):

```json
{
  "reference_id": "samp-qris-test-0001",
  "type": "PAY",
  "country": "ID",
  "currency": "IDR",
  "request_amount": 10000,
  "capture_method": "AUTOMATIC",
  "channel_code": "QRIS",
  "channel_properties": {
    "expires_at": "2026-12-24T07:05:00Z"
  },
  "description": "Donasi QRIS",
  "metadata": { "order_id": "samp-qris-test-0001" }
}
```

| Field | Keterangan |
|---|---|
| `reference_id` | ID dari merchant, 1–255 char. Untuk CARDS wajib unik; untuk QRIS perlakukan unik per transaksi (kunci rekonsiliasi plugin). |
| `type` | `PAY` = satu pembayaran (QR dinamis sekali bayar). `REUSABLE_PAYMENT_CODE` = QR statis multi-bayar (di luar scope). |
| `country` / `currency` | `ID` / `IDR` untuk QRIS. |
| `request_amount` | Number (bukan string). IDR tanpa desimal praktisnya; kirim integer. |
| `capture_method` | `AUTOMATIC` (default). `MANUAL` hanya relevan kartu. |
| `channel_code` | `QRIS`. |
| `channel_properties.expires_at` | ISO-8601 UTC (`...Z`). Channel QRIS mendukung set expiry; contoh `expires_at` + `qr_string_type` terlihat di contoh channel QR PromptPay pada referensi create yang sama. Apakah `qr_string_type: "DYNAMIC"` wajib/boleh untuk QRIS: **BELUM-TERVERIFIKASI** — jangan kirim sampai terverifikasi di sandbox; `type=PAY` sudah menyatakan sekali bayar. |
| `description`, `metadata` | Opsional. Metadata maks 50 key, key ≤40 char, value primitif ≤500 char. |

Response (pola objek payment request v3; contoh QR resmi memakai
PromptPay dengan bentuk action yang sama):

```json
{
  "business_id": "5f27a14a9bf05c73dd040bc8",
  "reference_id": "samp-qris-test-0001",
  "payment_request_id": "pr-11111111-2222-4333-8444-555555555555",
  "type": "PAY",
  "country": "ID",
  "currency": "IDR",
  "request_amount": 10000,
  "capture_method": "AUTOMATIC",
  "channel_code": "QRIS",
  "channel_properties": { "expires_at": "2026-12-24T07:05:00Z" },
  "actions": [
    {
      "type": "PRESENT_TO_CUSTOMER",
      "descriptor": "QR_STRING",
      "value": "000201010212..."
    }
  ],
  "status": "REQUIRES_ACTION",
  "description": "Donasi QRIS",
  "metadata": { "order_id": "samp-qris-test-0001" },
  "created": "2026-12-24T06:50:00Z",
  "updated": "2026-12-24T06:50:00Z"
}
```

- QR untuk ditampilkan = `actions[]` dengan `type=PRESENT_TO_CUSTOMER`
  dan `descriptor=QR_STRING`; `value` adalah qr_string EMVCo yang
  dirender sendiri jadi gambar QR. Descriptor lain yang dikenal:
  `PAYMENT_CODE`, `VIRTUAL_ACCOUNT_NUMBER`, `WEB_URL`, `DEEPLINK_URL`,
  dll. Parser cari berdasarkan descriptor, bukan indeks `[0]`.
- `payment_request_id` berawalan `pr-` (39 char). Simpan ini sebagai
  provider ref; `reference_id` adalah ID plugin sendiri.
- Di test mode, qr_string bisa berupa placeholder tidak bisa dipindai
  (tercatat untuk jalur QR lama; untuk v3 **BELUM-TERVERIFIKASI** —
  asumsikan sama, uji pembayaran test lewat simulate §2.4).
- Tidak ada field `qr_string`/`expires_at` top-level di v3; expiry ada
  di `channel_properties.expires_at` (echo request / nilai efektif).
  Bila `expires_at` tidak dikirim, nilai efektif yang dikembalikan
  **BELUM-TERVERIFIKASI** — plugin selalu kirim `expires_at` eksplisit
  agar countdown pasti.

### 2.4 Status, cancel, simulate (v3)

| Operasi | Endpoint | Keterangan |
|---|---|---|
| Get status | `GET /v3/payment_requests/{payment_request_id}` | Mengembalikan objek payment request yang sama; setelah sukses memuat `latest_payment_id` (`py-...`). |
| Cancel | `POST /v3/payment_requests/{payment_request_id}/cancel` | Membatalkan request yang masih `REQUIRES_ACTION`; status jadi `CANCELED`, QR tidak bisa dibayar lagi. |
| Simulate (test) | `POST /v3/payment_requests/{payment_request_id}/simulate` | Test-only; mensimulasikan pembayaran selesai. Body persis **BELUM-TERVERIFIKASI** (halaman referensi terindeks tanpa contoh body yang terbaca); verifikasi saat uji sandbox. |

Status payment request v3 (alur PAY butuh aksi):

| Status | Arti | Webhook |
|---|---|---|
| `REQUIRES_ACTION` | QR ditampilkan, menunggu dibayar. | — |
| `SUCCEEDED` | **Lunas.** Simpan `payment_id` dari webhook/`latest_payment_id`. | `payment.capture` |
| `FAILED` | Gagal; cek `failure_code`. Tidak semua channel mengirim notifikasi gagal. | `payment.failure` |
| `CANCELED` | Dibatalkan merchant via cancel API. | — (tabel lifecycle Pay) |
| `EXPIRED` | Kedaluwarsa melewati expiry. | `payment_request.expiry` (daftar webhook Payments API) |
| `PENDING` | Partner belum merespons (alur tanpa aksi); tunggu webhook. | — |
| `ACCEPTING_PAYMENTS` | Khusus `REUSABLE_PAYMENT_CODE`. | — |
| `AUTHORIZED` | Khusus kartu capture manual. | `payment.authorization` |

### 2.5 Webhook v3 + verifikasi

- URL webhook diset di dashboard Xendit (Settings → Webhooks), per mode
  test/live. Event Payments API yang relevan: `payment.capture`
  (sukses terkumpul), `payment.failure`, `payment.authorization`,
  `payment.expiry` (otorisasi kedaluwarsa), `payment_request.expiry`
  (payment request kedaluwarsa), `refund.succeeded`, `refund.failed`.
- Verifikasi: header `x-callback-token` berisi token verifikasi webhook
  akun (dari dashboard); bandingkan constant-time dengan token yang
  dikonfigurasi. **Tidak ada HMAC/signature body** — token statis per
  akun/mode adalah satu-satunya bukti asal, jadi endpoint harus HTTPS
  dan token tidak boleh bocor. Token test dan live berbeda; plugin
  simpan sesuai mode.
- Balas 200 segera; proses idempotent (kunci: `payment_id` +
  event/status). Webhook bisa tidak sampai — polling GET status adalah
  fallback resmi yang disarankan.

Payload `payment.capture` (bentuk persis referensi webhook):

```json
{
  "event": "payment.capture",
  "business_id": "603f1c4172bbe840979fd408",
  "created": "2026-08-26T07:28:23.731Z",
  "data": {
    "payment_id": "py-66269236-7447-450f-b0d8-ed4255b11d8a",
    "business_id": "603f1c4172bbe840979fd408",
    "reference_id": "nw-2026-08-26T07:28:23.260Z",
    "payment_request_id": "pr-c5a38204-58a9-4968-a8ad-68a79b172a66",
    "type": "PAY",
    "country": "ID",
    "currency": "IDR",
    "request_amount": 1234,
    "capture_method": "AUTOMATIC",
    "channel_code": "DANA",
    "status": "SUCCEEDED",
    "captures": [
      {
        "capture_id": "cptr-66269236-7447-450f-b0d8-ed4255b11d8a",
        "capture_timestamp": "2026-08-26T07:28:37.200Z",
        "capture_amount": 1234
      }
    ],
    "payment_details": {},
    "metadata": { "metametadata": "metametametadata" },
    "created": "2026-08-26T07:28:23.731Z",
    "updated": "2026-08-26T07:28:37.032Z"
  }
}
```

- Kunci rekonsiliasi: `data.reference_id` (ID plugin) dan/atau
  `data.payment_request_id`. Simpan `data.payment_id` (`py-...`) —
  dibutuhkan untuk refund.
- `data.status` payment: `AUTHORIZED|CANCELED|SUCCEEDED|FAILED|EXPIRED|PENDING`.
- `data.captures[].capture_amount` = nominal tertangkap; verifikasi sama
  dengan `request_amount` dan nominal order plugin sebelum memberi item.
- `data.payment_details` isinya tergantung provider (mis. `issuer_name`,
  `payer_name`, `receipt_id`, `fund_source`); untuk QRIS field persisnya
  **BELUM-TERVERIFIKASI** — jangan bergantung padanya.
- `data.failure_code` ada di `payment.failure` (mis. `INSUFFICIENT_BALANCE`,
  `PAYMENT_REQUEST_EXPIRED`, `USER_DECLINED_PAYMENT`, ...).
- Bentuk payload `payment_request.expiry` persis (field `data`-nya)
  **BELUM-TERVERIFIKASI** dari halaman yang dibaca; asumsikan amplop
  `{event, business_id, created, data:{payment_request_id, reference_id,
  status:"EXPIRED", ...}}` dan parser toleran terhadap field ekstra.
  Jangan jadikan webhook expiry satu-satunya penanda kedaluwarsa —
  timer lokal + GET status adalah penanda utama.

### 2.6 Refund Xendit — QRIS mendukung

`POST https://api.xendit.co/v3/refunds` (header `api-version: 2024-11-11`
mengikuti pola v3; halaman create refund menyebut security Basic).

```json
{
  "reference_id": "samp-qris-test-0001-refund-1",
  "payment_id": "py-11111111-2222-4333-8444-555555555555",
  "amount": 10000,
  "reason": "REQUESTED_BY_CUSTOMER"
}
```

- Refund memakai **`payment_id`** (`py-...` dari webhook capture /
  `latest_payment_id`), **bukan** `payment_request_id`. Endpoint ini
  juga menerima ID legacy tertentu termasuk QR `qrpy_...`.
- `reference_id` wajib, unik per refund. `amount` opsional (kosong =
  penuh; >0; partial tergantung channel). `reason` wajib (string;
  contoh docs lama `REQUESTED_BY_CUSTOMER`; daftar enum persis v3
  **BELUM-TERVERIFIKASI**).
- Response: objek refund `refund_id` (`rfd-<uuid>`), `payment_id`,
  `status` `PENDING|SUCCEEDED|FAILED`, `amount`, `currency`, `reason`,
  `created`, `failure_code` bila gagal. Bila `PENDING`, tunggu webhook
  `refund.succeeded`/`refund.failed` atau GET refund.
  `GET /v3/refunds?payment_id=py-...` mendaftar refund satu payment.
- Channel QRIS: Refund ✓, Partial Refund ✓, Multiple Partial Refund ✓,
  refund validity **7 hari*** (halaman channel QRIS; tanda * dan rincian
  per issuer: sebagian issuer tidak mendukung partial (mis. GoPay),
  sebagian tidak mendukung refund penuh <24 jam (CIMB) — lihat tabel
  Limitations di halaman QRIS Xendit). Refund hanya kembali ke sumber
  dana asal. Biaya transaksi asal umumnya tidak kembali.

Catatan: halaman refund lama menyebut `POST /refunds` dengan
`payment_request_id` + `currency`. Itu bentuk pra-v3; plugin memakai
`/v3/refunds` + `payment_id` di atas.

### 2.7 Batas amount, expiry, settlement, MDR (Xendit QRIS v3)

Dari halaman channel QRIS resmi (Payments API):

| Aspek | Nilai |
|---|---|
| Min amount | Rp1 |
| Max amount | Rp10.000.000 |
| Set expiry | ✓ didukung |
| Payment request expiry | 48 jam (baca sebagai default/maks channel; apakah `expires_at` boleh melebihi 48 jam: **BELUM-TERVERIFIKASI** — plugin set expiry pendek, mis. 5–15 menit, jauh di bawah batas) |
| Processing time | INSTANT |
| Settlement | **T+1 hari kerja** (halaman channel; sumber sekunder menyebut tabel metode lain menulis T+2 — konflik dicatat, angka resmi channel yang dipakai) |
| Refund validity | 7 hari* (per issuer, §2.6) |
| Fund flow | Aggregator |

MDR/biaya: halaman pricing Xendit tidak terbaca langsung dalam riset ini.
Sumber sekunder konsisten menyebut QRIS **0,7% termasuk PPN** untuk
transaksi >Rp100.000 (MDR BI; ≤Rp100.000 0% sejak 1 Okt 2026 untuk
merchant reguler) **ditambah processing fee tetap Rp4.000/transaksi**
sejak 1 Okt 2026. Seluruh angka biaya Xendit di paragraf ini
**BELUM-TERVERIFIKASI dari sumber resmi** — verifikasi ke halaman
pricing/dashboard akun sebelum menghitung margin donasi kecil
(Rp4.000 tetap sangat terasa di donasi Rp10.000 bila benar).

### 2.8 Jalur legacy `/qr_codes` (untuk perbandingan saja)

Bentuk persis dari archive.developers.xendit.co (QR Codes V1) dan
panduan migrasi (versi `api-version: 2022-07-31` di help center):

- Create: `POST https://api.xendit.co/qr_codes`, Basic secret key.
  Body versi baru: `{reference_id, type:"DYNAMIC", currency:"IDR",
  channel_code:"ID_DANA"|..., amount, callback_url, expires_at?}`.
  Body versi V1 lama: `{external_id, type:"DYNAMIC", callback_url,
  amount, metadata}` (`external_id` unik, `callback_url` wajib).
  `amount` min Rp1.500, maks Rp10.000.000 (V1) — beda dengan min Rp1
  di v3. `STATIC` = QR multi-bayar nominal bebas.
- Response: `{id:"qr_...", external_id, amount, qr_string,
  callback_url, type:"DYNAMIC", status:"ACTIVE"|"INACTIVE", created,
  updated, metadata}`. Test mode `qr_string` bisa
  `"some-random-qr-string"`.
- Get: `GET /qr_codes/{external_id}` (V1; perhatikan: external_id,
  bukan qr id). Payments: `GET /qr_codes/payments?external_id=...`
  → array `{id:"qrpy_...", amount, status:"COMPLETED", qr_code:{...},
  payment_detail:{receipt_id, source}}`.
- Simulate test: V1 `POST /qr_codes/{external_id}/payments/simulate`
  (body `amount` opsional); help center versi baru menyebut
  `POST https://api.xendit.co/id/payments/simulate` dengan QR code ID —
  dua bentuk berbeda antar versi, contoh lain kenapa legacy dihindari.
- Webhook: POST ke `callback_url`, header `x-callback-token`, payload
  `{event:"qr.payment", id:"qrpy_...", amount, created,
  qr_code:{id, external_id, qr_string, type, metadata},
  status:"COMPLETED", payment_detail:{receipt_id, source}}`.
  Balas 200 segera. Tidak ada webhook expiry di jalur ini.
- Tidak ada endpoint cancel QR di V1 yang terdokumentasi di halaman
  tersebut: **BELUM-TERVERIFIKASI** ada/tidaknya.

---

## 3. Implikasi implementasi plugin (ringkas)

1. Abstraksi provider dengan operasi: create (→ qr_string/URL gambar +
   expiry + provider ref), get status, cancel/expire, refund, parse +
   verifikasi webhook. Status internal plugin petakan dari:
   Midtrans `pending/settlement/expire/cancel/deny/refund/partial_refund`;
   Xendit v3 `REQUIRES_ACTION/SUCCEEDED/EXPIRED/CANCELED/FAILED`.
2. Nominal: Midtrans request integer, response string `"10000.00"`;
   Xendit number. Simpan nominal order sebagai integer IDR dan cocokkan
   persis sebelum memberi reward. Validasi rentang plugin
   `1..10.000.000` (atau minimum produk yang lebih tinggi).
3. Expiry: selalu set eksplisit (Midtrans `custom_expiry` ≥15 menit
   agar scheduler andal, atau lebih pendek + panggil expire API sendiri;
   Xendit `channel_properties.expires_at`). Countdown UI dari expiry
   yang sama.
4. Webhook adalah sumber kebenaran utama, polling status fallback.
   Idempotent + tahan urutan terbalik di kedua provider.
5. Verifikasi: Midtrans SHA512 signature; Xendit `x-callback-token`
   constant-time. Tolak webhook yang gagal verifikasi tanpa mengubah
   state.
6. Simpan provider ref lengkap: Midtrans `order_id` + `transaction_id`;
   Xendit `reference_id` + `payment_request_id` + `payment_id`
   (setelah capture, untuk refund).
7. Yang masih harus diverifikasi saat uji sandbox nyata (punya key):
   `qr_string` Midtrans selalu ada atau tidak; `expiry_time` Midtrans;
   `channel_properties` QRIS Xendit (`qr_string_type` perlu/tidak,
   echo `expires_at`); body simulate v3; payload `payment_request.expiry`;
   enum `reason` refund v3; idempotency header v3; biaya final kedua
   provider di akun merchant.

## 4. Fixture

Di `tests/fixtures/`:

| File | Isi |
|---|---|
| `midtrans_charge_ok.json` | Response charge QRIS `201 pending` + actions + qr_string. |
| `midtrans_status_settlement.json` | Response GET status settlement (signature valid, §1.9). |
| `midtrans_webhook_settlement.json` | Notifikasi settlement (signature valid). |
| `midtrans_webhook_expire.json` | Notifikasi expire `202` (signature valid). |
| `xendit_create_ok.json` | Response create v3 `REQUIRES_ACTION` + action QR_STRING. |
| `xendit_status_ok.json` | Response GET payment request `SUCCEEDED` + `latest_payment_id`. |
| `xendit_webhook_succeeded.json` | Webhook `payment.capture`, `data.status=SUCCEEDED`. |

ID/nominal fixture konsisten antar file per provider
(Midtrans `QRIS-TEST-0001`/Rp10.000; Xendit `samp-qris-test-0001`/Rp10.000)
agar test alur create→webhook→status bisa dirangkai. qr_string fixture
adalah contoh format EMVCo dari docs, bukan QR yang bisa dibayar.

## 5. Sumber

Midtrans:
- https://docs.midtrans.com/reference/qris
- https://docs.midtrans.com/reference/qris-object
- https://docs.midtrans.com/docs/gopay-qris-pos-integration
- https://docs.midtrans.com/reference/overview-17
- https://docs.midtrans.com/docs/transaction-status-cycle
- https://docs.midtrans.com/reference/charge-transactions-1
- https://docs.midtrans.com/reference/custom-expiry-object
- https://docs.midtrans.com/docs/coreapi-advanced-features
- https://docs.midtrans.com/docs/api-authorization-headers
- https://docs.midtrans.com/reference/authorization
- https://docs.midtrans.com/reference/refund-transaction
- https://docs.midtrans.com/reference/refund-api-1
- https://docs.midtrans.com/reference/direct-refund-transaction
- https://docs.midtrans.com/reference/get-transaction-status-1 (Handling HTTP Notification)
- https://docs.midtrans.com/reference/mpm-api-qris (SNAP, di luar scope)
- https://midtrans.com/pricing

Xendit:
- https://docs.xendit.co/docs/qris
- https://docs.xendit.co/docs/migrate-direct-per-method-apis-to-v3
- https://docs.xendit.co/docs/migrate-payment-api-v2-to-v3
- https://docs.xendit.co/docs/pay-one-off-payment
- https://docs.xendit.co/docs/payments-api-webhooks
- https://docs.xendit.co/apidocs/create-payment-request
- https://docs.xendit.co/apidocs/get-payment-request
- https://docs.xendit.co/apidocs/cancel-payment-request
- https://docs.xendit.co/apidocs/simulate-payment-test-mode
- https://docs.xendit.co/apidocs/payment-webhook-notification
- https://docs.xendit.co/apidocs/create-a-refund
- https://docs.xendit.co/apidocs/list-refunds-for-a-payment
- https://docs.xendit.co/docs/refund-payment-request
- https://docs.xendit.co/docs/available-payment-methods
- https://archive.developers.xendit.co/api-reference/qr-codes/
- https://help.xendit.co/hc/en-us/articles/11663847733785-How-to-create-QR-Code-with-API-in-test-mode
- https://help.xendit.co/hc/en-us/articles/11664497664793-How-to-create-QR-Code-with-API-in-live-mode
