# Xlightbox Integration Guide

Audience: application engineers controlling an Xlightbox board. API v1, firmware 2.2.3 customer
build. Wi-Fi (HTTP) and BLE share one state, one validator, and one saved configuration; the last
valid update the device actually applied wins, whichever transport sent it.
Reference: [HTTP API](api.en.md), [BLE API](ble-api.en.md), [OpenAPI 3.0](openapi.yaml).

## 1. Choose a link

| | Wi-Fi (HTTP) | BLE (GATT) |
|---|---|---|
| Connect | Join AP `Xlightbox`, WPA2 password, `http://192.168.4.1` | Scan by service UUID, GATT connect, system pairing (Just Works) |
| Internet | None; the AP has no route anywhere | Not needed; the Wi-Fi AP stays up |
| Clients | Up to 4 Wi-Fi clients | 1 BLE central (Wi-Fi still up to 4) |
| Auth | Wi-Fi password only, no API token, no TLS | Encrypted link required, bond stored by the OS |
| Payload | Request body ≤ 4096 bytes | Message ≤ 4096 bytes, split into frames |
| Best for | Setup, desktop tooling, batch updates | Phone apps that must not disturb phone Wi-Fi |

Both links can be active at once, but they are not two independent radios: they share the 2.4 GHz
front end, so simultaneous-use latency and range must be measured on site.

## 2. Transport limits: read this first

### HTTP

| Limit | Value |
|---|---|
| Request body | ≤ 4096 bytes (`info.maxRequestBytes`); larger returns 413 |
| Client body cap | Must allow POST bodies **larger than 2 KB**. Many HTTP libraries default to 2 KB and truncate or reject a 72-pixel `set` |
| Framing | Fixed `Content-Length` required; no chunked bodies, no query parameters |
| Content-Type | `application/json`; anything else returns 415 |
| Timeouts (reference client) | connect 3000 ms, read 5000 ms; responses are never cached |

A 72-pixel `POST /api/v1/state` body is about 2.3 KB: it fits 4096 but overruns a 2 KB default. The
4096-byte check runs in the application handler after the server has read the request, so it is not
a network-level guard.

### BLE

| Limit | Value |
|---|---|
| MTU to request | 517 (`requestMtu(517)`); use the value the callback reports, assume 23 if negotiation fails |
| Frame cap | `min(MTU - 3, 512)`; payload = cap − 6 header bytes = MTU − 11 |
| Payload by MTU | 506 B at 517, 238 B at 247, 14 B at 23 |
| Message | ≤ 4096 bytes per direction (`info.ble.maxMessageBytes`), decoded only after reassembly |

At MTU 517 a 72-pixel `set` (2362 bytes) is 5 frames, a 72-pixel `get` reply (2525 bytes) is 5
frames, a single `color` reply (≈ 0.2 KB) is 1 frame, and a 4096-byte message is 9 frames
(8 × 506 + 48). A smaller MTU multiplies frames and latency: the same `set` needs 10 frames at MTU
247 and more than 150 at MTU 23, so negotiate the largest MTU the peer supports.

## 3. Wi-Fi quick start

1. Join the `Xlightbox` AP with the WPA2 password, set at build time (`XLIGHTBOX_AP_PASSWORD`, 8-63
   ASCII; the public example build uses `12345678`). Android must bind requests to this network.
2. `GET /api/v1/info`: confirm `apiVersion` 1, record `ledCount` (active) and `maxLedCount` (72).
3. `GET /api/v1/state`: render one block per `pixels` entry before writing anything.
4. `POST /api/v1/state`: only the fields you send change.
5. Persist with the `save` policy or `POST /api/v1/save`.

```bash
curl -s http://192.168.4.1/api/v1/info
curl -s http://192.168.4.1/api/v1/state
curl -s -X POST http://192.168.4.1/api/v1/state -H 'Content-Type: application/json' \
  -d '{"color":"#1A47FF","save":"now"}'
curl -s -X POST http://192.168.4.1/api/v1/state -H 'Content-Type: application/json' \
  -d '{"ledCount":30}'
curl -s -X POST http://192.168.4.1/api/v1/save -H 'Content-Type: application/json' -d '{}'
```

