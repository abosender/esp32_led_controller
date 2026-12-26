#include <Arduino.h>
#include <NimBLEDevice.h>
// Raw host store access: the NimBLE-Arduino bond helper hides the real return code.
#if defined(CONFIG_NIMBLE_CPP_IDF)
#include "host/ble_store.h"
#else
#include "nimble/nimble/host/include/host/ble_store.h"
#endif
#include <atomic>
#include "ble_transport.h"
#include "config.h"
#if !CONFIG_ESP32_WIFI_SW_COEXIST_ENABLE
#error "Xlightbox requires Wi-Fi/BLE software coexistence enabled in the ESP32 framework"
#endif

namespace lightble {
namespace {
struct Packet { uint32_t epoch; uint16_t size; uint8_t data[kMaxFrame]; };
QueueHandle_t inbox = nullptr;
NimBLEServer* server = nullptr;
NimBLECharacteristic* response = nullptr;
std::atomic<uint32_t> epoch{0};
std::atomic<uint16_t> handle{BLE_HS_CONN_HANDLE_NONE}, mtu{23};
std::atomic<bool> secure{false}, subscribed{false};
std::atomic<int> acknowledgment{0};
// hostReady: the NimBLE host store and the GATT server/service exist. Advertising is a
// separate, retryable step, so it is never part of readiness (ask the controller instead).
bool hostReady = false, waiting = false, transmitting = false, awaitingReply = false;
uint32_t activeEpoch = 0, sentAt = 0;
Assembly incoming;
std::array<char, kMaxMessage + 1> outgoing{};
size_t outSize = 0, outOffset = 0;
uint16_t outId = 0, outSequence = 0;

void abortLink() {
  incoming.reset(); transmitting = waiting = awaitingReply = false;
  secure = false;
  const uint16_t peer = handle.load();
  if (peer != BLE_HS_CONN_HANDLE_NONE) server->disconnect(peer);
}
class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
    xQueueReset(inbox); // Never let stale fragments consume a new session's queue.
    secure = false; subscribed = false; mtu = 23; acknowledgment = 0;
    handle = info.getConnHandle(); ++epoch;
    Serial.printf("BLE connect handle=%u bonded=%d\n", unsigned(handle.load()), int(info.isBonded()));
    // Do NOT request our own connection parameters here. With updateConnParams() the
    // Ubuntu/BlueZ 5.72 host finished pairing and GATT discovery and then went silent
    // until the supervision timeout killed the link (reason 0x208); the same board
    // worked with phones and with BlueZ 5.64. Leaving the interval and supervision to
    // the central gives a stable link on every host we tried.
    NimBLEDevice::startSecurity(info.getConnHandle());
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    // State reset only: no NVS, no delays, no tasks inside this callback.
    Serial.printf("BLE disconnect reason=0x%02x\n", unsigned(reason));
    secure = false; subscribed = false; handle = BLE_HS_CONN_HANDLE_NONE; ++epoch;
    // Restart explicitly instead of trusting advertiseOnDisconnect alone; start()
    // is idempotent, so the library's own restart right after this stays harmless.
    // A true from start() only means the host queued the resume, so report what the
    // controller says: polling the real flag here avoids claiming a restart that has
    // not happened yet (keepAdvertising() finishes it within kAdvWatchdogMs).
    auto* advertising = NimBLEDevice::getAdvertising();
    if (!advertising->start()) return;
    Serial.println(advertising->isAdvertising() ? "Disconnected; advertising restarted"
                                                : "Disconnected; advertising pending");
  }
  void onMTUChange(uint16_t value, NimBLEConnInfo&) override { mtu = value; }
  void onAuthenticationComplete(NimBLEConnInfo& info) override {
    Serial.printf("BLE auth encrypted=%d bonded=%d\n", int(info.isEncrypted()), int(info.isBonded()));
    secure = info.isEncrypted();
    if (!info.isEncrypted()) server->disconnect(info.getConnHandle());
  }
} serverCallbacks;
class CommandCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo& info) override {
    if (!info.isEncrypted() || !secure.load() || !subscribed.load()) {
      Serial.printf("BLE write rejected enc=%d secure=%d subscribed=%d\n",
                    int(info.isEncrypted()), int(secure.load()), int(subscribed.load()));
      server->disconnect(info.getConnHandle()); return;
    }
    const auto value = characteristic->getValue();
    if (value.size() <= kHeader || value.size() > kMaxFrame) {
      server->disconnect(info.getConnHandle()); return;
    }
    Packet packet{}; packet.epoch = epoch.load(); packet.size = value.size();
    std::memcpy(packet.data, value.data(), value.size());
    if (xQueueSend(inbox, &packet, 0) != pdTRUE) server->disconnect(info.getConnHandle());
  }
} commandCallbacks;
class ResponseCallbacks : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo&, uint16_t value) override {
    Serial.printf("BLE subscribe cccd=0x%04x\n", unsigned(value));
    subscribed = (value & 2) != 0;
  }
  void onStatus(NimBLECharacteristic*, int code) override {
    if (code != 0 && code != BLE_HS_EDONE) Serial.printf("BLE status code=%d\n", code);
    if (code == BLE_HS_EDONE) acknowledgment = 1;
    else if (code != 0) acknowledgment = -1;
  }
} responseCallbacks;
} // namespace

