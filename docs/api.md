# Android／程式控制 API v1

韌體 **2.0.0 起**提供 JSON API，基底網址為 **`http://192.168.4.1`**。App 先連上有密碼的 `Xlightbox` Wi-Fi，直接呼叫 API，不需要透過 Captive Portal 登入。舊韌體只有 `/api/state`、`/api/light`，使用新版 API 前需重新燒錄。

機器可讀規格：[OpenAPI 3.0](openapi.yaml)。Android 整合：[連線、權限與 Kotlin 範例](android.md)。

韌體 **2.1.0 起**同時提供 [BLE GATT API](ble-api.md)，共用本頁的 state／Update 欄位、驗證及 NVS 設定。HTTP 路徑保持相容；info 新增 transports、ble 能力資料。最後由裝置實際套用的有效更新生效，無論來自 Wi-Fi 或 BLE。韌體 **2.2.9 起**提供 Wi-Fi OTA（`POST /api/v1/ota`，見下方「Wi-Fi OTA 韌體更新」）。

韌體 **2.2.0 起**的 `effect` 新增 `type:"flow"`（彗星流光）、`tail`（同時亮起的 LED 數，1～N，上限 72）與 `curve`（`linear`／`easeIn`／`easeOut`／`easeInOut`／`cosine`）；`breathe` 也接受 `curve`。**2.2.1 起**尾巴以 gamma 1.8 從 head（1.0）均勻衰減到 0，`effect.gamma` 可設 0.5～3.0（預設 1.8，1.0 為線性），head 永遠最亮。**2.2.2 起**客戶版改由編譯期數量決定 LED 數，不再固定 8（該版為 30 顆）。**2.2.3 起**客戶版實體上限為 72 顆（`light::kCount=72`），實際點亮數量則是**執行期設定** `ledCount`（1～72，出廠預設 30）：保存在 NVS namespace `xlightbox`／key `led_count`（uint8），變更後立即寫入、開機讀回，缺少或無效時回到出廠預設 30（`config::kDefaultLedCount`）。驗證範圍與錯誤訊息隨目前數量 N 變動：`pixels must contain 1..N entries`、`pixel index must be an integer in 0..N-1`、`tail must be an integer in 1..N`，另外 `ledCount must be an integer in 1..72`。舊 2.0／2.1 用戶端仍可只送 `static`／`breathe`，省略的新欄位會沿用目前值。

## 端點

| Method | 路徑 | 用途 |
|---|---|---|
| GET | `/api/v1/info` | 版本、裝置 ID、目前與最大 LED 數量、效果與限制 |
| GET | `/api/v1/state` | 完整配色、效果、亮度、開關、儲存狀態 |
| POST | `/api/v1/state` | 一次更新指定欄位，未指定者保持不變 |
| POST | `/api/v1/save` | 立即保存目前完整設定 |
| POST | `/api/v1/ble/reset` | 清除 BLE bond 並重新廣播（復原失效配對；2.2.5 起） |
| POST | `/api/v1/ota` | 上傳韌體映像到另一 OTA 分割槽並重開機（Wi-Fi OTA；2.2.9 起） |

`GET /api/v1/info` 的欄位：

| 欄位 | 意義 |
|---|---|
| `apiVersion` | 固定 `1` |
| `firmwareVersion` | 韌體版本字串（本版為 `2.2.9`） |
| `ota`／`otaPartition` | 是否支援 Wi-Fi OTA（2.2.9 起為 `true`）；目前執行中的分割槽名稱 `app0` 或 `app1`（subtype 分別是 `ota_0`／`ota_1`） |
| `otaPending` | 2.2.9 起：此映像是否還在「待確認」狀態（`true` 表示剛透過 OTA 啟動、尚未通過 10 秒觀察期；確認後變 `false`） |
| `device`／`deviceId` | 固定 `Xlightbox`；`deviceId` 為 AP MAC |
| `ledCount`／`maxLedCount` | 目前生效數量／實體上限 72 |
| `maxOutput`／`maxRequestBytes`／`autoSaveMs` | 輸出上限 128、請求上限 4096、自動保存 1000ms |
| `bonds` | 板端已存的 BLE bond 數量（2.2.8 起）；`-1` 表示讀不到 bond store |
| `effects`／`curves` | 可用效果與曲線 |
| `transports`／`ble` | 可用傳輸與 BLE 常數、`ready` |
| `breathe`／`flow` | 兩種效果的參數範圍 |

