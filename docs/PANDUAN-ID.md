# Panduan samp-qris untuk Owner Server

Panduan langkah demi langkah memasang plugin **samp-qris** di server
SA-MP / open.mp supaya pemain bisa donasi / beli VIP / top-up pakai
**QRIS** (scan dari aplikasi bank atau e-wallet apa pun).

Plugin ini mendukung dua payment gateway:

- **Midtrans** (Core API QRIS)
- **Xendit** (Payments API v3)

Cukup pilih **satu** provider untuk mulai. Kamu tidak perlu dua-duanya.

> **Peringatan jujur di awal:** plugin ini sudah lolos 52/52 tes host
> melawan mock gateway (simulasi), dan alur **sandbox Midtrans sudah
> terbukti live 24 Des 2026** (invoice Rp10.000 dari plugin di server
> SA-MP sungguhan, dibayar lewat simulator, settlement, `OnQRISPaid`
> sekali via polling; cancel juga terbukti live). Yang **belum**
> terbukti live: webhook Midtrans (butuh URL publik), Xendit, refund,
> dan build Windows. Jadi urutannya tetap wajib: pasang →
> tes pakai mode sandbox/test sampai alur donasi terbukti jalan di
> servermu → baru ganti ke key production. Jangan langsung terima
> uang nyata. Detail bukti tes ada di
> [API-COVERAGE.md](API-COVERAGE.md), riset provider di
> [PROVIDER-RESEARCH.md](PROVIDER-RESEARCH.md).

## Gambaran alur

1. Pemain ketik `/donasi 10000` di game.
2. Plugin membuat invoice ke Midtrans/Xendit, server menampilkan link
   gambar QR (atau `qr_string` untuk digambar sendiri) ke pemain.
3. Pemain scan QRIS pakai aplikasi bank/e-wallet, konfirmasi bayar.
4. Provider mengirim **webhook** (notifikasi HTTPS) ke servermu.
   Plugin memverifikasi webhook itu (signature/token), mencocokkan
   nominal, lalu memanggil `OnQRISPaid()` di script kamu.
5. Di `OnQRISPaid()` kamu memberi VIP/item/saldo. **Hanya di situ** —
   jangan pernah memberi hadiah hanya karena invoice dibuat atau
   pemain mengaku sudah bayar.
6. Kalau webhook tidak sampai (proxy mati, URL salah), plugin tetap
   mengecek status ke provider secara berkala (**polling**, bawaan
   tiap 15 detik) sampai invoice dibayar/kedaluwarsa. Jadi webhook
   sangat disarankan, tapi bukan satu-satunya jalan.

Yang kamu butuhkan:

- Server SA-MP atau open.mp (Linux atau Windows, 32-bit).
- Akun Midtrans **atau** Xendit (mulai dari sandbox/test dulu).
- Domain + HTTPS untuk webhook (mis. `pay.domainmu.example`) dan
  reverse proxy (nginx atau Caddy) di mesin yang sama dengan server
  game, atau yang bisa menjangkau port webhook plugin.
- Script Pawn yang memakai `qris.inc` (contoh siap pakai:
  `examples/donasi-qris.pwn`).

## Langkah 1 — Daftar provider (sandbox dulu)

### Pilihan A: Midtrans

1. Daftar akun di Midtrans, lalu masuk ke dashboard (MAP —
   Midtrans Administration Portal).
2. Pastikan kamu berada di mode **Sandbox** (ada pengalih
   Sandbox/Production di dashboard). Sandbox = uang tidak nyata,
   aman untuk tes. Core API sandbox aktif secara bawaan; production
   butuh aktivasi.
3. Ambil **Server Key**: menu **Settings → Access Keys**. Key sandbox
   diawali `SB-Mid-server-`, key production diawali `Mid-server-`.
   Key inilah yang dimasukkan ke `qris.cfg`. (Client Key tidak
   dipakai plugin ini.)
4. Nanti setelah reverse proxy siap (Langkah 4), set **Payment
   Notification URL**: menu **Settings → Configuration**, isi kolom
   Payment Notification URL dengan
   `https://pay.domainmu.example/qris/midtrans`
   (sesuaikan domain dan path dengan `webhook_path_midtrans` di
   config). URL ini harus HTTPS dan bisa dijangkau dari internet.
   Set URL ini di mode sandbox untuk tes, dan sekali lagi di mode
   production saat go-live — keduanya terpisah.

