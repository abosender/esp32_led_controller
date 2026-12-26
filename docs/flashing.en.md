# Xlightbox Flashing Instructions

Applies to: ESP32-C3 SuperMini, 4 MB flash, native USB. The SSID is `Xlightbox`; when no local configuration has been created, the public example password is `12345678`.

Before building, copy `include/secrets.example.h` to `include/secrets.h` and set `XLIGHTBOX_AP_PASSWORD` to your own 8–63 character ASCII password. `secrets.h` is excluded from Git and from the source package, so your local password is never uploaded with the public source. A password change only takes effect on the device after rebuilding and reflashing.

## Before connecting to a computer

First unplug the external 5 V supply and the LED strip harness, then connect the SuperMini to the computer with a USB cable that **carries data**. The LED strip is powered by its own 5 V USB supply; do not power it from the dev board. Do not connect the external 5 V supply and the computer USB at the same time. When flashing is finished, unplug the computer USB first, then restore the LED strip and the external supply.

## Python environment (venv)

`flash.py` calls `python -m esptool` with the same Python that runs it, so that environment must have esptool 4.5.1 installed. Use a dedicated venv so the system Python stays clean:

Windows (PowerShell):

```powershell
python -m venv .venv
.\.venv\Scripts\Activate.ps1
python -m pip install --upgrade pip
python -m pip install esptool==4.5.1
python -m esptool version
```

Linux / macOS:

```bash
python3 -m venv .venv
source .venv/bin/activate
python -m pip install --upgrade pip
python -m pip install esptool==4.5.1
python -m esptool version
```

`python -m esptool version` must report 4.5.1; `No module named esptool` means the venv is not active. The venv **only needs to be created once**; from then on, each flashing session only needs activation (`.\.venv\Scripts\Activate.ps1` or `source .venv/bin/activate`) — do not delete the folder, or esptool has to be installed again. Keep it active and run `python flash.py --port COM5`, then `deactivate` when you are done. If PowerShell blocks the activation script, run `Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass` first, or use `.venv\Scripts\activate.bat` from cmd instead. If a PlatformIO `.venv` already exists, `pip install esptool==4.5.1` inside it is enough; `pio run -t upload` does not need this step.

## Method 1: PlatformIO source project

Install the PlatformIO IDE extension for VS Code, open the project folder that contains `platformio.ini`, select the `xlightbox` environment, then Build and Upload. Or use the PlatformIO CLI:

```powershell
pio run
pio device list
pio run -t upload --upload-port COM5
pio device monitor --port COM5 --baud 115200
```

If PlatformIO is installed in the local `.venv`, you can use `.\.venv\Scripts\pio.exe` instead of `pio`; the public repository does not include a virtual environment. `COM5` is an example — use your actual port number. Seeing only COM1 does not mean an ESP32 was detected; compare the list before and after plugging the board in.

Pinned dependencies are PlatformIO Espressif32 6.9.0 (Arduino-ESP32 2.0.17), Adafruit NeoPixel 1.12.3, ArduinoJson 6.21.5 and NimBLE-Arduino 2.3.6. The board uses the ESP32-C3-DevKitM-1 4 MB build configuration, with the SuperMini's native USB CDC and DIO/40 MHz already set; this does not treat the DevKitM pin layout as the SuperMini pin layout.

The web page is embedded from `web/index.html` into `include/web_page.h` at build time; **no filesystem upload is needed**. After changing the page, just Build/Upload again. Do not edit the generated header directly.

## Method 2: flash prebuilt binaries directly

Build first with `pio run`, which produces a local `dist/Xlightbox-firmware.zip`. Unzip it and run `flash.py` in a terminal that has the **venv activated**; the public repository does not ship prebuilt files containing a private password. Unzip that package and open a terminal in the unzipped folder:

```powershell
python -m pip install esptool==4.5.1
python flash.py --port COM5
```

If flashing is unreliable, use `python flash.py --port COM5 --baud 115200` instead. The four image addresses are:

| Address | File |
|---|---|
| `0x0000` | `bootloader.bin` |
| `0x8000` | `partitions.bin` |
| `0xE000` | `boot_app0.bin` |
| `0x10000` | `firmware.bin` |

This layout keeps the NVS area at `0x9000–0xDFFF` and does not perform a full chip erase, so updating with the same partition table preserves the lighting settings. Only if the board previously ran firmware with a different partition table and reports NVS errors should you consider `python -m esptool --chip esp32c3 --port COM5 erase_flash` followed by a reflash; **that operation erases the old settings**.

`SHA256SUMS.txt` provides checksums for the binary files. This package and its firmware contain a configured Wi-Fi password and should not be treated as a credential-free public example.

## Cannot connect / no serial port

1. Try another data cable and USB port, and confirm the system detects a USB Serial/JTAG device.
2. Hold BOOT, press and release RESET, release BOOT, then start Upload; alternatively hold BOOT while plugging in USB, then release it.
3. After entering download mode the port number may change — run `pio device list` again.
4. Press RESET once after Upload. In the 2026-11-30 COM3 test on real hardware, the flasher's automatic reset did not bring the AP up, and a manual RESET started it normally. If flashing succeeded but Xlightbox is not visible, do this step first. The program does not wait for a serial monitor, so unplugging the computer and switching to a power supply also starts it.