POST 使用 `Content-Type: application/json` 與 `Content-Length`，最多 4096 bytes（`info.maxRequestBytes=4096`）；超過時回 413 `payload_too_large`，訊息為 `JSON body exceeds 4096 bytes`。不使用 query parameters 或 chunked body；Kotlin 範例已設定固定長度傳輸。回應一律 JSON 並禁止快取。Wi-Fi 密碼是存取邊界，沒有額外 API token；最多 4 個 Wi-Fi 用戶端，最後被裝置接受的更新生效。

## 整圈同色、恆亮

`POST /api/v1/state`：

```json
{"color":"#FFAA46","brightness":45,"on":true,"effect":{"type":"static"},"save":"now"}
```

`color` 設定目前所有 LED（出廠預設 30 顆，實體上限 72 顆）。`brightness` 為 0～100 整數，`on` 為 JSON boolean。只改 `color` 不會停止原本的呼吸，切換恆亮須傳 `effect.type=static`。

## 每顆不同顏色

LED 編號 `0`～`N-1`（N 為目前 LED 數量；出廠預設 30，即 `0～29`，實體上限 72，即 `0～71`），由燈條 DIN 接收資料的第一顆開始，順序依實際佈線；不保證順時針或頂端是第 0 顆。可先整條設黑，再單獨點亮 index 0 確認位置。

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

只改第 3 顆可送 `{"pixels":[{"index":3,"color":"#FFFFFF"}],"save":"auto"}`。一次可傳 1～N 筆（N 為目前 LED 數量），其他顆保留；`color` 與 `pixels`、`ledCount` 與 `pixels` 都不能同時出現。重複 index、超出範圍、未知欄位、錯誤型別或色碼均拒絕，整份驗證通過才一起套用。每顆可用 RGB 數值調整相對亮度，`brightness` 仍是整條總亮度。

## 執行期 LED 數量（`ledCount`）

`POST /api/v1/state`：

```json
{"ledCount":30,"save":"now"}
```

`ledCount` 為 1～72 整數，決定目前點亮的 LED 數量與 `pixels` 的範圍；範圍錯誤回 400 `invalid_argument`，訊息 `ledCount must be an integer in 1..72`。不論 `save` 為何，變更都**立即寫入 NVS**（寫入失敗回 503 `storage_failed`，與配色保存失敗相同），且本身不改配色，可與 `on`／`brightness`／`color`／`effect`／`save` 放在同一個請求。`ledCount` 與 `pixels` 不可同時出現，否則回 400 `invalid_argument`，訊息 `ledCount and pixels are mutually exclusive`。

調低數量時，已存的 flow `tail` 自動截到 N；index ≥ N 的顏色仍保留在 NVS，只是渲染為黑，調回較大數量就恢復（實測 72→30→72 後 index 71 的顏色不變）。`GET /api/v1/state` 只回目前數量的 pixels（`ledCount` 與筆數相同）；`GET /api/v1/info` 的 `ledCount` 是目前數量、`maxLedCount` 是實體上限 72、`flow.maxTail` 等於目前數量。

## 呼吸燈

讓目前配色同步呼吸：

```json
{
  "on":true,
  "brightness":60,
  "effect":{"type":"breathe","periodMs":4000,"minPercent":10,"maxPercent":100,"curve":"cosine"},
  "save":"now"
}
```

| 欄位 | 意義／限制 |
|---|---|
| `type` | `static`、`breathe` 或 `flow`；有傳 effect 物件時必填 |
| `periodMs` | 完整「暗→亮→暗」週期，500～60000ms；初始 4000 |
| `minPercent` | 最暗時占總亮度的百分比，0～100；初始 10 |
| `maxPercent` | 最亮時占總亮度的百分比，0～100；初始 100，必須 ≥ minPercent |
| `curve` | `linear`／`easeIn`／`easeOut`／`easeInOut`／`cosine`；初始 `cosine` |
| `phaseMs` | 唯讀，只出現在狀態回應（2.2.4 起）；breathe／flow 的目前相位，`0 ≤ phaseMs < periodMs`；`static` 或 `periodMs` 為 0 時為 0。請求不接受此欄位 |

省略的參數保留先前值。目前所有 LED 使用相同的 `curve` 曲線（預設 cosine）與相位，各自保留顏色；這版不提供每顆獨立週期／相位。總亮度 60%、呼吸範圍 10～100% 時，等效總亮度在 6～60% 之間變化，最後再套用 `kMaxOutput=128` 的輸出上限。`minPercent=0` 會在週期底部熄滅；min=max 則固定倍率。

ESP32 自行計時，App 離線仍繼續。目標更新間隔 20ms（約 50fps），不逐幀寫入 Flash；同步 HTTP 伺服器的慢速／不完整請求仍可能延遲動畫，不宣稱硬即時。