Catatan: Server Key sandbox dan production **berbeda**. Jangan
tertular: key sandbox + `midtrans_production=1` (atau sebaliknya)
akan gagal auth.

### Pilihan B: Xendit

1. Daftar akun di Xendit, masuk ke dashboard.
2. Xendit membedakan test/live dari **API key-nya**, bukan dari host:
   key test untuk uji coba, key live untuk uang nyata. Mulai dari
   mode **Test** di dashboard.
3. Ambil **Secret API Key**: menu **Settings → Developers → API
   Keys**, buat key dengan izin menulis pembayaran (write untuk
   payments). Key ini dimasukkan ke `xendit_secret_key` di
   `qris.cfg`.
4. Ambil **Callback Verification Token**: menu **Settings →
   Developers → Webhooks**. Token ini dipakai plugin memverifikasi
   bahwa webhook benar-benar dari Xendit (header `x-callback-token`).
   Masukkan ke `xendit_callback_token`. Token test dan live berbeda.
5. Di halaman Webhooks yang sama, nanti setelah reverse proxy siap
   (Langkah 4), daftarkan URL webhook
   `https://pay.domainmu.example/qris/xendit`
   (sesuaikan dengan `webhook_path_xendit`) untuk event pembayaran
   Payments API, terutama `payment.capture` (pembayaran sukses),
   `payment.failure`, dan `payment_request.expiry`. Daftarkan di mode
   test untuk tes, ulangi di mode live saat go-live.

## Langkah 2 — Isi qris.cfg

Salin file `qris.cfg.example` menjadi **`qris.cfg`** di folder server
(sejajar dengan `server.cfg` untuk SA-MP atau `config.json` untuk
open.mp), lalu isi:

```ini
# Provider aktif: midtrans atau xendit
provider=midtrans

# --- Midtrans (isi bila provider=midtrans) ---
midtrans_server_key=SB-Mid-server-xxxxxxxxxxxxxxxx
midtrans_production=0
midtrans_acquirer=gopay

# --- Xendit (isi bila provider=xendit) ---
xendit_secret_key=
xendit_callback_token=

# --- Webhook lokal plugin ---
webhook_bind=127.0.0.1
webhook_port=7780
webhook_path_midtrans=/qris/midtrans
webhook_path_xendit=/qris/xendit

# --- Polling & kedaluwarsa ---
poll_interval_seconds=15
default_expiry_seconds=900
```

Penjelasan tiap baris:

| Baris | Arti |
|---|---|
| `provider` | Provider bawaan: `midtrans` atau `xendit`. Di script Pawn masih bisa dioverride per invoice lewat parameter `provider` di `QRIS_CreateInvoice`. |
| `midtrans_server_key` | Server Key dari Langkah 1A. Kosongkan bila pakai Xendit. |
| `midtrans_production` | `0` = sandbox (tes), `1` = production (uang nyata). Harus cocok dengan jenis key-nya. |
| `midtrans_acquirer` | Acquirer QRIS yang diminta ke Midtrans: `gopay` (bawaan) atau `airpay shopee` (ShopeePay — perhatikan spasinya). QR-nya tetap bisa dibayar dari aplikasi QRIS mana pun. |
| `xendit_secret_key` | Secret API Key dari Langkah 1B. |
| `xendit_callback_token` | Callback Verification Token dari Langkah 1B. Tanpa token yang benar, webhook Xendit akan ditolak plugin. |
| `webhook_bind` | Alamat dengar server webhook lokal plugin. Biarkan `127.0.0.1` bila memakai reverse proxy (disarankan). Jangan `0.0.0.0` tanpa perlindungan tambahan. |
| `webhook_port` | Port lokal webhook, bawaan `7780`. Pastikan tidak bentrok dengan layanan lain, dan port ini **tidak** terbuka langsung ke internet. |
| `webhook_path_midtrans` / `webhook_path_xendit` | Path yang didaftarkan di dashboard provider. URL lengkapnya = `https://domainmu` + path ini. |
| `poll_interval_seconds` | Seberapa sering plugin menanyakan status ke provider sebagai cadangan webhook. `15` detik adalah bawaan yang wajar. |
| `default_expiry_seconds` | Umur bawaan QR sebelum kedaluwarsa bila script tidak menentukan: `900` = 15 menit. |