`{"ledCount":30}` changes only the runtime count: NVS is written immediately and nothing is
repainted. The last call saves the complete current state; its body must be `{}` or empty.

Per-pixel configuration for all 72 LEDs (valid as shown; keep the client body cap above 2 KB):

```json
{
  "on": true,
  "brightness": 60,
  "pixels": [
    {"index":0,"color":"#FF0000"},{"index":1,"color":"#FF4000"},{"index":2,"color":"#FF8000"},{"index":3,"color":"#FFBF00"},
    {"index":4,"color":"#FFFF00"},{"index":5,"color":"#BFFF00"},{"index":6,"color":"#80FF00"},{"index":7,"color":"#40FF00"},
    {"index":8,"color":"#00FF00"},{"index":9,"color":"#00FF40"},{"index":10,"color":"#00FF80"},{"index":11,"color":"#00FFBF"},
    {"index":12,"color":"#00FFFF"},{"index":13,"color":"#00BFFF"},{"index":14,"color":"#0080FF"},{"index":15,"color":"#0040FF"},
    {"index":16,"color":"#0000FF"},{"index":17,"color":"#4000FF"},{"index":18,"color":"#8000FF"},{"index":19,"color":"#BF00FF"},
    {"index":20,"color":"#FF00FF"},{"index":21,"color":"#FF00BF"},{"index":22,"color":"#FF0080"},{"index":23,"color":"#FF0040"},
    {"index":24,"color":"#FF0000"},{"index":25,"color":"#FF4000"},{"index":26,"color":"#FF8000"},{"index":27,"color":"#FFBF00"},
    {"index":28,"color":"#FFFF00"},{"index":29,"color":"#BFFF00"},{"index":30,"color":"#80FF00"},{"index":31,"color":"#40FF00"},
    {"index":32,"color":"#00FF00"},{"index":33,"color":"#00FF40"},{"index":34,"color":"#00FF80"},{"index":35,"color":"#00FFBF"},
    {"index":36,"color":"#00FFFF"},{"index":37,"color":"#00BFFF"},{"index":38,"color":"#0080FF"},{"index":39,"color":"#0040FF"},
    {"index":40,"color":"#0000FF"},{"index":41,"color":"#4000FF"},{"index":42,"color":"#8000FF"},{"index":43,"color":"#BF00FF"},
    {"index":44,"color":"#FF00FF"},{"index":45,"color":"#FF00BF"},{"index":46,"color":"#FF0080"},{"index":47,"color":"#FF0040"},
    {"index":48,"color":"#FF0000"},{"index":49,"color":"#FF4000"},{"index":50,"color":"#FF8000"},{"index":51,"color":"#FFBF00"},
    {"index":52,"color":"#FFFF00"},{"index":53,"color":"#BFFF00"},{"index":54,"color":"#80FF00"},{"index":55,"color":"#40FF00"},
    {"index":56,"color":"#00FF00"},{"index":57,"color":"#00FF40"},{"index":58,"color":"#00FF80"},{"index":59,"color":"#00FFBF"},
    {"index":60,"color":"#00FFFF"},{"index":61,"color":"#00BFFF"},{"index":62,"color":"#0080FF"},{"index":63,"color":"#0040FF"},
    {"index":64,"color":"#0000FF"},{"index":65,"color":"#4000FF"},{"index":66,"color":"#8000FF"},{"index":67,"color":"#BF00FF"},
    {"index":68,"color":"#FF00FF"},{"index":69,"color":"#FF00BF"},{"index":70,"color":"#FF0080"},{"index":71,"color":"#FF0040"}
  ],
  "effect": {"type": "static"},
  "save": "now"
}
```

Shorter messages: fewer `pixels` entries (the rest are retained) or `color`. `save` is shared by all
clients on both transports:

| `save` | Behavior |
|---|---|
| `auto` (default) | Writes NVS about 1 s after changes stop (`info.autoSaveMs`) |
| `now` | Saves before responding, then keeps auto-save enabled |
| `none` | RAM only; also cancels the pending auto-save until a later `auto` / `now` / save |

