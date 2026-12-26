# esp32_led_controller

ESP32-C3 SuperMini firmware for driving up to 72 WS2812 RGB LEDs (30 active by default) over Wi-Fi AP (HTTP JSON API + offline Captive Portal) and encrypted BLE GATT.

> Forked from [https://github.com/victorsue0891/Xlightbox](https://github.com/victorsue0891/Xlightbox) and enhanced for this repository (current release: `v2.2.9-c1`).

![Control page](docs/images/control-page.png)

## Key Features (v2.2.9-c1)

- **LED Control:** Up to 72 physical WS2812 LEDs on `GPIO4` (through a 74AHCT125 level shifter); runtime-configurable `ledCount` (1–72, factory default `30`). Default color is warm white `#FFAA46` at 45% brightness.
- **Effects:** Board-rendered `static`, `breathe`, and comet `flow` effects with configurable period (0.5–60 s), tail length (1–`ledCount`), curves (`linear`/`easeIn`/`easeOut`/`easeInOut`/`cosine`), and gamma (0.5–3.0, default `1.8`).
- **Dual Wireless Control:** Simultaneous WPA2 SoftAP (`Xlightbox`, default password `12345678`, `http://192.168.4.1/`) with captive portal and encrypted BLE GATT (pairing + bonding).
- **TX Power Limit:** Caps Wi-Fi TX power to `8.5 dBm` (`esp_wifi_set_max_tx_power(34)`) for stable ESP32-C3 SuperMini ceramic-antenna operation.
- **Persistent Storage (NVS):** Auto-saves ~1 s after changes to namespace `xlightbox` (`state_v2` v6 blob, 237 B + `led_count` uint8). Legacy v2–v5 records migrate automatically.
- **2.2.8 Additions:**
  - Factory default `ledCount` is `30` (physical max `72`).
  - BLE bond capacity raised from 3 to **8** (`CONFIG_BT_NIMBLE_MAX_BONDS=8`). A 9th central is rejected instead of evicting existing bonds.
  - `bonds` count reported in `GET /api/v1/info` and serial `?` diagnostics (`-1` if unreadable).
  - **1 Hz blue blink indicator** (0.5 s on / 0.5 s off) whenever no BLE bond exists, even if light power is off.
  - **POST `/api/v1/ble/reset`** clears BLE bonds over Wi-Fi without erasing light settings or rebooting.
  - **BOOT button (`GPIO9`) dual hold:**
    - Hold **3 s**: restore warm-white default (keeps `ledCount` and BLE bonds).
    - Hold **8 s**: **factory reset** — erases the entire NVS partition (settings, `ledCount`, and BLE bonds) and reboots to defaults (30 LEDs, `#FFAA46`, 45%).
- **2.2.9 Additions:**
  - **Wi-Fi OTA** — `POST /api/v1/ota` (multipart, file field `firmware`) streams the image into the inactive OTA slot (`app0`/`app1`, 1.25 MB each), verifies it and reboots ~0.5 s after the reply. Also available from the web page's "韌體更新" card, or `curl -F firmware=@firmware.bin http://192.168.4.1/api/v1/ota`; no USB needed once a board runs 2.2.9.
  - **Rollback guard** — a freshly uploaded image boots in pending-verify, is confirmed 10 s after the AP is up, and a crash or reset inside that window makes the bootloader fall back to the previous slot. `GET /api/v1/info` reports `ota`, `otaPartition` (`app0`/`app1`) and `otaPending`; the page header shows firmware version and running slot.
  - **BLE link fix for Linux/BlueZ hosts** — the firmware no longer sends its own connection parameter request in `onConnect`. With BlueZ 5.72 that request left the host silent after GATT discovery until the supervision timeout dropped the link (`reason 0x208`, seen on the client as `GATT Protocol Error: Unlikely Error`); Android and BlueZ 5.64 were unaffected. Measured on Ubuntu 24.04 / BlueZ 5.72 after the fix: 30/30 reconnects, connect p50 1.4 s, subscribe 0.27 s.

## Boot Sequence

```mermaid
flowchart TD
    A[Power On / Reset] --> B[Init Serial 115200, GPIO9 BOOT, GPIO4 NeoPixel]
    B --> C[Load NVS state_v2 & led_count]
    C --> D[Render saved LED state immediately]
    D --> E[Configure HTTP routes & WiFi.persistent false]
    E --> F[Start SoftAP Xlightbox ch 6, TX 8.5 dBm, DNS:53, HTTP:80]
    F --> G[Start encrypted BLE GATT & advertising]
    G --> H[Enter main loop]
```

LEDs restore their last saved state **before** Wi-Fi or BLE starts, so lighting does not wait for a client connection.

## Runtime Flow

Each iteration of `loop()` runs:

1. `animateLight()` — updates `static` / `breathe` / `flow` frames (or 1 Hz blue blink if unbonded).
2. `processBle()` — handles framed BLE JSON requests and responses.
3. `lightble::keepAdvertising()` — self-heals BLE advertising (checked every 250 ms).
4. `dns.processNextRequest()` / `server.handleClient()` — serves Captive Portal & HTTP API (retries AP start every 5 s if down).
5. `checkResetButton()` — handles 3 s default reset and 8 s NVS factory reset.
6. `checkSerialStatus()` — responds to `?` on USB serial with read-only JSON diagnostics.
7. Auto-save check — commits pending changes to NVS after 1 s of inactivity.

## Control APIs

### Wi-Fi HTTP API (`http://192.168.4.1`)

| Method | Endpoint | Description |
|---|---|---|
| `GET` | `/api/v1/info` | Device info, `firmwareVersion`, `ledCount`, `maxLedCount`, `bonds`, `ota`, `otaPartition`, `otaPending` |
| `GET` | `/api/v1/state` | Current light state, pixels, brightness, effect, and read-only `phaseMs` |
| `POST` | `/api/v1/state` | Update `pixels`, `ledCount`, `on`, `brightness`, `effect`, `save` (`now`/`auto`/`none`) |
| `POST` | `/api/v1/save` | Immediately flush pending state to NVS |
| `POST` | `/api/v1/ble/reset` | Clear all BLE bonds and restart advertising (keeps light settings) |
| `POST` | `/api/v1/ota` | Upload a firmware image (multipart, field `firmware`) to the inactive OTA slot; reboots on success, keeps the old image on failure |

Example (`POST /api/v1/state`):

```json
{
  "pixels": [{"index": 0, "color": "#FF0000"}, {"index": 29, "color": "#0000FF"}],
  "on": true,
  "brightness": 60,
  "effect": {"type": "breathe", "periodMs": 4000, "minPercent": 10, "maxPercent": 100, "curve": "cosine"},
  "save": "now"
}
```

### BLE GATT API

- Uses the same state JSON wrapped in `{"op":"set","state":{...}}` over encrypted, bonded GATT characteristics (recommended ATT MTU `517`, max frame `512` B, max message `4096` B).
- Supports 1 active BLE central and up to **8 stored bonds**.
- Clear stale pairings via `POST /api/v1/ble/reset` over Wi-Fi, or by holding `BOOT` for **8 s**.

See [docs/api.en.md](docs/api.en.md), [docs/ble-api.en.md](docs/ble-api.en.md), [docs/integration.md](docs/integration.md), and [docs/openapi.yaml](docs/openapi.yaml) for full specifications.

## Project Structure

| Path | Description |
|---|---|
| `platformio.ini` | PlatformIO config (`espressif32@6.9.0`, `esp32-c3-devkitm-1`, NimBLE, NeoPixel, ArduinoJson) |
| `src/main.cpp` | Boot, LED animation, NVS persistence, SoftAP/DNS/HTTP API, BOOT reset, serial `?` status |
| `src/ble_transport.cpp` | Encrypted BLE GATT server, chunking, bond count/reset, advertising watchdog |
| `include/config.h` | Pinout (`GPIO4`, `GPIO9`), AP SSID/password fallback, TX power cap, LED defaults |
| `include/light_model.h`, `light_api.h` | State model, NVS record codec/migration, JSON validation |
| `include/ble_*.h` | BLE protocol framing and API definitions |
| `include/secrets.example.h` | Local Wi-Fi password template (copy to gitignored `include/secrets.h`) |
| `web/index.html` | Offline mobile web UI (embedded at build time into `include/web_page.h`) |
| `scripts/` | Build helpers (`embed_web.py`, `package_firmware.py`, `package_source.py`, `flash.py`, `test_native.py`) |
| `hardware/` | Wiring diagram (`wiring.svg`), `bom.csv`, and `netlist.csv` |
| `tests/` | Native C++ tests (`test_light.cpp`, `test_ble.cpp`) and Python/device tests |
| `docs/` | Detailed API, BLE, flashing, hardware, and validation documentation |

## Build & Flash

1. Copy `include/secrets.example.h` to `include/secrets.h` (optional; defaults to `12345678`).
2. Build with PlatformIO (automatically embeds `web/index.html` and packages `dist/Xlightbox-firmware.zip`):
   ```bash
   pio run
   ```
3. Flash using `scripts/flash.py` (see [docs/flashing.en.md](docs/flashing.en.md)):
   ```bash
   python -m pip install esptool==4.5.1
   python scripts/flash.py --port <SERIAL_PORT>
   ```

> **Power supply:** 72 WS2812 LEDs at full white draw up to ~4.3 A. Use a dedicated 5V/5A USB supply sharing ground with the ESP32-C3; do not power the strip from the board's 5V/3V3 pin. See [docs/hardware.md](docs/hardware.md).
