"""Bukti akurasi scan QR textdraw samp-qris (simulasi render + decode).

Desain yang disimulasikan = desain qris_textdraw.inc saat ini:
  * panel putih + quiet zone 4 modul, lebar panel 280 unit canvas
    640x448, pitch vertikal = pitch horizontal * 1.244 (kompensasi
    stretch canvas ke layar 16:9),
  * tiap run horizontal modul hitam = satu box textdraw hitam persis
    selebar run dan setinggi satu pitch vertikal.

Render di beberapa resolusi layar, bersih dan simulasi foto (blur +
noise + rotasi 2 derajat), lalu decode dengan ZXing: harus persis
payload aslinya.

Catatan sejarah: desain sebelumnya (1 baris QR = 3 salinan glyph 'I'
font 2) lolos simulasi ini tetapi GAGAL di client mobile asli
(kelompok baris tidak ter-render). Desain box ini terverifikasi di
client asli DjavaLauncher/samptest 1920x1080 pada 2026-12-24:
screenshot decode ZXing persis payload 245 char, 0/2401 pusat modul
salah. Skrip ini menjaga geometri desainnya tetap ter-decode.

Butuh: pip install segno zxing-cpp pillow
Jalankan: python3 tests/qr_render_sim.py
Exit 0 bila semua kasus wajib lolos decode persis payload aslinya.
"""

import random
import sys

import segno
import zxingcpp
from PIL import Image, ImageDraw, ImageFilter

PAYLOAD = (
    "00020101021226670016COM.GO-JEK.WWW011893600914309876543210211"
    "5204541453033605802ID5913TOKO CONTOH6007JAKARTA61051011062070703"
    "A016304" + "A" * 113
)
assert len(PAYLOAD) == 245, len(PAYLOAD)

PANEL_UNITS = 280.0
PITCH_Y_RATIO = 1.244
QUIET = 4


def matrix(payload):
    qr = segno.make(payload, error="l", boost_error=False, mask=0)
    return [list(row) for row in qr.matrix]


def render(mat, screen_w, screen_h):
    """Render panel+box runs seperti client: canvas 640x448 di-stretch
    ke resolusi layar, panel di tengah."""
    n = len(mat)
    modules = n + 2 * QUIET
    pitch_x = PANEL_UNITS / modules
    pitch_y = pitch_x * PITCH_Y_RATIO
    left = 320.0 - PANEL_UNITS / 2.0
    top = 224.0 - modules * pitch_y / 2.0
    sx = screen_w / 640.0
    sy = screen_h / 448.0
    img = Image.new("RGB", (screen_w, screen_h), (70, 130, 180))
    d = ImageDraw.Draw(img)
    d.rectangle(
        [left * sx, top * sy, (left + PANEL_UNITS) * sx,
         (top + modules * pitch_y) * sy],
        fill=(255, 255, 255),
    )
    runs = 0
    for r in range(n):
        c = 0
        while c < n:
            if mat[r][c]:
                start = c
                while c < n and mat[r][c]:
                    c += 1
                x0 = (left + (QUIET + start) * pitch_x) * sx
                x1 = (left + (QUIET + c) * pitch_x) * sx
                y0 = (top + (QUIET + r) * pitch_y) * sy
                y1 = (top + (QUIET + r + 1) * pitch_y) * sy
                d.rectangle([x0, y0, x1, y1], fill=(0, 0, 0))
                runs += 1
            else:
                c += 1
    return img, runs


def photo(img):
    rng = random.Random(42)
    out = img.rotate(2.0, resample=Image.BILINEAR, fillcolor=(70, 130, 180))
    out = out.filter(ImageFilter.GaussianBlur(1.2))
    px = out.load()
    for _ in range(out.width * out.height // 60):
        x = rng.randrange(out.width)
        y = rng.randrange(out.height)
        v = rng.randrange(256)
        px[x, y] = (v, v, v)
    return out


def decodes(img, payload):
    return any(r.text == payload for r in zxingcpp.read_barcodes(img))


def main():
    mat = matrix(PAYLOAD)
    print(f"payload {len(PAYLOAD)} char, QR {len(mat)} modul")
    ok = True
    for w, h in [(800, 600), (1024, 768), (1280, 720), (1366, 768),
                 (1920, 1080), (2560, 1440)]:
        img, runs = render(mat, w, h)
        clean = decodes(img, PAYLOAD)
        foto = decodes(photo(img), PAYLOAD)
        print(f"{w}x{h}: runs={runs} bersih={clean} foto={foto}")
        ok = ok and clean and foto
    print("Semua kasus lolos decode persis payload." if ok
          else "ADA KASUS GAGAL DECODE")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
