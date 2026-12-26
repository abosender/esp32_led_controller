# Android / Programmatic Control API v1

Firmware **2.0.0 and later** provides a JSON API whose base URL is **`http://192.168.4.1`**. The app first joins the password-protected `Xlightbox` Wi-Fi and calls the API directly; no Captive Portal login is required. Older firmware only has `/api/state` and `/api/light`, so reflash the device before using the newer API.

Machine-readable specification: [OpenAPI 3.0](openapi.yaml). Android integration: [connection, permissions, and Kotlin examples](android.md).

Firmware **2.1.0 and later** also provides a [BLE GATT API](ble-api.md) that shares this page's state/Update fields, validation, and NVS settings. HTTP paths remain compatible; info adds transports and BLE capability data. The last valid update actually applied by the device takes effect, whether it comes from Wi-Fi or BLE. Firmware **2.2.9 and later** provides Wi-Fi OTA (`POST /api/v1/ota`, see "Wi-Fi OTA firmware update" below).

Firmware **2.2.0 and later** adds `type:"flow"` (comet flow), `tail` (number of LEDs lit at the same time, 1-N, maximum 72), and `curve` (`linear`/`easeIn`/`easeOut`/`easeInOut`/`cosine`) to `effect`; `breathe` also accepts `curve`. **From 2.2.1**, the tail decays uniformly with gamma 1.8 from the head (1.0) down to 0, `effect.gamma` can be set from 0.5 to 3.0 (default 1.8; 1.0 is linear), and the head is always the brightest. **From 2.2.2**, the customer build derives the LED count from the compiled value instead of a fixed 8 (that build had 30). **From 2.2.3** the physical maximum for the customer build is 72 LEDs (`light::kCount=72`), while the number actually lit is a **runtime setting** `ledCount` (1-72, factory default 30): it lives in NVS namespace `xlightbox` / key `led_count` (uint8), is written immediately when it changes, is read back at boot, and falls back to the factory default of 30 when missing or invalid (`config::kDefaultLedCount`). Validation ranges and messages follow the active count N: `pixels must contain 1..N entries`, `pixel index must be an integer in 0..N-1`, `tail must be an integer in 1..N`, plus `ledCount must be an integer in 1..72`. Clients on 2.0/2.1 can still send only `static`/`breathe`; omitted new fields retain their current values.

## Endpoints

| Method | Path | Purpose |
|---|---|---|
| GET | `/api/v1/info` | Version, device ID, current and maximum LED count, effects, and limits |
| GET | `/api/v1/state` | Complete colors, effect, brightness, on/off, and storage status |
| POST | `/api/v1/state` | Update the specified fields in one request; unspecified fields stay unchanged |
| POST | `/api/v1/save` | Save the complete current configuration immediately |
| POST | `/api/v1/ble/reset` | Clear the BLE bonds and restart advertising (recover a stale pairing; from 2.2.5) |
| POST | `/api/v1/ota` | Upload a firmware image to the other OTA slot and reboot (Wi-Fi OTA; from 2.2.9) |

Fields of `GET /api/v1/info`:

| Field | Meaning |
|---|---|
| `apiVersion` | Always `1` |
| `firmwareVersion` | Firmware version string (this build is `2.2.9`) |
| `ota` / `otaPartition` | Whether Wi-Fi OTA is supported (`true` from 2.2.9); label of the running partition, `app0` or `app1` (subtypes `ota_0` / `ota_1`) |
| `otaPending` | From 2.2.9: whether this image is still waiting for confirmation (`true` right after booting from an OTA upload, until the 10 s hold passes) |
| `device` / `deviceId` | Always `Xlightbox`; `deviceId` is the AP MAC |
| `ledCount` / `maxLedCount` | Active count / physical maximum of 72 |
| `maxOutput` / `maxRequestBytes` / `autoSaveMs` | Output ceiling 128, request ceiling 4096, autosave 1000 ms |
| `bonds` | Number of BLE bonds stored on the board (from 2.2.8); `-1` means the bond store could not be read |
| `effects` / `curves` | Available effects and curves |
| `transports` / `ble` | Available transports plus BLE constants and `ready` |
| `breathe` / `flow` | Parameter ranges for the two effects |

POST uses `Content-Type: application/json` and `Content-Length`, with a maximum of 4096 bytes (`info.maxRequestBytes=4096`); anything larger returns 413 `payload_too_large` with the message `JSON body exceeds 4096 bytes`. Query parameters and chunked bodies are not used; the Kotlin example already sets a fixed-length transfer. Responses are always JSON and must not be cached. The Wi-Fi password is the access boundary; there is no additional API token. At most 4 Wi-Fi clients are supported, and the last update accepted by the device takes effect.

