# Installation

You need three pieces: the plugin binary, the Pawn includes, and a config
file with your provider keys. The plugin is **32-bit**, matching the
SA-MP / open.mp server process.

## 1. Plugin binary

Copy the binary for your platform into the server's `plugins/` folder:

- Linux: `plugins/qris.so` (32-bit)
- Windows: `plugins/qris.dll` (Win32)

### SA-MP (legacy)

Add it to `server.cfg`:

```ini
# Linux
plugins qris.so
# Windows
plugins qris
```

### open.mp (legacy plugin)

Add it to `config.json` under `pawn.legacy_plugins`:

```json
{
  "pawn": {
    "legacy_plugins": ["qris"]
  }
}
```

The binary keeps the legacy name `qris` even though the project is now
samp-payment; there is no separate `payment.so` to load.

## 2. Pawn includes

Copy the includes from [../pawno/include/](../pawno/include/qris.inc) into
your compiler's include folder (e.g. `pawno/include/` or `qawno/include/`):

| Include | Purpose |
|---|---|
| [qris.inc](../pawno/include/qris.inc) | Legacy QRIS API (`QRIS_*`). Always include this one. |
| [payment.inc](../pawno/include/payment.inc) | Generic multi-provider API (`PAY_*`). Include in addition for VA/e-wallet/PayPal/Stripe/crypto. |
| [qris_textdraw.inc](../pawno/include/qris_textdraw.inc) | Optional in-game QR textdraw. Must come **after** `qris.inc` (and after `open.mp` / `a_samp`). See [QR TextDraw](QR-TextDraw.md). |

```pawn
#include <open.mp>          // or <a_samp>
#include <qris>
#include <payment>           // optional, generic API
#include <qris_textdraw>     // optional, in-game QR panel
```

## 3. Configuration

Copy [../payment.cfg.example](../payment.cfg.example) to `payment.cfg`
next to `server.cfg` / `config.json` and fill in your keys. The legacy
name `qris.cfg` (from [../qris.cfg.example](../qris.cfg.example)) also
works: the plugin reads `payment.cfg` first and `qris.cfg` overrides it,
so keep keys in one file to avoid confusion. Every key and environment
variable is documented in [Configuration](Configuration.md).

> **Never commit the real config file.** It contains server/secret keys —
> anyone with them can create charges and refunds as you. Keep it out of
> git, out of public repos, and out of screenshots/logs. If a key leaks,
> rotate it in the provider dashboard immediately.

## 4. Webhook endpoint (recommended)

Providers confirm payments by POSTing to a public HTTPS URL that must
reach the plugin's local webhook server (default `127.0.0.1:7780`). Put a
reverse proxy (nginx/Caddy) in front of it — see [Webhooks](Webhooks.md).
Without a reachable webhook URL the plugin still works via the polling
fallback, but confirmation is slower and depends on the poll interval.

## 5. Verify the install

Start the server and check the log: the plugin should load without errors
and open its webhook listener. In Pawn, `QRIS_IsReady()` /
`PAY_IsReady(provider)` return non-zero when a provider is configured
(API key present). Log a clear warning in `OnGameModeInit` /
`OnFilterScriptInit` when they return 0 — the bundled
[examples](Examples.md) do this.

Start in sandbox/test mode (`midtrans_production=0`, `paypal_production=0`,
Xendit test key, Stripe `sk_test_…`) and only switch to production keys
after an end-to-end test.

## Runtime dependencies

### Linux

The plugin links OpenSSL **dynamically** (`libssl` / `libcrypto`); the
C/C++ runtime is linked statically. The host running the server needs the
matching **32-bit** OpenSSL installed, e.g. on Debian/Ubuntu:

```bash
sudo dpkg --add-architecture i386
sudo apt update
sudo apt install libssl3:i386
```

(Package name varies by release — `libssl3:i386` on current
Debian/Ubuntu; older releases used `libssl1.1:i386`.) If the plugin fails
to load with a missing `libssl.so` / `libcrypto.so` error, the i386
OpenSSL is almost always the cause. A 64-bit OpenSSL does **not** satisfy
a 32-bit plugin.

### Windows

No extra runtime: the Win32 build uses only Windows system DLLs (WinHTTP
+ BCrypt) and a static MSVC runtime (`/MT`), so no VC++ Redistributable
is needed on the server. Note the Windows build is CI-built but **not yet
live-tested** on a Windows SA-MP/open.mp server (see [Home](Home.md)).

## Building from source

Requirements: CMake ≥ 3.15 and a C++17 compiler; the plugin must be
32-bit.

### Linux (32-bit)

Needs 32-bit OpenSSL development libraries, e.g.
`gcc-multilib g++-multilib libssl-dev:i386` on Debian/Ubuntu.

```bash
cmake -S . -B build \
  -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 \
  -DCMAKE_EXE_LINKER_FLAGS=-m32 -DCMAKE_SHARED_LINKER_FLAGS=-m32
cmake --build build --config Release
# Result: build/artifact/plugins/qris.so
```

If CMake picks the 64-bit OpenSSL, point it at the i386 install with
`-DOPENSSL_ROOT_DIR=<path-to-i386-openssl>`.

### Windows (Win32)

```bat
cmake -S . -B build -A Win32
cmake --build build --config Release
:: Result: build\artifact\plugins\qris.dll
```

### Host tests

Host tests (unit + mock-gateway integration, 134/134) build separately
from the 32-bit plugin; a native-architecture build is fine:

```bash
cmake -S . -B build-tests -DQRIS_BUILD_TESTS=ON
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

Next: [Configuration](Configuration.md).