開機、由關閉切為開啟，或改變 `effect.type`（static/breathe/flow）時，由最暗端／0 重新開始；只改 `periodMs`／`minPercent`／`maxPercent`／`tail`／`curve`／`gamma` 會保留目前相位。相位不保存，重開機重新起算。

- 停止呼吸並保留配色、以總亮度恆亮：`{"effect":{"type":"static"},"save":"now"}`。
- 關燈但保留配色與效果：`{"on":false,"save":"now"}`。
- 重新開燈：`{"on":true,"save":"now"}`。

## 流光（Flow）

彗星般的流光由韌體自行計算，App 只要送一次設定：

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

| 欄位 | 意義／限制 |
|---|---|
| `periodMs` | 頭部繞完一圈的時間，500～60000ms；初始 4000 |
| `tail` | 同時亮起的 LED 數（含頭部），1～N（N 為目前 LED 數量，上限 72）；初始 8 |
| `curve` | 頭部位置的曲線，選項同上；初始 `cosine` |
| `gamma` | 尾巴亮度 gamma，0.5～3.0；初始 1.8。1.0 為線性，數值越大尾巴越暗、越小越均勻 |

頭部最亮（固定 1.0），後方 `tail-1` 顆以 `factor = pow(1 - 距離/tail, gamma)` 漸暗，沒亮到的部分全暗；到結尾會繞回 index 0。`/api/v1/info` 的 `flow.gamma` 提供 `{min:0.5,max:3.0,default:1.8}`。顏色沿用目前 `pixels`，因此可先送配色再送 flow，或同一個請求一起送。韌體每 20ms 更新一次（約 50fps），不逐幀寫入 Flash，App 離線仍繼續。

## 保存與預覽

| `save` | 行為 |
|---|---|
| `auto`（預設） | 啟用自動保存，停止設定變更約 1 秒後寫入 NVS |
| `now` | 立即保存成功後才回應，之後維持自動保存 |
| `none` | 只套用 RAM，取消目前狀態的待處理自動保存 |

App 拖曳用 `none`，放開時送最後設定加 `now`。也可 `POST /api/v1/save`，body 為 `{}` 或空 body，保存當下**完整**狀態並恢復自動保存。

`none` 是整個裝置的政策，不是私人草稿；其他用戶端後續送 `auto`／`now` 或操作網頁，可能把當時完整狀態一起保存。多人使用時，請將要保存的完整配色／效果與 `save=now` 放在同一個 state 請求。

`saved=true` 表示目前設定與成功保存的內容相同。逾時不代表裝置未套用，請 GET 確認或重送相同設定；相同內容不增加 revision、不重複寫入、不重啟呼吸，保存政策仍照請求處理。

## BLE bond reset

手機記住了裝置的舊 bond，但板端金鑰已不存在（例如重燒韌體、清過 NVS 或配對紀錄損壞）時，central 會在配對階段停在 `AuthenticationFailed`，永遠無法完成加密，也就無法用 BLE 控制。2.2.5 起可在 Wi-Fi 上清除板端所有 bond，讓手機重新配對：

```text
POST /api/v1/ble/reset
```

沒有 body、沒有 query parameters。成功回 200 與 `Cache-Control: no-store`：

```json
{"apiVersion":1,"bleReset":true}
```

板端會先中斷目前連線的 central、刪除所有已存 bond（`ble_store_clear()`），再重新開始廣播。只接受 POST；其他 method 回 405 `method_not_allowed`（`Allow: POST`），GET 不會觸發。BLE 未初始化時回 503：

```json
{"error":{"code":"unavailable","message":"BLE is not initialized"},"applied":false}
```

清 bond 後建議同時在手機系統藍牙設定「忘記」此裝置再重新配對，否則部分手機會沿用作業系統快取的舊金鑰而持續失敗。此端點只動 BLE bond 與廣播：不改 LED 狀態、`ledCount`、NVS 燈光記錄、Wi-Fi AP、`revision` 或任何其他 HTTP 行為。

## Wi-Fi OTA 韌體更新

韌體 **2.2.9 起**可透過板子自己的 `Xlightbox` AP 上傳新韌體，不需要 USB。分割區表本來就有兩個 OTA 槽：`app0`（subtype `ota_0`）與 `app1`（subtype `ota_1`），各 1.25 MB，搭配 `otadata`，上傳會串流寫入**目前未執行的**那個槽，映像驗證通過才切換開機槽；成功回應後約 0.5 秒由韌體自動重開機，重開後 `GET /api/v1/info` 的 `firmwareVersion` 與 `otaPartition` 會反映新版本與新槽位。