> Request bodies are capped at 4096 bytes, but a 72-pixel update is about 2.3 KB, so raise your
> client's 2 KB default POST body limit before testing. See the [integration guide](integration.md)
> for transport limits, frame counts, and end-to-end examples.

## Whole ring, single color, steady on

`POST /api/v1/state`:

```json
{"color":"#FFAA46","brightness":45,"on":true,"effect":{"type":"static"},"save":"now"}
```

`color` sets every currently active LED (30 by default; physical maximum 72). `brightness` is an integer from 0 to 100, and `on` is a JSON boolean. Changing only `color` does not stop an existing breathe effect; to switch to steady on you must send `effect.type=static`.

## Different color per LED

LED indices are `0` to `N-1` (N is the active LED count; the factory default is 30, i.e. `0` to `29`; the physical maximum is 72, i.e. `0` to `71`), starting from the first LED that receives data on the strip's DIN, in the order determined by the actual wiring; neither clockwise order nor index 0 being at the top is guaranteed. To confirm positions, first set the whole strip to black, then light index 0 alone.

```json
{
  "pixels": [
    {"index":0,"color":"#FF0000"},
    {"index":1,"color":"#FF8000"},
    {"index":24,"color":"#FFFF00"},
    {"index":35,"color":"#00FF00"},
    {"index":47,"color":"#00FFFF"},
    {"index":71,"color":"#FF00FF"}
  ],
  "brightness":50,
  "on":true,
  "effect":{"type":"static"},
  "save":"now"
}
```

To change only LED 3, send `{"pixels":[{"index":3,"color":"#FFFFFF"}],"save":"auto"}`. You can send 1 to N entries at a time (N is the active LED count); the other LEDs are retained. Neither `color` with `pixels` nor `ledCount` with `pixels` may appear together. Duplicate indices, out-of-range values, unknown fields, wrong types, and invalid color codes are all rejected, and the whole request is applied only after all validation passes. Each LED can use RGB values to adjust its relative brightness; `brightness` remains the overall strip brightness.

## Runtime LED count (`ledCount`)

`POST /api/v1/state`:

```json
{"ledCount":30,"save":"now"}
```

`ledCount` is an integer from 1 to 72 and defines how many LEDs are lit and the range of `pixels`; an out-of-range value returns 400 `invalid_argument` with the message `ledCount must be an integer in 1..72`. The change is **written to NVS immediately regardless of `save`** (a failed write returns 503 `storage_failed`, like a failed palette save), it does not repaint colors by itself, and it may be combined with `on`, `brightness`, `color`, `effect`, and `save` in one request. `ledCount` and `pixels` are mutually exclusive: sending both returns 400 `invalid_argument` with the message `ledCount and pixels are mutually exclusive`.

Lowering the count clamps a stored flow `tail` to N; colors at indices >= N stay in NVS and only render black, so raising the count again brings them back (measured: index 71 kept its color across a 72 to 30 to 72 round trip). `GET /api/v1/state` emits only the first N pixels (`ledCount` equals the number of entries); in `GET /api/v1/info`, `ledCount` is the active count, `maxLedCount` is the physical maximum of 72, and `flow.maxTail` equals the active count.

## Breathe

Make the current colors breathe in sync:

```json
{
  "on":true,
  "brightness":60,
  "effect":{"type":"breathe","periodMs":4000,"minPercent":10,"maxPercent":100,"curve":"cosine"},
  "save":"now"
}
```

| Field | Meaning / limits |
|---|---|
| `type` | `static`, `breathe`, or `flow`; required whenever an effect object is sent |
| `periodMs` | Full "dim to bright to dim" cycle, 500-60000 ms; initially 4000 |
| `minPercent` | Percentage of overall brightness at the dimmest point, 0-100; initially 10 |
| `maxPercent` | Percentage of overall brightness at the brightest point, 0-100; initially 100, must be >= minPercent |
| `curve` | `linear`/`easeIn`/`easeOut`/`easeInOut`/`cosine`; initially `cosine` |
| `phaseMs` | Read-only, appears only in state responses (from 2.2.4); current phase of breathe/flow, `0 <= phaseMs < periodMs`; 0 for `static` or when `periodMs` is 0. Requests do not accept this field |