> **PERINGATAN:** `qris.cfg` asli berisi server key/secret key.
> **Jangan commit ke git, jangan unggah ke repo publik, jangan
> kirim ke siapa pun** (termasuk screenshot). Siapa pun yang punya
> key itu bisa membuat tagihan dan refund atas namamu. File
> `qris.cfg.example` aman masuk repo karena kosong dari key asli.
> Kalau key terlanjur bocor, segera rotate/ganti di dashboard
> provider.

## Langkah 3 — Pasang plugin di server

1. Salin binary plugin ke folder `plugins/` server:
   - Linux: `plugins/qris.so`
   - Windows: `plugins/qris.dll`
2. Daftarkan plugin:
   - **SA-MP** — di `server.cfg`:
     ```ini
     # Linux
     plugins qris.so
     # Windows
     plugins qris
     ```
     (Kalau sudah ada plugin lain, tambahkan di baris yang sama,
     pisahkan spasi.)
   - **open.mp** — di `config.json`, tambahkan `"qris"` ke
     `pawn.legacy_plugins`:
     ```json
     {
       "pawn": {
         "legacy_plugins": ["qris"]
       }
     }
     ```
3. Salin `pawno/include/qris.inc` ke folder include compiler kamu
   (mis. `pawno/include/` atau `qawno/include/`), lalu di gamemode /
   filterscript tambahkan `#include <qris>`.
4. Compile script. Contoh donasi siap pakai ada di
   `examples/donasi-qris.pwn` — muat sebagai filterscript untuk tes,
   atau salin isinya ke gamemode. Contoh itu menyediakan `/donasi
   [nominal]`, `/cekdonasi`, dan `/batalkandonasi`, dan memberi VIP
   contoh di `OnQRISPaid()`.
5. Jalankan server dan cek log: plugin harus termuat tanpa error, dan
   contoh donasi akan memperingatkan bila provider belum siap
   (`QRIS_IsReady()` false — biasanya karena key di `qris.cfg` masih
   kosong/salah).

## Langkah 4 — Reverse proxy HTTPS untuk webhook

Plugin mendengarkan webhook di HTTP biasa pada `127.0.0.1:7780`.
Provider hanya mau mengirim ke URL **HTTPS publik**, jadi pasang
reverse proxy yang meneruskan path webhook ke plugin. Syaratnya:
domain (mis. `pay.domainmu.example`) yang DNS-nya menunjuk ke server
ini, dan port 443 terbuka.

### Opsi nginx