bool begin() {
  inbox = xQueueCreate(12, sizeof(Packet));
  if (!inbox || !NimBLEDevice::init("Xlightbox")) return false;
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  NimBLEDevice::setSecurityAuth(true, false, true); // Bonding, Just Works, Secure Connections.
  NimBLEDevice::setMTU(517);
  NimBLEDevice::setPower(3); // dBm; Wi-Fi keeps its independently configured ceiling.
  server = NimBLEDevice::createServer();
  server->setCallbacks(&serverCallbacks, false);
  server->advertiseOnDisconnect(true);
  auto* service = server->createService(kService);
  auto* command = service->createCharacteristic(kCommand, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC, kMaxFrame);
  command->setCallbacks(&commandCallbacks);
  response = service->createCharacteristic(kResponse, NIMBLE_PROPERTY::INDICATE | NIMBLE_PROPERTY::READ_ENC, kMaxFrame);
  response->setCallbacks(&responseCallbacks);
  service->start();
  hostReady = true; // Host store and GATT are up; advertising may still fail and be retried.
  auto* advertising = NimBLEDevice::getAdvertising();
  advertising->addServiceUUID(kService);
  advertising->setName("Xlightbox");
  advertising->enableScanResponse(true);
  // Boot only: report the result once. keepAdvertising() retries and logs its own line,
  // so a failure here recovers within kAdvWatchdogMs instead of staying silent.
  Serial.println(advertising->start() ? "Advertising started" : "Advertising start failed");
  return hostReady;
}
bool ready() { return hostReady; }
bool connected() { return handle.load() != BLE_HS_CONN_HANDLE_NONE; }
bool encrypted() { return secure.load(); }
int bondCount() {
  if (!hostReady) return -1; // Host store is not available before begin() brought the stack up.
  int count = 0;
  const int rc = ble_store_util_count(BLE_STORE_OBJ_TYPE_OUR_SEC, &count);
  return rc == 0 ? count : -1;
}

