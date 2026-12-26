#pragma once
#include <stdint.h>

#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef XLIGHTBOX_AP_PASSWORD
#define XLIGHTBOX_AP_PASSWORD "12345678"
#endif

namespace config {
// Bumped for the customer build; reported by /api/v1/info and the serial `?` status.
constexpr char kFirmwareVersion[] = "2.2.9";
constexpr char kSsid[] = "Xlightbox";
constexpr char kPassword[] = XLIGHTBOX_AP_PASSWORD;
constexpr int8_t kWifiTxPowerQuarterDbm = 34; // 8.5 dBm; use a lower RF power ceiling.
constexpr uint8_t kLedPin = 4;  // Board silk: GPIO4 / 4, not physical pin #4.
constexpr uint16_t kLedCount = 72; // Physical maximum: 72 LEDs (stock board is 8).
// What a fresh or erased board uses before anyone sets the count: the shipped
// strip is 30 LEDs, so a factory-fresh board lights 30 of the 72 possible ones.
constexpr uint16_t kDefaultLedCount = 30;
static_assert(kDefaultLedCount >= 1 && kDefaultLedCount <= kLedCount,
              "The factory-default LED count must fit the physical maximum");
constexpr uint8_t kResetPin = 9;  // BOOT button, active LOW.
constexpr uint8_t kMaxOutput = 128; // 100% UI = 128/255 PWM; see hardware.md.
constexpr uint32_t kAutoSaveMs = 1000;
constexpr uint32_t kResetHoldMs = 3000;   // Restore warm yellow only.
constexpr uint32_t kFactoryHoldMs = 8000; // Erase the whole NVS partition and reboot to defaults.
// An OTA image boots in ESP_OTA_IMG_PENDING_VERIFY; the bootloader rolls back to the
// other slot on the next reset unless the app calls esp_ota_mark_app_valid_cancel_rollback().
// The board waits this long after boot (AP up and running) before confirming.
constexpr uint32_t kOtaVerifyMs = 10000;
// BLE connection parameters requested in onConnect (units: 1.25 ms for intervals, 10 ms for
// the supervision timeout). A short 1.5 s supervision timeout lets the next central take the
// single connection slot quickly after a clean terminate, but leaves little slack for
// Wi-Fi/BLE coexistence stalls: a longer stall now drops the link instead of riding through it.
// Advertising watchdog throttle: one millis() compare per loop pass, a real isAdvertising()
// check only when this expires. Shorter than a central's retry, so a hand-off gap self-heals.
constexpr uint32_t kAdvWatchdogMs = 250;
static_assert(sizeof(kPassword) >= 9 && sizeof(kPassword) <= 64,
              "Wi-Fi password must contain 8..63 ASCII characters");
}