```text
POST /api/v1/ota
Content-Type: multipart/form-data（檔案欄位名稱 firmware）
```

```bash
curl -F firmware=@firmware.bin http://192.168.4.1/api/v1/ota
```

成功回 200 與 `Cache-Control: no-store`：

```json
{"apiVersion":1,"ota":true,"bytes":1019188,"reboot":true}
```

`bytes` 是接收到的映像 bytes 數；`reboot=true` 表示韌體已排定重開機，LED 動畫在排定時停止（不再閃動），Wi-Fi 與 BLE 會短暫中斷。設定頁「韌體更新」使用同一個端點。

失敗不回 200：

| HTTP | error.code | 說明 |
|---|---|---|
| 400 | `invalid_argument` | 沒有 multipart 檔案欄位（`Send the image as a multipart file part`）、重複上傳／已有更新進行中，或映像小於 64 KB（`Firmware image is smaller than 65536 bytes`） |
| 405 | `method_not_allowed` | 非 POST；`Allow: POST` |
| 422 | `ota_failed` | `Update` 寫入或映像驗證失敗；`message` 為 `Update.errorString()` |

失敗回應格式：

```json
{"apiVersion":1,"ota":false,"error":{"code":"ota_failed","message":"..."}}
```

失敗時不會重開機、也不會切換開機槽，舊韌體繼續運作。**更新期間請勿斷電**；上傳中斷只會留下未完成的另一個槽，目前韌體仍完整在其槽位並照常執行。權限與其他 API 相同，只以 AP 密碼（出廠範例 `12345678`）作為唯一門檻，沒有額外 token 或簽章驗證。

### 回滾（2.2.9 起）

開機載入器啟用了 app rollback，所以新映像重開後會先進入 **待確認**（`ESP_OTA_IMG_PENDING_VERIFY`）：

- 韌體開機後等 Wi-Fi AP 就緒，再觀察 **10 秒**（`config::kOtaVerifyMs`）；期間一切正常就呼叫 `esp_ota_mark_app_valid_cancel_rollback()` 確認、`otaPending` 由 `true` 變 `false`。
- 若新映像在這 10 秒內 crash／panic／被重開機（未確認），開機載入器會在下一次啟動時**自動切回上一槽**（舊韌體），`otaPartition` 回到舊值、`firmwareVersion` 回到舊版。
- 限制：這只涵蓋「開不完就重開」的情況——如果新韌體能開機、10 秒後自己確認了，但之後才出問題（例如某個功能壞掉），仍然不會自動回滾，需要手動重新 OTA 或 USB 燒錄。已確認後再想回去，只能重新上傳舊映像。

設定頁上會顯示目前的 `firmwareVersion` 與 `otaPartition`，待確認期間標示「（待確認）」。

## 狀態回應

GET 或成功 POST state／save 回傳相同結構：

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

`effect.phaseMs` 自 2.2.4 起為唯讀欄位：breathe／flow 的目前相位（ms，`0 ≤ phaseMs < periodMs`），`static` 或 `periodMs` 為 0 時為 0。UI 可用 `animStart = now − phaseMs` 對齊板端目前相位，不必假設「送出即開始」，殘餘誤差為一次往返；請求不接受 `phaseMs`。

回傳設定而非呼吸當下 PWM。`revision` 僅在配色／亮度／開關／效果參數改變時增加，開機歸零、32-bit 可回捲，不是跨重啟版本號或鎖。`savePolicy` 回傳 `auto` 或 `none`。`ledCount` 是目前的生效數量，`pixels` 只列到該數量為止（上例為 72 顆，即 0～71；出廠預設為 30 顆，即 0～29）。App 每 1～2 秒讀取同步即可。

## 錯誤

| HTTP | error.code | 說明 |
|---|---|---|
| 400 | `invalid_json`／`invalid_argument` | 格式、型別、欄位或範圍錯誤；不修改設定 |
| 404 | `not_found` | 未知 `/api/v1/*` |
| 405 | `method_not_allowed` | Method 錯誤，Allow header 列出允許方法 |
| 413 | `payload_too_large` | JSON 超過 4096 bytes |
| 415 | `unsupported_media_type` | Content-Type 不是 application/json |
| 422 | `ota_failed` | 韌體映像寫入或驗證失敗，僅 `/api/v1/ota`；不重開機、不切換開機槽 |
| 503 | `storage_failed` | 已套用但立即保存失敗；回完整 state + error，applied=true |
| 503 | `unavailable` | BLE 未初始化（或清 bond 失敗），`/api/v1/ble/reset` 專用；不改任何設定 |