Use `none` while a slider is dragged (one coalesced in-flight request), then send final values with
`now`; `none` is device-wide, not a private draft.

## 4. BLE quick start

| Item | Value |
|---|---|
| Advertising name | `Xlightbox` (full name may be in the scan response) |
| Service UUID | `67d4c100-8c7a-4b75-9f55-23d61482a001` |
| Command characteristic | `67d4c101-8c7a-4b75-9f55-23d61482a001`, Write with response, encryption required |
| Response characteristic | `67d4c102-8c7a-4b75-9f55-23d61482a001`, Indicate, encrypted connections only |
| Response CCCD | `00002902-0000-1000-8000-00805f9b34fb`, write `02 00` |
| Pairing | System pairing and bonding, Just Works: no PIN, no MITM check, no device whitelist |

Scan by service UUID, never by name alone; distinguish boards with `info.deviceId` (the AP MAC, not
the BLE address). Sequence: scan → connect → pair/bond → discover → `requestMtu(517)` →
`setCharacteristicNotification(response, true)` → CCCD `02 00` → `info`, then `get`. Frame v1 is a
6-byte header plus a non-empty payload.

| Offset | Size | Content |
|---|---|---|
| 0 | 1 | Version, fixed `01` |
| 1 | 1 | Flags: bit0 START, bit1 END; `03` for a single frame |
| 2 | 2 | requestId, little endian, 1-65535; the response reuses it |
| 4 | 2 | sequence, little endian, from 0 per message |
| 6 | n | UTF-8 JSON bytes; decode only after reassembly |

One JSON message per request: `{"op":"info"}`, `{"op":"get"}`, `{"op":"save"}`, and
`{"op":"set","state":{"ledCount":30}}`. A RAM preview of one LED looks like
`{"op":"set","state":{"pixels":[{"index":3,"color":"#55AAFF"}],"save":"none"}}`. A complete `set`:

```json
{"op":"set","state":{"color":"#FFAA46","brightness":45,"on":true,"effect":{"type":"static"},"save":"now"}}
```

`op` is case-sensitive; unknown fields, and an extra `state` on `info`/`get`/`save`, are rejected.
`state` is the HTTP `Update` schema and `ledCount` stays mutually exclusive with `pixels`.

A response is `{"status":200,"body":{...}}`, reassembled before parsing: `body` is the complete state
for `get`/`set`/`save` and the info document for `info`. `status` is application-level, not GATT:
200 success; 400 with `error.code` = `invalid_json` or `invalid_argument` and `applied=false`
(nothing applied); 503 with the full state plus `storage_failed` and `applied=true`.

Flow control:

- Write every fragment with response, wait for the callback, and reassemble by requestId/sequence.
  The firmware sends one indication at a time and waits for the ATT acknowledgment (Android does
  this automatically); wait for END before parsing.
- Limits: 10 s to acknowledge one indication, 10 s between fragments of an unfinished request, 30 s
  recommended timeout for a whole request.
- No state push. Poll `{"op":"get"}` every 1-2 s to pick up Wi-Fi-side changes.

## 5. Field summary

| Field | Range / values | Notes |
|---|---|---|
| `on` | `true` / `false` | Off keeps colors and effect; off→on restarts from the dimmest point |
| `brightness` | 0-100 | Global ceiling applied to every LED |
| `pixels` | 1..`ledCount` entries | `index` 0..`ledCount`-1, unique, `color` `#RRGGBB`; partial updates keep other LEDs |
| `color` | `#RRGGBB` | All active LEDs; cannot combine with `pixels`; does not stop breathe |
| `effect.type` | `static`, `breathe`, `flow` | Required whenever `effect` is sent |
| `effect.periodMs` | 500-60000 | Breathe cycle or one flow lap; initially 4000 |
| `effect.curve` | `linear`, `easeIn`, `easeOut`, `easeInOut`, `cosine` | Breathe envelope or flow head easing; initially `cosine` |
| `effect.minPercent` / `maxPercent` | 0-100 each, `max` ≥ `min` | Breathe only; `maxPercent` initially 100 |
| `effect.tail` | 1..`ledCount` (≤ 72) | Flow only; LEDs lit at once including the head; initially 8 |
| `effect.gamma` | 0.5-3.0 | Flow tail falloff; 1.0 linear; initially 1.8 |
| `effect.phaseMs` | 0..`periodMs`-1 (read-only) | State replies only, from 2.2.4; optional. Align previews with `animStart = now - phaseMs`; residual error is one round trip. Do not send it; requests do not accept it |
| `ledCount` | 1-72 | Persisted immediately regardless of `save`; cannot combine with `pixels` |
| `save` | `auto`, `now`, `none` | Default `auto` |