Pasang nginx + sertifikat TLS (mis. Let's Encrypt via certbot), lalu
buat server block:

```nginx
server {
    listen 443 ssl;
    server_name pay.domainmu.example;

    ssl_certificate     /etc/letsencrypt/live/pay.domainmu.example/fullchain.pem;
    ssl_certificate_key /etc/letsencrypt/live/pay.domainmu.example/privkey.pem;

    # Hanya path webhook yang diteruskan ke plugin.
    location /qris/ {
        proxy_pass http://127.0.0.1:7780;
        proxy_set_header Host $host;
        proxy_set_header X-Real-IP $remote_addr;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;
    }

    # Path lain tidak melayani apa-apa.
    location / {
        return 404;
    }
}
```

Muat ulang nginx (`nginx -t && systemctl reload nginx`), lalu
daftarkan URL webhook di dashboard provider seperti di Langkah 1:
`https://pay.domainmu.example/qris/midtrans` dan/atau
`https://pay.domainmu.example/qris/xendit`.

### Opsi Caddy

Caddy mengurus sertifikat TLS otomatis. Cukup tambahkan ke
`Caddyfile`:

```caddyfile
pay.domainmu.example {
    reverse_proxy /qris/* 127.0.0.1:7780

    handle {
        respond 404
    }
}
```

Lalu reload Caddy dan daftarkan URL webhook di dashboard provider
seperti di atas.

Catatan keamanan proxy:

- Port plugin (`7780`) jangan dibuka ke internet; hanya proxy di
  mesin yang sama yang boleh menjangkaunya. Cek firewall.
- Webhook tetap diverifikasi plugin (signature Midtrans / token
  Xendit), jadi orang asing yang menembak URL webhook tidak bisa
  memalsukan pembayaran — tapi tetap jangan umbar port lokalnya.

## Langkah 5 — Tes di sandbox (wajib sebelum production)

### Tes Midtrans sandbox

1. Pastikan `midtrans_production=0`, Server Key sandbox terisi, dan
   Payment Notification URL sandbox sudah menunjuk ke webhook kamu.
2. Di game, ketik `/donasi 10000`. Kamu harus menerima link gambar QR
   dari `OnQRISCreated` (di contoh donasi, link dikirim lewat chat).
3. Bayar QR sandbox itu memakai **simulator pembayaran sandbox
   Midtrans** (tautannya ada di dashboard/dokumentasi sandbox
   Midtrans): masukkan `qr_string`/gambar QR invoice tadi ke
   simulator QRIS, lalu pilih hasil sukses. QR sandbox tidak bisa
   dibayar pakai aplikasi bank sungguhan — memang harus lewat
   simulator.
4. Yang harus terjadi: webhook masuk ke plugin (cek log server),
   `OnQRISPaid()` terpanggil sekali, VIP contoh aktif, dan transaksi
   terlihat `settlement` di dashboard sandbox Midtrans.
5. Ulangi skenario lain: biarkan invoice kedaluwarsa (tunggu 15 menit
   atau buat expiry pendek untuk tes) → `OnQRIExpired()`;
   `/batalkandonasi` → invoice batal dan QR tidak bisa dibayar;
   matikan sebentar reverse proxy lalu bayar via simulator →
   pembayaran tetap terkonfirmasi lewat polling dalam ±15 detik.

### Tes Xendit test mode

1. Pastikan secret key + callback token mode **Test** terisi, dan URL
   webhook mode test sudah terdaftar.
2. `/donasi 10000` di game. Xendit memberi `qr_string` mentah (bukan
   link gambar), jadi script kamu harus menggambarnya jadi QR —
   contoh donasi menampilkan link hanya bila provider memberi
   `qr_url`; untuk Xendit tampilkan `qr_string` lewat dialog/Discord/
   halaman web dengan pembuat QR. Di mode test, `qr_string` bisa saja
   berupa placeholder yang tidak bisa dipindai aplikasi sungguhan.
3. Simulasikan pembayaran selesai lewat fitur simulate test-mode
   Xendit (dashboard/API simulate Payments API v3), lalu periksa:
   webhook `payment.capture` masuk, `OnQRISPaid()` terpanggil sekali,
   status di dashboard test berubah sukses.
   Catatan jujur: jalur simulate Xendit ini **belum terverifikasi**
   oleh plugin (bentuk body simulate v3 belum dibaca tuntas saat
   riset) — kalau simulate dari dashboard tidak tersedia untuk
   channel QRIS, verifikasi minimal lewat pembuatan invoice +
   kedaluwarsa + polling, dan catat sisanya sebagai belum teruji.

### Checklist sebelum go-live

- [ ] Donasi sandbox/test terbukti: QR muncul → bayar → VIP aktif
      sekali (tidak dobel).
- [ ] Invoice kedaluwarsa dan batal berperilaku benar.
- [ ] Webhook mati → polling tetap mengonfirmasi.
- [ ] Hadiah donasi tersimpan ke akun/database (bukan hanya variabel
      per pemain online), termasuk bila pemain disconnect sebelum
      membayar.
- [ ] `qris.cfg` tidak masuk git dan tidak dibagikan ke siapa pun.
- [ ] Baru ganti ke key production/live + set URL webhook mode
      production/live di dashboard, lalu tes satu donasi kecil
      sungguhan dengan uang sendiri.

## Contoh alur donasi (ringkas)

Contoh lengkapnya di `examples/donasi-qris.pwn`. Inti alurnya:

```pawn
// Pemain minta donasi Rp10.000, QR berlaku 900 detik.
new invoiceid = QRIS_CreateInvoice(playerid, 10000,
    "donasi_akun42_1735000000", // reference unik per invoice
    "Donasi server", 900);

// QR siap -> tampilkan ke pemain.
public OnQRISCreated(invoiceid, playerid, success, const order_id[],
                     const qr_string[], const qr_url[])
{
    // QR digambar in-game sebagai textdraw, pemain scan langsung dari
    // layar pakai HP kedua / e-wallet (butuh #include <qris_textdraw>
    // sesudah <qris>). Panel hilang sendiri saat lunas/kedaluwarsa.
    QRIS_ShowQRTextDraw(playerid, invoiceid, 320.0, 224.0, 280.0, 900);
    // Tetap kirim qr_url lewat chat sebagai cadangan.
}

// Pembayaran terkonfirmasi -> beri hadiah DI SINI, sekali saja,
// simpan ke akun berdasarkan reference.
public OnQRISPaid(invoiceid, playerid, amount, const order_id[],
                  const reference[])
{
    // aktifkan VIP untuk akun pemilik reference ini
}
```

Aturan main yang tidak boleh dilanggar:

- **Reference unik** per invoice (pakai id akun + waktu/acak), supaya
  pembayaran bisa dicocokkan dan tidak tertukar antar pemain.
- Nominal antara Rp1.500 (`QRIS_MIN_AMOUNT`) dan Rp10.000.000
  (`QRIS_MAX_AMOUNT`).
- Pemain bisa disconnect sebelum callback datang — cek
  `IsPlayerConnected()`, dan simpan hak hadiah berdasarkan akun,
  bukan `playerid`.
- `OnQRISPaid` harus **idempotent**: plugin sudah menjamin sekali
  panggil per invoice (webhook dobel dan polling tidak menggandakan),
  tapi script kamu tetap harus aman bila terpanggil ulang, misalnya
  dengan menandai reference yang sudah diberi hadiah di database.

## Troubleshooting

### QR tidak muncul / invoice gagal dibuat

- Cek log server: `OnQRISFailed` membawa `reason`, dan contoh donasi
  mencetaknya.
- `QRIS_IsReady()` false → key di `qris.cfg` kosong, `provider`
  salah tulis, atau file `qris.cfg` tidak sejajar dengan
  `server.cfg`/`config.json`.
- Gagal auth (401) → Server Key/secret key salah, atau key sandbox
  dipakai dengan `midtrans_production=1` (atau sebaliknya). Samakan
  jenis key dan mode-nya.
- Nominal di luar Rp1.500–Rp10.000.000 ditolak sebelum ke provider.
- Midtrans: acquirer harus `gopay` atau `airpay shopee` (pakai
  spasi, bukan underscore).
- Server tidak bisa menjangkau internet/provider (DNS, firewall
  keluar, proxy) → pembuatan invoice gagal; tes dari mesin server.

### Pemain sudah bayar tapi VIP tidak aktif (webhook tidak sampai)

Ini kasus paling umum. Urutan cek:

1. **Tunggu polling.** Bawaan tiap 15 detik plugin menanyakan status
   ke provider, jadi pembayaran seharusnya tetap terkonfirmasi
   walau webhook gagal — kecuali polling juga tidak bisa keluar ke
   provider. Pemain juga bisa ketik `/cekdonasi` untuk memicu cek
   manual (`QRIS_CheckStatus`).
2. Cek dashboard provider: transaksi berstatus `settlement`
   (Midtrans) / sukses (Xendit)? Kalau di dashboard saja belum
   sukses, masalahnya di pembayaran pemain, bukan plugin.
3. Cek URL webhook di dashboard: harus persis
   `https://domainmu` + path di `qris.cfg`, terdaftar di mode yang
   benar (sandbox/test vs production/live terpisah!).
4. Cek reverse proxy: domain resolve ke server yang benar, sertifikat
   TLS valid (provider menolak sertifikat kedaluwarsa/self-signed),
   nginx/Caddy meneruskan `/qris/*` ke `127.0.0.1:7780`, dan plugin
   memang mendengarkan di port itu.
5. Cek log proxy dan log server game saat pembayaran terjadi: apakah
   POST webhook sampai, dan apa balasannya.

### Webhook sampai tapi ditolak (signature/token gagal)

- **Midtrans:** signature dihitung dari `order_id + status_code +
  gross_amount + server_key`. Gagal verifikasi biasanya berarti
  Server Key di `qris.cfg` tidak sama dengan key akun yang mengirim
  webhook (mis. webhook production masuk ke server yang masih pakai
  key sandbox). Samakan key dan mode-nya.
- **Xendit:** header `x-callback-token` harus sama persis dengan
  `xendit_callback_token` di `qris.cfg`. Token test dan live
  berbeda — pastikan token sesuai mode key yang dipakai. Kalau token
  pernah di-rotate di dashboard, perbarui config dan restart server.
- Penolakan ini memang disengaja: webhook yang gagal verifikasi
  tidak mengubah status apa pun. Pembayaran asli tetap akan
  tertangkap polling selama key API untuk polling benar.

### Nominal tidak cocok ditolak

Plugin hanya menandai `PAID` bila nominal dari provider sama persis
dengan nominal invoice. Kalau pemain membayar nominal berbeda
(mis. QR statis/QR orang lain), invoice tidak akan lunas — itu
perlindungan, bukan bug. Minta pemain membayar QR invoice-nya
sendiri dengan nominal yang benar; urusan selisih dana selesaikan
manual lewat dashboard provider.

### QR kedaluwarsa terlalu cepat / masih bisa dibayar setelah countdown habis

- Umur QR diatur parameter `expiry_seconds` di
  `QRIS_CreateInvoice`, atau `default_expiry_seconds` di config.
- Midtrans: penjadwalan kedaluwarsa mereka hanya andal untuk expiry
  ≥15 menit. Countdown lokal yang lebih pendek bisa habis duluan
  sementara QR di sisi provider masih hidup sebentar. Status
  otoritatif tetap dari webhook/polling provider.

### Plugin tidak termuat

- Binary harus 32-bit dan sesuai OS (`qris.so` Linux, `qris.dll`
  Windows); server SA-MP/open.mp adalah 32-bit.
- Linux: host butuh library OpenSSL 32-bit (`libssl3`/`libcrypto3`
  i386). Error "cannot open shared object" di log biasanya ini.
- open.mp: pastikan `"qris"` ada di `pawn.legacy_plugins` di
  `config.json`; SA-MP: pastikan baris `plugins` di `server.cfg`
  benar.

## Keamanan

- **Key adalah uang.** `midtrans_server_key`, `xendit_secret_key`,
  dan `xendit_callback_token` jangan pernah masuk git, repo publik,
  screenshot, atau chat. Bocor = rotate segera di dashboard.
- **Webhook diverifikasi plugin**: Midtrans dengan signature SHA512,
  Xendit dengan callback token rahasia (perbandingan constant-time).
  Karena Xendit tidak menandatangani body webhook, token itu
  satu-satunya bukti asal — endpoint wajib HTTPS dan token wajib
  rahasia.
- **Nominal dicocokkan persis** sebelum invoice dinyatakan lunas.
- **Hadiah hanya di `OnQRISPaid`**, idempotent, tersimpan per akun.
- Port webhook lokal (`7780`) hanya untuk reverse proxy di mesin yang
  sama; jangan buka ke internet, jangan bind `0.0.0.0` tanpa
  perlindungan.
- Pisahkan mode tes dan production: key, token, dan URL webhook
  masing-masing mode berbeda. Jangan tes pakai key production.

## Biaya & MDR (seperlunya, sebagian belum terverifikasi)

Angka berikut dari riset [PROVIDER-RESEARCH.md](PROVIDER-RESEARCH.md)
per 24 Des 2026. Yang ditandai **BELUM-TERVERIFIKASI** jangan dipakai
menghitung margin sebelum kamu cek dashboard/kontrak merchant-mu
sendiri — biaya final mengikuti akunmu.

- **Midtrans:** halaman pricing resmi mencantumkan QRIS
  **0,7%/transaksi** (tarif gaming/produk digital bisa berbeda;
  keterangan PPN antar versi halaman tidak seragam). Sejak 1 Okt 2026
  MDR BI untuk merchant reguler disebut 0% s.d. Rp100.000 dan 0,7%
  di atasnya menurut sumber sekunder, tetapi halaman pricing
  Midtrans yang terindeks masih menampilkan 0,7% flat — **jangan
  asumsikan 0%**.
- **Xendit:** halaman pricing resminya tidak terbaca saat riset.
  Sumber sekunder menyebut QRIS 0,7% termasuk PPN untuk transaksi
  >Rp100.000 (≤Rp100.000 0% MDR sejak 1 Okt 2026 untuk merchant
  reguler) **ditambah processing fee tetap Rp4.000/transaksi** —
  seluruh angka Xendit ini **BELUM-TERVERIFIKASI dari sumber resmi**.
  Kalau fee tetap itu benar, donasi Rp10.000 akan terasa sekali
  potongannya; verifikasi dulu sebelum menentukan nominal minimum.
- **Settlement (uang masuk ke rekeningmu):** Xendit mencantumkan
  **T+1 hari kerja** di halaman channel QRIS resminya (sumber
  sekunder ada yang menulis T+2 — konflik dicatat). Jadwal settlement
  Midtrans **BELUM-TERVERIFIKASI** dari docs resmi; sumber sekunder
  menyebut saldo bisa ditarik setelah ±3 hari kerja. Plugin
  mengonfirmasi pembayaran seketika; kapan uangnya cair adalah
  urusanmu dengan provider.
- **Refund:** kembali hanya ke sumber dana asal, jendelanya pendek
  dan tergantung issuer (Xendit QRIS: validitas refund 7 hari dengan
  pengecualian per issuer; Midtrans: bervariasi menurut
  acquirer/issuer, kisaran 7 hari off-us dan lebih lama on-us —
  docs Midtrans sendiri tidak seragam soal ini). Sebagian issuer
  tidak mendukung partial refund. Biaya transaksi asal umumnya tidak
  kembali. Fitur refund juga bisa butuh aktivasi di akun. Jangan
  janjikan refund ke pemain sebelum memastikan kemampuan akunmu.

## Batas jujur

- **Sandbox Midtrans terbukti live, Xendit belum.** Uji 24 Des 2026
  membuktikan charge (termasuk `qr_string` di response nyata), bayar
  via simulator, settlement, `OnQRISPaid` sekali via polling, dan
  cancel. Belum terbukti live: webhook Midtrans, expire/refund,
  acquirer ShopeePay, dan seluruh Xendit (bentuk persis webhook
  kedaluwarsa, body simulate) — itu sebabnya Langkah 5 tetap wajib
  untuk provider/jalur yang kamu pakai.
- **Windows belum teruji live** di server SA-MP/open.mp sungguhan.
- **QR textdraw in-game: terbukti di client asli mobile.** Diuji
  24 Des 2026 di DjavaLauncher/samptest cloud phone (1920x1080),
  payload 245 char: screenshot-nya ter-decode ZXing persis, 0 dari
  2401 pusat modul salah. Desainnya box textdraw per run modul hitam
  (desain glyph per baris sebelumnya gagal di client mobile —
  kelompok baris hilang — lalu dibuang). Karena pool textdraw global
  2048 dipakai bersama gamemode kamu, sesi panel QR dibatasi:
  bawaan hanya **1 panel tampil bersamaan** se-server
  (`QRIS_TD_MAX_ACTIVE`, bisa diset 1-3 sebelum include
  qris_textdraw), pemain lain masuk antrean FIFO dan panelnya
  tampil otomatis sesudah sesi aktif selesai
  (lunas/kedaluwarsa/gagal/disembunyikan/keluar); antrean
  kedaluwarsa mengikuti invoice. Kalau pool tetap tidak cukup
  (gamemode memakai sebagian besar 2048), panel parsial dibersihkan,
  pemain dapat pesan error di chat, panggilan mengembalikan
  `QRIS_TD_ERR_POOL` (-2) — kirim URL cadangan. Rekomendasi: biarkan
  1 bila gamemode kamu textdraw-nya banyak; naikkan ke 2-3 hanya
  bila kamu tahu sisa pool globalnya cukup (±664 per panel).
  Panel minimal ~240 unit, geometri dikompensasi layar 16:9,
  tampilan dibatasi QR versi 11 (61 modul). Client PC dan scan
  kamera fisik ke layar belum teruji.
- **Mode opsional samp-textdraw-streamer.** Pasang plugin
  textdraw-streamer (nexquery) di samping qris (`plugins qris
  textdraw-streamer`, atau keduanya di `pawn.legacy_plugins`
  open.mp), lalu di script: `#define QRIS_USE_TEXTDRAW_STREAMER` +
  `#include <textdraw-streamer>` **sebelum** `#include
  <qris_textdraw>` (contohnya ada di `examples/donasi-qris.pwn`).
  Terukur live 24 Des 2026: pembuatan panel tidak lagi terikat pool
  (6.640 dynamic textdraw = 10 panel dibuat, 0 termaterialisasi) dan
  panel yang tampil ter-decode persis dari screenshot client asli.
  **Tetapi batas panel tampil bersamaan tidak berubah**: panel yang
  sedang terlihat tetap memakai ±664 textdraw global asli, pool
  terukur tepat 2048. Karena itu batas sesi `QRIS_TD_MAX_ACTIVE`
  berlaku di kedua mode; panel yang tetap tidak muat dibersihkan
  otomatis, pemain dapat pesan error, panggilan mengembalikan
  `QRIS_TD_ERR_POOL`. Streamer membypass batas pembuatan, bukan
  batas tampil bersamaan — URL cadangan tetap wajib.
- **Cancel terbukti live (Midtrans); refund belum teruji**; hasil refund
  akhir tergantung provider/issuer seperti di atas.
- Nominal per invoice Rp1.500–Rp10.000.000.
- Status invoice disimpan di memori plugin. Kalau server restart saat
  ada invoice pending, rekonsiliasi manual dari dashboard provider
  (order id tercatat di log/callback script kamu).
- Satu instance plugin untuk satu proses server; bukan untuk
  multi-server berbagi invoice yang sama.

## Bacaan lanjut

- [../README.md](../README.md) — dokumentasi utama (Bahasa Inggris):
  tabel natives/forwards lengkap, build dari source.
- [API-COVERAGE.md](API-COVERAGE.md) — ledger bukti tes per fitur.
- [PROVIDER-RESEARCH.md](PROVIDER-RESEARCH.md) — riset docs resmi
  Midtrans/Xendit, termasuk field yang belum terverifikasi.
- `../examples/donasi-qris.pwn` — contoh filterscript donasi lengkap.
- `../pawno/include/qris.inc` — API Pawn final beserta dokumentasi
  tiap native/callback.


## Provider internasional: PayPal, Stripe, NOWPayments

Selain QRIS/VA/e-wallet/retail Indonesia (Midtrans/Xendit), plugin
sekarang mendukung pembayaran luar negeri lewat API generik `PAY_`
di `payment.inc`. Contoh lengkap: `examples/donasi-multi-metode.pwn`.
Konfigurasi di `payment.cfg` (contoh: `payment.cfg.example`); `qris.cfg`
lama tetap dibaca dan menimpa nilai yang sama.

### PayPal (Orders API v2)

1. Buka developer.paypal.com > **Apps & Credentials**, pilih tab
   **Sandbox** untuk uji, buat REST app.
2. Salin **Client ID** dan **Secret** ke `paypal_client_id` /
   `paypal_client_secret` di `payment.cfg`. `paypal_production=0`
   untuk sandbox, `1` untuk live (kredensial live terpisah).
3. Di app yang sama buat **Webhook** ke
   `https://domainmu.example/payment/paypal`, subscribe event
   `CHECKOUT.ORDER.APPROVED`, `PAYMENT.CAPTURE.COMPLETED`,
   `PAYMENT.CAPTURE.DENIED`, `PAYMENT.CAPTURE.REFUNDED`, lalu salin
   **Webhook ID**-nya ke `paypal_webhook_id`.
4. Alur: pemain menerima link approve PayPal, sesudah approve plugin
   capture otomatis (webhook/polling), `OnPaymentPaid` fire sekali.
   Nominal dalam minor unit: USD 1050 = $10.50.

### Stripe (Checkout hosted, semua metode aktif akun)

1. dashboard.stripe.com > **Developers > API keys**: salin Secret key
   test (`sk_test_...`) ke `stripe_secret_key`. Jangan pakai key live
   sebelum uji test lolos.
2. **Developers > Webhooks**: tambah endpoint
   `https://domainmu.example/payment/stripe`, event
   `checkout.session.completed`, `checkout.session.expired`,
   `checkout.session.async_payment_succeeded/failed`,
   `charge.refunded`; salin signing secret (`whsec_...`) ke
   `stripe_webhook_secret`.
3. Metode yang tampil di halaman Checkout = metode yang aktif di
   dashboard Stripe-mu (kartu, Apple/Google Pay, Link, metode lokal
   negara lain). Kosongkan `stripe_payment_method_types` untuk semua
   metode aktif, atau isi daftar koma untuk membatasi.
4. Set `checkout_success_url` / `checkout_cancel_url` ke halaman
   statis milikmu.

### NOWPayments (crypto)

1. Buat akun nowpayments.io, ambil API key + IPN secret, isi
   `nowpayments_api_key` / `nowpayments_ipn_secret`.
2. Set IPN callback URL di dashboard ke
   `https://domainmu.example/payment/nowpayments`.
3. Pemain menerima alamat crypto tujuan (`channel` = ticker, mis.
   `btc`, `usdttrc20`); harga dalam fiat minor unit.

### Catatan aktivasi & biaya

Channel Midtrans/Xendit harus diaktifkan dulu di akun merchant
(terutama Core API production, e-wallet tertentu, PayLater, direct
debit); channel belum aktif mengembalikan error gateway yang jelas.
Biaya per metode mengikuti pricing resmi masing-masing provider
(Midtrans QRIS 0,7%, VA/retail flat per transaksi, PayPal/Stripe
persentase + fixed fee per negara) — cek halaman pricing provider
sebelum menentukan harga jual VIP.