一般錯誤：`{"error":{"code":"invalid_argument","message":"pixel index must be an integer in 0..71"},"applied":false}`。

503 時不可顯示「已儲存」；韌體會在自動保存模式重試。NVS 初始化失敗則需重啟／檢查分割區。4096-byte 限制在應用 handler 驗證，底層 WebServer 會先讀取請求，不是防止任意巨大請求耗盡記憶體的網路防護。此介面為本地 AP 控制用途。

## 舊網頁相容

`GET /api/state`、`POST /api/light` 保留原 form-urlencoded 介面。舊 GET 的 color 代表第 0 顆，新增 `advanced` 表示不同配色或呼吸。舊 POST 明確切回整圈同色恆亮，包括網頁的儲存、開關及亮度操作；網頁會顯示此提示，僅輪詢不會改動 App 效果。

舊 POST 必填 `color=#RRGGBB`、`brightness=0..100`、`on=0|1`；`save=1` 立即保存，`save=0` 或省略為自動保存。舊端點錯誤格式及錯誤 method 的 404 行為保持相容。

## NVS 與升級

namespace `xlightbox`／key `state_v2` 使用單一 237-byte blob（v6）保存格式標記、72 顆 RGB、總亮度、開關、效果、`gammaQ`（gamma×50）與 CRC32，避免逐欄寫入形成混合設定。版本 byte 為 6（第 4 byte 同時記錄 LED 數 72），`gammaQ` 在第 16 byte，顏色從第 17 byte 起（21 + 72×3）。讀取檢查長度、格式、CRC 與範圍，無效資料回暖黃預設。

目前生效的 LED 數量另存於同 namespace 的 key `led_count`（uint8，1～72）：修改後立即寫入、開機讀回，缺少或超出範圍時視為出廠預設 30。palette 仍是固定的 237-byte v6 記錄與 72 色，因此調整數量不會重寫配色；超出目前數量的顏色保留在記錄中，調回時重新出現。

可讀舊格式：8 顆的 v2（42 bytes = 18 + 8×3）、v3（44 bytes）、v4（45 bytes），以及 30 顆的 v5（111 bytes = 21 + 30×3）；v2／v3 載入 gamma 1.8，v4／v5 讀取第 16 byte 的 `gammaQ`（25～150，對應 gamma 0.5～3.0）。遷移時保留已存顏色（v2～v4 為 LED 0～7、v5 為 LED 0～29），其餘 LED（v2～v4 為 8～71、v5 為 30～71）填入預設暖黃 `#FFAA46`，gamma／tail／curve 沿用，下一次保存寫成 v6。早期 curve-strength 版本的 v4 記錄同長度同位移，其第 16 byte（舊 curveStrength，實板為 100）會解讀為 gamma 2.0；舊 Loop 曲線值 5 在五種曲線模型下視為損壞。目前 API 不接受 `curveStrength`／`loop`；上述僅為舊 NVS 記錄的相容讀取行為。

僅在 `state_v2` 不存在時讀舊 `state` 64-bit 值，轉為整條同色恆亮，自動保存後完成遷移。保留舊 key，但不再同步；降版會讀舊值而非新版最近配色，舊韌體不能顯示逐顆／呼吸。

保存後可恢復配色、模式與參數；未提交 RAM 預覽可能丟失。長按 BOOT 三秒恢復暖黃、45%、整圈同色恆亮並保存；LED 數量視為硬體配置，BOOT 重設**不會**還原，仍保留原值。參考 [Espressif Preferences API](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/preferences.html)。

## USB 診斷與網路

115200 baud 傳送 `?` 提供診斷 JSON，第 0 顆顏色為摘要。`apReady=true` 只表示初始化成功，不能證明手機收到訊號。第二行包含頻道、隱藏旗標、SSID 比對與 `txPowerQuarterDbm`；34 代表功率設定上限 8.5 dBm，並非射頻實測。2.1.0 新增第三行 firmwareVersion、bleReady、bleConnected、bleEncrypted；bleReady 表示初次廣播啟動成功，不代表手機已接收到。參考 [Espressif Wi-Fi API](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32c3/api-reference/network/esp_wifi.html)。

AP 無外網路由，HTTP 無 TLS。Android 應將請求綁定至裝置 Wi-Fi Network。原生 App 不需要 CORS；韌體不新增跨來源瀏覽器存取許可。新效果不改變既有 Captive Portal 路由。