Omitted parameters retain their previous values. All currently active LEDs use the same `curve` (default cosine) and the same phase while keeping their individual colors; this version does not provide per-LED period or phase. With overall brightness at 60% and a breathe range of 10-100%, the effective overall brightness varies between 6% and 60%, after which the `kMaxOutput=128` output limit is applied. `minPercent=0` turns the LEDs off at the bottom of the cycle; min=max gives a fixed multiplier.

The ESP32 keeps its own timing, so the effect continues while the app is offline. The target update interval is 20 ms (about 50 fps), and Flash is not written on every frame; slow or incomplete requests on the synchronous HTTP server can still delay the animation, so hard real-time behavior is not claimed.

On boot, on transition from off to on, or when `effect.type` (static/breathe/flow) changes, the effect restarts from its dimmest point / 0; changing only `periodMs`/`minPercent`/`maxPercent`/`tail`/`curve`/`gamma` retains the current phase. Phase is not saved and restarts from zero after a reboot.

- Stop breathing, keep the colors, and hold steady at the overall brightness: `{"effect":{"type":"static"},"save":"now"}`.
- Turn the light off but keep colors and effect: `{"on":false,"save":"now"}`.
- Turn the light back on: `{"on":true,"save":"now"}`.

## Flow

The comet-like flow is computed by the firmware itself; the app only sends the configuration once:

```json
{
  "on":true,
  "brightness":60,
  "pixels":[
    {"index":0,"color":"#FF0000"},{"index":1,"color":"#FF8000"},
    {"index":2,"color":"#FFFF00"},{"index":3,"color":"#00FF00"}
  ],
  "effect":{"type":"flow","periodMs":2000,"tail":3,"curve":"easeInOut"},
  "save":"now"
}
```

| Field | Meaning / limits |
|---|---|
| `periodMs` | Time for the head to travel once around the ring, 500-60000 ms; initially 4000 |
| `tail` | Number of LEDs lit at the same time (including the head), 1-N (N is the active LED count, maximum 72); initially 8 |
| `curve` | Curve applied to the head position, same options as above; initially `cosine` |
| `gamma` | Gamma for tail brightness, 0.5-3.0; initially 1.8. 1.0 is linear; larger values make the tail darker, smaller values make it more uniform |

The head is brightest (fixed at 1.0), and the `tail-1` LEDs behind it dim according to `factor = pow(1 - distance/tail, gamma)`; LEDs that are not part of the tail are fully off. At the end the flow wraps around to index 0. `/api/v1/info` returns `flow.gamma` as `{min:0.5,max:3.0,default:1.8}`. Colors come from the current `pixels`, so you can send the colors first and then the flow, or send both in the same request. The firmware updates every 20 ms (about 50 fps) and does not write Flash on every frame, so the effect continues while the app is offline.

## Saving and preview

| `save` | Behavior |
|---|---|
| `auto` (default) | Enables auto-save; writes to NVS about 1 second after configuration changes stop |
| `now` | Responds only after the save succeeds immediately, then keeps auto-save enabled |
| `none` | Applies to RAM only and cancels any pending auto-save for the current state |

Use `none` while the app is dragging, and send the final configuration with `now` when the drag is released. You can also `POST /api/v1/save` with a body of `{}` or an empty body to save the **complete** current state and re-enable auto-save.

`none` is a policy for the whole device, not a private draft; another client that later sends `auto`/`now` or operates the web page may save the complete state as it exists at that moment. In multi-user situations, put the complete colors/effect you want to save together with `save=now` in a single state request.

`saved=true` means the current configuration is identical to the last successfully saved content. A timeout does not mean the device failed to apply the update; use GET to confirm or resend the same configuration. Identical content does not increase `revision`, does not write again, does not restart breathing, and the save policy is still handled as requested.

## BLE bond reset

When the phone still holds a bond for the device but the board no longer has the key (reflashed firmware, cleared NVS, or a corrupted bond record), the central stops at `AuthenticationFailed` during pairing, can never complete encryption, and therefore cannot control the device over BLE. From 2.2.5 you can clear every bond on the board over Wi-Fi so the phone can pair again:

```text
POST /api/v1/ble/reset
```

No body and no query parameters. Success returns 200 with `Cache-Control: no-store`:

```json
{"apiVersion":1,"bleReset":true}
```

The board first disconnects any connected central, deletes all stored bonds (`ble_store_clear()`), and then restarts advertising. Only POST is accepted; any other method returns 405 `method_not_allowed` (`Allow: POST`), and GET never triggers it. When BLE is not initialized the reply is 503:

```json
{"error":{"code":"unavailable","message":"BLE is not initialized"},"applied":false}
```

After clearing, also "forget" the device in the phone's Bluetooth settings before pairing again, otherwise some phones keep reusing the cached OS key and keep failing. This endpoint touches only the BLE bonds and advertising: it does not change LED state, `ledCount`, the NVS light record, the Wi-Fi AP, `revision`, or any other HTTP behavior.

## Wi-Fi OTA firmware update

From firmware **2.2.9**, new firmware can be uploaded over the board's own `Xlightbox` AP without USB. The partition table already has two OTA slots named `app0` (subtype `ota_0`) and `app1` (subtype `ota_1`), 1.25 MB each, with `otadata`: the upload streams into the **inactive** slot, the image is verified, and only then is the boot slot switched. About 0.5 s after the success response the firmware reboots itself; afterwards `firmwareVersion` and `otaPartition` in `GET /api/v1/info` show the new version and slot.

```text
POST /api/v1/ota
Content-Type: multipart/form-data (file field name firmware)
```

```bash
curl -F firmware=@firmware.bin http://192.168.4.1/api/v1/ota
```

Success returns 200 with `Cache-Control: no-store`:

```json
{"apiVersion":1,"ota":true,"bytes":1019188,"reboot":true}
```

`bytes` is the number of image bytes received; `reboot=true` means a reboot is scheduled. The LED animation stops once the reboot is scheduled (no more flashing), and Wi-Fi and BLE drop briefly. The web page's "Firmware update" block uses the same endpoint.

Failures never return 200:

| HTTP | error.code | Meaning |
|---|---|---|
| 400 | `invalid_argument` | No multipart file part (`Send the image as a multipart file part`), a duplicate / upload already in progress, or an image smaller than 64 KB (`Firmware image is smaller than 65536 bytes`) |
| 405 | `method_not_allowed` | Not POST; `Allow: POST` |
| 422 | `ota_failed` | `Update` write or image verification failed; `message` is `Update.errorString()` |

Failure shape:

```json
{"apiVersion":1,"ota":false,"error":{"code":"ota_failed","message":"..."}}
```

On failure the board does not reboot and does not switch slots; the old firmware keeps running. **Do not cut power during an update**; an interrupted upload only leaves an incomplete image in the other slot, while the current firmware remains intact and running. Access control is the same as the rest of the API — the AP password (example `12345678`) is the only gate; there is no extra token or signature check.

### Rollback (from 2.2.9)

The bootloader has app rollback enabled, so a freshly uploaded image boots in the **pending verify** state (`ESP_OTA_IMG_PENDING_VERIFY`):

- The firmware waits until the Wi-Fi AP is up, then holds for **10 s** (`config::kOtaVerifyMs`); if it is still healthy it calls `esp_ota_mark_app_valid_cancel_rollback()` and `otaPending` turns from `true` to `false`.
- If the new image crashes, panics or is reset during that 10 s, the bootloader **switches back to the previous slot** on the next boot (the old firmware and version return).
- Limits: this covers only "does not reach confirmation". Once an image has confirmed itself and breaks later, there is no automatic rollback — upload the old image again or reflash over USB.

The settings page shows the current `firmwareVersion` and `otaPartition` (with a "pending" marker while waiting for confirmation).

## State response

GET, and a successful POST to state or save, all return the same structure:

```json
{
  "apiVersion":1,"revision":2,"on":true,"brightness":60,"ledCount":72,
  "pixels":[
    {"index":0,"color":"#FF0000"},{"index":1,"color":"#FF4000"},
    {"index":2,"color":"#FF8000"},{"index":3,"color":"#FFBF00"},
    {"index":4,"color":"#FFFF00"},{"index":5,"color":"#BFFF00"},
    {"index":6,"color":"#80FF00"},{"index":7,"color":"#40FF00"},
    {"index":8,"color":"#00FF00"},{"index":9,"color":"#00FF40"},
    {"index":10,"color":"#00FF80"},{"index":11,"color":"#00FFBF"},
    {"index":12,"color":"#00FFFF"},{"index":13,"color":"#00BFFF"},
    {"index":14,"color":"#0080FF"},{"index":15,"color":"#0040FF"},
    {"index":16,"color":"#0000FF"},{"index":17,"color":"#4000FF"},
    {"index":18,"color":"#8000FF"},{"index":19,"color":"#BF00FF"},
    {"index":20,"color":"#FF00FF"},{"index":21,"color":"#FF00BF"},
    {"index":22,"color":"#FF0080"},{"index":23,"color":"#FF0040"},
    {"index":24,"color":"#FF0000"},{"index":25,"color":"#FF4000"},
    {"index":26,"color":"#FF8000"},{"index":27,"color":"#FFBF00"},
    {"index":28,"color":"#FFFF00"},{"index":29,"color":"#BFFF00"},
    {"index":30,"color":"#80FF00"},{"index":31,"color":"#40FF00"},
    {"index":32,"color":"#00FF00"},{"index":33,"color":"#00FF40"},
    {"index":34,"color":"#00FF80"},{"index":35,"color":"#00FFBF"},
    {"index":36,"color":"#00FFFF"},{"index":37,"color":"#00BFFF"},
    {"index":38,"color":"#0080FF"},{"index":39,"color":"#0040FF"},
    {"index":40,"color":"#0000FF"},{"index":41,"color":"#4000FF"},
    {"index":42,"color":"#8000FF"},{"index":43,"color":"#BF00FF"},
    {"index":44,"color":"#FF00FF"},{"index":45,"color":"#FF00BF"},
    {"index":46,"color":"#FF0080"},{"index":47,"color":"#FF0040"},
    {"index":48,"color":"#FF0000"},{"index":49,"color":"#FF4000"},
    {"index":50,"color":"#FF8000"},{"index":51,"color":"#FFBF00"},
    {"index":52,"color":"#FFFF00"},{"index":53,"color":"#BFFF00"},
    {"index":54,"color":"#80FF00"},{"index":55,"color":"#40FF00"},
    {"index":56,"color":"#00FF00"},{"index":57,"color":"#00FF40"},
    {"index":58,"color":"#00FF80"},{"index":59,"color":"#00FFBF"},
    {"index":60,"color":"#00FFFF"},{"index":61,"color":"#00BFFF"},
    {"index":62,"color":"#0080FF"},{"index":63,"color":"#0040FF"},
    {"index":64,"color":"#0000FF"},{"index":65,"color":"#4000FF"},
    {"index":66,"color":"#8000FF"},{"index":67,"color":"#BF00FF"},
    {"index":68,"color":"#FF00FF"},{"index":69,"color":"#FF00BF"},
    {"index":70,"color":"#FF0080"},{"index":71,"color":"#FF0040"}
  ],
  "effect":{"type":"breathe","periodMs":4000,"minPercent":10,"maxPercent":100,"tail":8,"curve":"cosine","gamma":1.8,"phaseMs":1353},
  "saved":true,"storageOk":true,"savePolicy":"auto","maxOutput":128,"applied":true
}
```

`effect.phaseMs` is a read-only field added in 2.2.4: the current phase of breathe/flow in ms (`0 <= phaseMs < periodMs`), and 0 for `static` or when `periodMs` is 0. A UI can align to the board's live phase with `animStart = now - phaseMs` instead of assuming the animation starts when the request is sent; the residual error is one round trip. Requests do not accept `phaseMs`.

The response returns the configuration, not the instantaneous PWM of the breathing effect. `revision` increases only when colors, brightness, on/off, or effect parameters change; it resets to zero on boot, can wrap as a 32-bit value, and is not a version number or lock across reboots. `savePolicy` returns `auto` or `none`. `ledCount` is the active count, and `pixels` lists exactly that many entries (the example above is 72, i.e. 0-71; the factory default is 30, i.e. 0-29). Having the app read the state every 1-2 seconds is enough to stay in sync.

## Errors

| HTTP | error.code | Description |
|---|---|---|
| 400 | `invalid_json`/`invalid_argument` | Format, type, field, or range error; the configuration is not modified |
| 404 | `not_found` | Unknown `/api/v1/*` |
| 405 | `method_not_allowed` | Wrong method; the Allow header lists the allowed methods |
| 413 | `payload_too_large` | JSON exceeds 4096 bytes |
| 415 | `unsupported_media_type` | Content-Type is not application/json |
| 422 | `ota_failed` | Firmware image write or verification failed, `/api/v1/ota` only; no reboot, no slot switch |
| 503 | `storage_failed` | Applied but the immediate save failed; returns the full state plus error, applied=true |
| 503 | `unavailable` | BLE not initialized (or the bond clear failed), only for `/api/v1/ble/reset`; nothing is changed |