bool resetBonds() {
  if (!hostReady || server == nullptr) return false;
  // Stop advertising first so no new central can bond while the store is being wiped.
  NimBLEDevice::getAdvertising()->stop();
  // Drop every central so no live link keeps using the bond being deleted.
  // disconnect() is asynchronous: it only queues ble_gap_terminate for the host task,
  // so the store must be cleared here (and its result checked) rather than assumed.
  for (const uint16_t peer : server->getPeerDevices()) server->disconnect(peer);
  // Discard any half-received request and make late callbacks from the old session stale.
  incoming.reset(); transmitting = waiting = awaitingReply = false;
  secure = false; subscribed = false; mtu = 23; acknowledgment = 0;
  handle = BLE_HS_CONN_HANDLE_NONE; ++epoch;
  // Delete our sec, peer sec, CCCD, CSFC, peer addr and local IRK records directly.
  const int rc = ble_store_clear();
  const bool cleared = (rc == 0 || rc == BLE_HS_ENOENT); // ENOENT: store was already empty.
  if (cleared) Serial.println("BLE bonds cleared");
  else Serial.printf("BLE bond clear failed rc=%d\n", rc);
  // Restart unconditionally so the device stays reachable, but only report success when
  // both the store wipe and the advertising restart actually happened.
  const bool advertising = NimBLEDevice::getAdvertising()->start();
  return cleared && advertising;
}

void keepAdvertising(uint32_t now) {
  // Cheap watchdog: one compare per loop pass, a real check only every kAdvWatchdogMs.
  static uint32_t lastCheck = 0;
  if (uint32_t(now - lastCheck) < config::kAdvWatchdogMs) return;
  lastCheck = now;
  // A live central keeps the radio busy; only an idle, silently stopped stack needs help.
  // hostReady alone gates this, so a boot-time start failure is also recovered here.
  if (!hostReady || connected()) return;
  auto* advertising = NimBLEDevice::getAdvertising();
  if (advertising->isAdvertising()) return;
  // start() is idempotent and safe from the loop: it cannot collide with a request
  // because poll() has already returned by the time this runs.
  if (advertising->start()) Serial.println("Advertising restarted");
  else Serial.println("Advertising restart failed");
}

const Assembly* poll() {
  if (!hostReady) return nullptr;
  const uint32_t currentEpoch = epoch.load();
  if (currentEpoch != activeEpoch) {
    activeEpoch = currentEpoch; incoming.reset();
    transmitting = waiting = awaitingReply = false; acknowledgment = 0;
  }
  if (!connected() || !secure.load()) return nullptr;
  if (transmitting) {
    if (!subscribed.load()) { abortLink(); return nullptr; }
    if (waiting) {
      const int ack = acknowledgment.exchange(0);
      if (ack < 0 || uint32_t(millis() - sentAt) >= kTimeoutMs) { abortLink(); return nullptr; }
      if (!ack) return nullptr;
      waiting = false;
      if (outOffset == outSize) transmitting = false;
    }
    if (transmitting) {
      uint8_t packet[kMaxFrame];
      const size_t n = frame(outgoing.data(), outSize, outOffset, outId, outSequence,
                             std::max<int>(23, mtu.load()) - 3, packet);
      acknowledgment = 0; waiting = true; sentAt = millis();
      // Re-check session before sending; old replies must not reach a new connection.
      if (epoch.load() != activeEpoch || !secure.load()) return nullptr;
      if (!response->indicate(packet, n, handle.load())) { abortLink(); return nullptr; }
      outOffset += n - kHeader; ++outSequence;
      return nullptr;
    }
  }
  if (awaitingReply) return nullptr;
  if (incoming.expired(millis())) { abortLink(); return nullptr; }
  Packet packet;
  while (xQueueReceive(inbox, &packet, 0) == pdTRUE) {
    if (packet.epoch != activeEpoch) continue;
    if (epoch.load() != activeEpoch || !secure.load()) return nullptr;
    const Result result = incoming.accept(packet.data, packet.size, millis());
    if (result == Result::Invalid) { abortLink(); return nullptr; }
    if (result == Result::Complete) { awaitingReply = true; return &incoming; }
  }
  return nullptr;
}
void respond(const char* json, size_t size) {
  if (epoch.load() != activeEpoch || !secure.load()) { awaitingReply = false; return; }
  if (!awaitingReply || size == 0 || size > kMaxMessage) { abortLink(); return; }
  std::memcpy(outgoing.data(), json, size);
  outId = incoming.id; outSequence = 0; outOffset = 0; outSize = size;
  awaitingReply = false; transmitting = true; waiting = false;
}
} // namespace lightble
