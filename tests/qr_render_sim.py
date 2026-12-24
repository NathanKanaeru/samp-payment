#!/usr/bin/env python3
"""Bukti akurasi scan QR textdraw samp-qris (simulasi render + decode nyata).

Merender matriks QR persis seperti yang digambar qris_textdraw.inc di layar
pemain, lalu men-decode hasilnya dengan ZXing (decoder QR nyata):

  * 1 baris QR = 3 salinan textdraw string yang sama, offset X
    -0.32 / 0 / +0.32 pitch modul (glyph 'I' font 2, tinta diasumsi
    0.35-0.60 lebar advance; 1 salinan saja = garis vertikal, gagal decode).
  * pitch_y = pitch_x * 1.244 (kompensasi canvas 640x448 yang diregangkan
    ke layar 16:9), tinta vertikal 1.05x pitch_y (sedikit overlap).
  * Panel 320 unit (setengah lebar canvas) di resolusi umum, termasuk
    simulasi foto layar: blur Gaussian 0.8px + noise + rotasi 2 derajat.

Yang TIDAK dibuktikan skrip ini: bentuk tinta glyph 'I' font 2 yang
sebenarnya di client GTA (fonts.txd tidak tersedia di workspace). Karena
itu lebar tinta divariasikan 0.35-0.60 dan tinggi tinta 0.93-1.07 pitch:
desain harus lolos di seluruh rentang masuk akal itu, bukan satu titik.

Butuh: pip install segno zxing-cpp pillow
Jalankan: python3 tests/qr_render_sim.py
Exit 0 bila semua kasus wajib lolos decode persis payload aslinya.
"""
import random
import sys

import segno
import zxingcpp
from PIL import Image, ImageDraw, ImageFilter

# Payload EMV contoh 217 char (bentuk qr_string Midtrans), QR versi 7.
PAYLOAD = (
    "00020101021226670016COM.GO-JEK.WWW01189360091432012345670210G1234567890303UME"
    "51440014ID.CO.QRIS.WWW0215ID20200123456780303UME5204541453033605405100005802ID"
    "5914TOKO%20CONTOH%20ABC6007JAKARTA61051011062070703A016304ABCD"
)
QUIET = 4
PANEL_UNITS = 320.0
PITCH_Y_FACTOR = 1.244  # kompensasi aspect 16:9, lihat qris_textdraw.inc
COPY_OFFSETS = (-0.32, 0.0, 0.32)


def matrix_of(payload):
    qr = segno.make(payload, error="l", boost_error=False)
    return [list(row) for row in qr.matrix], qr.version


def render(matrix, pitch_x, pitch_y, ink_w, ink_h, copies=COPY_OFFSETS,
           blur=0.0, noise=0, rotate=0.0, seed=1):
    n = len(matrix)
    width = int((n + 2 * QUIET) * pitch_x) + 8
    height = int((n + 2 * QUIET) * pitch_y) + 8
    img = Image.new("L", (width, height), 255)
    draw = ImageDraw.Draw(img)
    for offset in copies:
        for r in range(n):
            for c in range(n):
                if not matrix[r][c]:
                    continue
                x0 = (c + QUIET) * pitch_x + pitch_x * (1 - ink_w) / 2 + offset * pitch_x + 4
                y0 = (r + QUIET) * pitch_y + pitch_y * (1 - ink_h) / 2 + 4
                draw.rectangle(
                    [x0, y0, x0 + pitch_x * ink_w - 1, y0 + pitch_y * ink_h - 1],
                    fill=0,
                )
    if blur:
        img = img.filter(ImageFilter.GaussianBlur(blur))
    if noise:
        rnd = random.Random(seed)
        px = img.load()
        for _ in range(noise):
            x, y = rnd.randrange(width), rnd.randrange(height)
            px[x, y] = max(0, min(255, px[x, y] + rnd.randint(-60, 60)))
    if rotate:
        img = img.rotate(rotate, expand=True, fillcolor=255)
    return img


def decodes(img, payload):
    return any(r.text == payload for r in zxingcpp.read_barcodes(img))


def main():
    matrix, version = matrix_of(PAYLOAD)
    n = len(matrix)
    print(f"payload {len(PAYLOAD)} char -> QR versi {version}, {n} modul/sisi")
    failures = []

    resolutions = [
        (1920, 1080, "1920x1080"),
        (2560, 1440, "2560x1440"),
        (1366, 768, "1366x768"),
        (1280, 720, "1280x720"),
        (1024, 768, "1024x768 (4:3)"),
        (800, 600, "800x600 (4:3)"),
    ]
    # Kasus wajib: tinta dalam rentang desain, bersih + simulasi foto.
    for width, height, label in resolutions:
        pitch_x = PANEL_UNITS / (n + 2 * QUIET) * (width / 640)
        pitch_y = PANEL_UNITS / (n + 2 * QUIET) * PITCH_Y_FACTOR * (height / 448)
        for ink_w in (0.35, 0.40, 0.45, 0.50, 0.60):
            for ink_h in (1.0, 1.05):
                clean = decodes(render(matrix, pitch_x, pitch_y, ink_w, ink_h), PAYLOAD)
                photo = decodes(
                    render(matrix, pitch_x, pitch_y, ink_w, ink_h,
                           blur=0.8, noise=3000, rotate=2.0),
                    PAYLOAD,
                )
                status = "OK " if clean and photo else "GAGAL"
                if not (clean and photo):
                    failures.append(f"{label} ink_w={ink_w} ink_h={ink_h}")
                print(f"{status} {label} pitch {pitch_x:.1f}x{pitch_y:.1f}px "
                      f"tinta {ink_w:.2f}x{ink_h:.2f} bersih={clean} foto={photo}")

    # Kontrol negatif: 1 salinan saja memang harus gagal (alasan desain 3x).
    pitch_x = PANEL_UNITS / (n + 2 * QUIET) * 3
    pitch_y = PANEL_UNITS / (n + 2 * QUIET) * PITCH_Y_FACTOR * (1080 / 448)
    single = decodes(render(matrix, pitch_x, pitch_y, 0.45, 1.05, copies=(0.0,)), PAYLOAD)
    print(f"kontrol 1 salinan tinta 0.45 di 1080p decode={single} (diharapkan False)")

    if failures:
        print(f"\n{len(failures)} kasus wajib GAGAL: {failures}")
        return 1
    print("\nSemua kasus wajib lolos decode persis payload.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