While the USB serial port stays connected, you can send `?` at 115200 baud to query read-only JSON status: AP initialisation state, connection count, current colour/brightness, save state and uptime, plus the channel, hidden flag and transmit power limit reported by the driver; Wi-Fi passwords are not output. The port may disappear after a reboot or after switching to a charger, so re-check the actual COM port. A response was obtained successfully on COM4 on 2026-12-03; field descriptions are in [USB diagnostics](api.md#usb-診斷與網路).

## First use

The new JSON API requires firmware 2.0.0 and later (the customer build is currently 2.2.9, hardware maximum 72 LEDs, 30 enabled by default); after flashing, confirm the version with `GET /api/v1/info`. Existing single-colour settings migrate automatically; the new colour schemes and breathing parameters use new NVS keys. For the detailed upgrade/downgrade behaviour see the [API documentation](api.md#nvs-與升級).

From 2.2.9 firmware can be updated over Wi-Fi (join `Xlightbox`, open the page's "Firmware update" block, or `curl -F firmware=@firmware.bin http://192.168.4.1/api/v1/ota`) so a board inside its housing no longer needs USB; the partition table already has the two OTA slots `app0`/`app1`. Versions 2.2.8 and earlier have no OTA receiver, so **the first update to 2.2.9 still needs USB**; afterwards Wi-Fi updates work. A failed upload leaves the old firmware running. From 2.2.9 the bootloader rolls back: a new image that does not confirm within 10 s (crash or reset) returns to the previous slot automatically; a problem found after confirmation still needs another upload or USB reflash. See [API documentation](api.md#wi-fi-ota-firmware-update).

Controlling BLE and Wi-Fi at the same time requires 2.1.0 and later and keeps the original partition and `state_v2`. The 2.0.0 flashed earlier does not include BLE; update first, then pair according to the [BLE API](ble-api.md). The third line of USB `?` shows the version and the BLE initialisation / connection / encryption state. The 72 LEDs, MTU-517 fragmentation and v2–v5 NVS migration of 2.2.3 have been accepted on real hardware; see the [validation record](validation.md).

From 2.2.0, effect adds a native `flow` (`tail` 1–N, where N is the current `ledCount`; five `curve` options) and a breathe `curve`; from 2.2.1 the tail defaults to gamma 1.8 (the head stays at maximum brightness) and can be adjusted with `effect.gamma` between 0.5 and 3.0. 2.2.2 is the customer 30-LED version; from 2.2.3 the customer build's hardware maximum is 72 LEDs (`config::kLedCount=72`), while the actual LED count is the runtime `ledCount` setting (1–72, factory default 30, stored in NVS as `led_count`; if missing or invalid it falls back to 30, and a board with an erased NVS also runs 30 LEDs; adjust it with `{"ledCount":N}` in `POST /api/v1/state` or with the app's LEDs control). BLE recommends MTU 517, a single frame limit of 512 bytes, a full message limit of 4096 bytes and an HTTP body limit of 4096 bytes; older MTU-247 clients still work. Once the app detects `flow` in `effects` it sends the configuration only once and the board animates by itself. NVS still uses the `state_v2` key; old v2/v3/v4 (8 LEDs) and v5 (30 LEDs) data is read automatically and upgraded to 237-byte v6 on the next save (LEDs 8–71 in v2–v4 and LEDs 30–71 in v5 are filled with warm white `#FFAA46`). 2.2.9 adds Wi-Fi OTA (`POST /api/v1/ota`, see above).

After reconnecting the LED strip and the 5 V supply, the strip defaults to warm white `#FFAA46` at 45% brightness. A 72-LED strip needs its own 5 V/5 A supply sharing ground with the dev board; do not power it from the dev board. Connect the phone to the password-protected `Xlightbox` and open the configuration page that pops up; if it does not pop up, enter **http://192.168.4.1/** in a browser (use HTTP explicitly).

This AP only provides lighting configuration and no internet access. When the phone asks, choose "keep the connection / use this network anyway". After adjusting, wait until the screen shows "saved" before cutting power; colour, brightness and on/off state are restored next time. Wi-Fi remains available after the lights are switched off.

Once boot has finished, holding BOOT on the board for about 3 seconds restores and saves the warm-white defaults; SSID and password are unaffected. **8 seconds** erases the entire NVS (settings, LED count and BLE bonds) and reboots to factory defaults. After the erase there are no BLE bonds, so the strip blinks pure blue once per second (0.5 s on / 0.5 s off) until a phone completes pairing; this is a service indicator, it blinks even when the light switch is off, and normal lighting resumes immediately after a successful pairing or when a central connects. Release BOOT before pressing it again — holding BOOT during power-on is the chip download mode, not the restore or erase function.
