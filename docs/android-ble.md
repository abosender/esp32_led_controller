# Android BLE 整合

Wi-Fi 路徑見 [Android App 整合](android.md)。本儲存庫已停止提供 Kotlin 範例檔，參考實作是 XlightboxApp（客戶套件的 `source/android-app/`）；本頁只說明 BLE 協定整合，不附程式檔：連線、權限、MTU／分段，以及 `info`／`get`／`set`／`save` 四個請求。BLE 不需連 Xlightbox Wi-Fi，也不需 HTTP cleartext 設定。

Android 端最低 API 23、compileSdk 33 以上；BLE 只用系統 Bluetooth API，`org.json` 由 Android 提供，App 仍需既有的 kotlinx-coroutines-android（或等效的非同步機制）。

## 權限與掃描

Manifest 需宣告 BLE 掃描／連線權限，XlightboxApp 的 Manifest 可直接參考。Android 12+ 執行期取得 BLUETOOTH_SCAN、BLUETOOTH_CONNECT；舊版 BLE 掃描需定位權限／定位服務，定位權限可用 maxSdk 32 限縮（Wi-Fi 掃描仍需要），不代表 Android 12+ BLE 需要定位。App 不作 peripheral 廣播，不需 BLUETOOTH_ADVERTISE。

處理缺少硬體、藍牙關閉、拒絕權限及系統開啟藍牙提示；權限註解不代表已授權。參考 [Android Bluetooth permissions](https://developer.android.com/develop/connectivity/bluetooth/bt-permissions)。

取得權限並啟用 BluetoothAdapter 後，以 [BLE API](ble-api.md) 的 service UUID 作 ScanFilter 掃描，讓使用者選擇裝置，不自動連第一個同名裝置。掃描結果依 address 去重、更新 UI；`onScanFailed` 要顯示錯誤並允許重試。約 10 秒、使用者選定或離開畫面時停止掃描，並處理 android.bluetooth.le.* 與 ParcelUuid imports。

首次 GATT 連線接受系統配對提示；App 等待 bond、探索服務、協商 MTU、寫 indication CCCD。裝置無配對碼核對／按鍵開放限制。重連使用同一 bond；清除任一端金鑰後若配對失敗，在系統忘記舊裝置再重配。

## 控制

每個請求都是一個完整 JSON，包成 envelope 後依 [BLE API](ble-api.md) 分段送出：

```json
{"op":"info"}
```

```json
{"op":"set","state":{"on":true,"brightness":60,"pixels":[{"index":0,"color":"#FF0000"},{"index":3,"color":"#00FF00"},{"index":7,"color":"#0000FF"}],"effect":{"type":"breathe","periodMs":4000,"minPercent":10,"maxPercent":100},"save":"now"}}
```

連上後先送 `{"op":"info"}` 確認 `apiVersion=1`，再送 `{"op":"get"}` 取目前狀態並顯示；附近有多台 Xlightbox 時用 `deviceId` 確認目標。回應是 `{"status":200,"body":{...}}`，`body` 的欄位與 HTTP state 相同，保存成功看 `saved`／`storageOk`。400 代表參數錯誤，503 代表已套用但存檔失敗，兩者都要把回應內容顯示給使用者。

另處理 IOException、權限撤回、connect 失敗及 coroutine 取消；取消例外應繼續傳遞。connect 失敗自行關閉 session；配對取消不能顯示連線成功。

`set` 欄位同 Wi-Fi，envelope／分段由 App 產生。停止呼吸傳 `{"op":"set","state":{"effect":{"type":"static"},"save":"now"}}`；單顆預覽傳 `{"op":"set","state":{"pixels":[{"index":2,"color":"#55AAFF"}],"save":"none"}}`；完成後送 `{"op":"save"}`。

## 非同步規則

- 同一時間只有一個完整請求在途；每次 GATT write 等 callback，回應收齊 END 才完成。Android 13+ 用 byte array write API，舊版使用相容呼叫，見 [BluetoothGatt](https://developer.android.com/reference/android/bluetooth/BluetoothGatt)。
- indication 可能早於最後一個 write callback；接收操作事件與回應資料要分開處理。
- 滑桿合併最新值：上一請求完成後再送目前最新值，拖動 none、放開 now，不能把每個事件都排隊。MTU 23 較慢。
- Wi-Fi client 仍用指定 Network.openConnection，BLE 不需 Wi-Fi 路由。同一 App 建議選一種送控制，另一種備援；切換時讀回 state。
- 閒置每 1～2 秒 get，拖曳或有在途請求時略過。不要把舊 GET 回應覆蓋較新的使用者操作。
- 通訊逾時／取消／解碼失敗會關閉 session。重連後先 get，不自動重播可能過時的 mutation。
- revision 僅在設定改變時增加；saved 可因自動保存獨立改變，不能只比較 revision。

完整 UUID、封包、限制與安全說明見 [BLE API](ble-api.md)。
