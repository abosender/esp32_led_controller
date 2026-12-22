#pragma once
#include "ble_protocol.h"

namespace lightble {
// Brings the NimBLE host, GATT server, service and characteristics up. Returns true when
// the stack (and therefore bondCount()) is usable; advertising start is logged separately
// and retried by keepAdvertising(), so a failure here does not make the stack unavailable.
bool begin();
// The BLE stack is up (host store + GATT exist). Says nothing about advertising state.
bool ready();
bool connected();
bool encrypted();
// Number of stored BLE bonds (our security records), 0 when unpaired.
// Returns -1 on a store error, so callers can treat an error as "paired".
// Walks the host store: call at most a few times per second, never per frame.
int bondCount();
// Clears every stored bond, drops connected centrals, and restarts advertising.
// Returns false when BLE is not initialized. Called only from the Arduino loop.
bool resetBonds();
// Self-healing advertising: re-checks at most once per config::kAdvWatchdogMs (250 ms,
// never inside a request) and restarts advertising when it silently stopped, including
// when the boot-time start failed. Cheap; poll from the Arduino loop on every pass.
// No-op while connected or before the host is up.
void keepAdvertising(uint32_t now);
// Called only from Arduino loop. Returned request remains valid until next poll.
const Assembly* poll();
void respond(const char* json, size_t size);
} // namespace lightble