Read-only in state: `apiVersion`, `revision` (changes only on configuration changes, resets on
reboot, may wrap, not a lock), `saved` (`true` only when the current configuration equals the last
successful save), `storageOk`, `savePolicy` (`auto` or `none`), `maxOutput`, `applied`,
`effect.phaseMs` (0..`periodMs`-1; 0 for `static`; from 2.2.4, use it to align previews and never
send it). Read-only in info: `ledCount`, `maxLedCount` (72), `maxRequestBytes`, `autoSaveMs`,
`effects`, `transports`, `flow.maxTail` (equals the active count), `ble.maxMessageBytes`,
`ble.maxFrameBytes`. The response is the configuration, not the instantaneous PWM; phase is not
saved and restarts from zero after a reboot, and identical content does not increase `revision`,
rewrite Flash, or restart the effect.

## 6. Errors and retries

| Code | When | What to do |
|---|---|---|
| 400 `invalid_json` / `invalid_argument` | Malformed JSON, wrong type or range, mutual exclusion, unknown field, missing `Content-Length` | Read `error.message`; nothing applied |
| 413 `payload_too_large` | Body over 4096 bytes (`JSON body exceeds 4096 bytes`) | Send fewer fields; nothing applied |
| 503 `storage_failed` | Applied, immediate save failed | Do not show "saved"; the device retries in auto-save mode, or resend with `save:"now"` |

```json
{"error":{"code":"invalid_argument","message":"pixel index must be an integer in 0..71"},"applied":false}
```

- A timeout does not mean the update failed. Read state and compare `revision` or values before
  resending; identical content is harmless (no extra Flash write, no effect restart).
- BLE: after a disconnect, reconnect and `get` first, and do not replay the previous operation
  automatically, because a request fully received before the drop may already be applied. Requests
  are not deduplicated; `requestId` is correlation only and may restart from 1. Bad framing,
  oversized data, out-of-order frames, missing subscription, queue overflow, receive timeout, or
  indication failure drops the link with no JSON error: reconnect and re-read state.
- BLE: when pairing stops at `AuthenticationFailed` because the phone kept a bond the board no
  longer has (reflash, cleared NVS), there is no BLE-side recovery. `POST /api/v1/ble/reset` over
  Wi-Fi disconnects the central, deletes every stored bond, and restarts advertising; forget the
  device in the phone's Bluetooth settings, then pair again. LED state, `ledCount`, the saved light
  record, and the Wi-Fi AP are untouched, so no light configuration is lost.

## 7. Integration checklist

- [ ] Request ATT MTU 517, then size frames from the reported MTU, not from 517.
- [ ] Cap request bodies at 4096 bytes and raise the HTTP client's default 2 KB POST limit.
- [ ] Send a fixed `Content-Length`; never chunked, never query parameters.
- [ ] Join the `Xlightbox` AP explicitly and bind sockets to it (no internet there).
- [ ] Pick a save policy: `none` while dragging, `now` on release, `auto` for idle edits.
- [ ] Poll state every 1-2 s (HTTP) or `get` every 1-2 s (BLE); there is no push.
- [ ] Build the UI from `ledCount` for the LED count and `revision` to detect external changes.
- [ ] Treat `saved` as the only proof of persistence; treat a timeout as unknown, not failure.
- [ ] Never send `effect.phaseMs`; read it from state replies and align previews with
  `animStart = now - phaseMs` (residual error is one round trip).