Generic error: `{"error":{"code":"invalid_argument","message":"pixel index must be an integer in 0..71"},"applied":false}`.

On 503, do not display "saved"; the firmware retries in auto-save mode. If NVS initialization fails, a reboot or a partition check is required. The 4096-byte limit is enforced in the application handler; the underlying WebServer reads the request first, so it is not a network-level protection against arbitrarily large requests exhausting memory. This interface is intended for local AP control.

## Legacy web page compatibility

`GET /api/state` and `POST /api/light` keep the original form-urlencoded interface. In the legacy GET, color represents LED 0, and the added `advanced` flag indicates a per-LED configuration or a breathe effect. The legacy POST explicitly switches back to whole-ring single-color steady on, including the web page's save, on/off, and brightness operations; the web page displays this notice, and polling alone does not change the app's effect.

The legacy POST requires `color=#RRGGBB`, `brightness=0..100`, and `on=0|1`; `save=1` saves immediately, while `save=0` or omitting it means auto-save. The legacy endpoints keep compatible error formats and the same 404 behavior for wrong methods.

## NVS and upgrades

Namespace `xlightbox` / key `state_v2` uses a single 237-byte blob (v6) storing the format tag, the 72 RGB values, overall brightness, on/off, effect, `gammaQ` (gamma times 50), and CRC32, avoiding per-field writes that would produce mixed configurations. The version byte is 6 (byte 4 also records the LED count, 72), `gammaQ` is at byte 16, and the colors start at byte 17 (21 + 72×3). Reading checks the length, format, CRC, and ranges; invalid data falls back to the warm-yellow default.

The active LED count is stored separately under the same namespace in key `led_count` (uint8, 1-72): it is written immediately on change, read back at boot, and treated as the factory default of 30 when missing or out of range. The palette remains the fixed 237-byte v6 record with 72 colors, so changing the count never rewrites the palette; colors above the active count stay in the record and reappear when the count is raised.

Legacy formats remain readable: v2 (42 bytes = 18 + 8×3), v3 (44 bytes), and v4 (45 bytes) from the 8-LED firmware, plus v5 (111 bytes = 21 + 30×3) from the 30-LED build; v2/v3 load with gamma 1.8, and v4/v5 read `gammaQ` from byte 16 (25-150, corresponding to gamma 0.5-3.0). On migration the stored colors are kept (LEDs 0-7 for v2-v4, LEDs 0-29 for v5), the remaining LEDs (8-71 for v2-v4, 30-71 for v5) are filled with the default warm yellow `#FFAA46`, gamma/tail/curve are preserved, and the next save writes v6. Legacy pre-release v4 records from the earlier curve-strength build have the same length and offsets, so their byte 16 (formerly curveStrength, 100 on real boards) is interpreted as gamma 2.0; the legacy Loop curve value 5 is treated as corrupt under the five curve models. The current API does not accept `curveStrength`/`loop`; the above describes only the compatible read behavior for legacy NVS records.

The legacy `state` 64-bit value is read only when `state_v2` does not exist, and is converted to the whole strip of the same color in steady on mode, completing migration after an auto-save. The legacy key is retained but no longer synchronized; downgrading reads the old value rather than the latest configuration from the newer firmware, and older firmware cannot display per-LED or breathe settings.

After saving, colors, mode, and parameters can be restored; an uncommitted RAM preview may be lost. Holding BOOT for three seconds restores warm yellow, 45%, whole-ring single-color steady on, and saves it; the LED count is treated as hardware configuration and is **not** restored, so the stored value is kept. See the [Espressif Preferences API](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/preferences.html).

## USB diagnostics and networking

Sending `?` at 115200 baud returns a diagnostic JSON, whose summary is the color of LED 0. `apReady=true` only means initialization succeeded and does not prove that a phone receives the signal. The second line contains the channel, the hidden flag, the SSID comparison, and `txPowerQuarterDbm`; 34 means the configured power limit of 8.5 dBm and is not an RF measurement. Firmware 2.1.0 adds a third line with firmwareVersion, bleReady, bleConnected, and bleEncrypted; bleReady means the initial advertising started successfully and does not mean a phone has received it. See the [Espressif Wi-Fi API](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32c3/api-reference/network/esp_wifi.html).

The AP has no external route, and HTTP has no TLS. Android should bind requests to the device Wi-Fi Network. Native apps do not need CORS; the firmware does not add cross-origin browser access. The new effects do not change the existing Captive Portal routes.
