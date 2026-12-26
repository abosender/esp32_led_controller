#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <esp_wifi.h>
#include <nvs_flash.h>
#include "config.h"
#include "web_page.h"
#include "light_api.h"
#include "ble_api.h"
#include "ble_transport.h"

namespace {
using LightState = light::State;
LightState state, savedState;
static_assert(config::kLedCount == light::kCount, "Model and hardware LED counts must match");
Adafruit_NeoPixel pixels(config::kLedCount, config::kLedPin, NEO_GRB + NEO_KHZ800);
Preferences preferences;
DNSServer dns;
WebServer server(80);
const IPAddress apIp(192, 168, 4, 1), netmask(255, 255, 255, 0);
bool storageReady = false, storageOk = false, networkReady = false;
bool dirty = false, countDirty = false, resetArmed = false, factoryArmed = false;
bool buttonDown = false, hasSavedState = false;
bool autoSaveEnabled = true;
// Wi-Fi OTA (POST /api/v1/ota): the multipart body streams into the inactive
// OTA slot; the reboot runs from loop() so the JSON reply can flush first.
constexpr uint32_t kOtaMinBytes = 64 * 1024;
constexpr uint32_t kOtaRebootDelayMs = 500;
bool otaActive = false, otaSawFile = false, otaDuplicate = false, otaTooSmall = false;
bool otaFailed = false, otaComplete = false, otaRebootPending = false;
uint32_t otaBytes = 0, otaRebootAt = 0;
String otaError;
// Rollback guard: true while this image is still waiting to be confirmed. The
// bootloader reverts to the previous slot on any reset before the confirmation.
bool otaVerifyPending = false;
uint32_t otaVerifyAt = 0;
bool otaConfirmFailLogged = false;
uint32_t revision = 0, effectPhaseMs = 0, effectTick = 0, lastFrame = 0;
uint32_t changedAt = 0, lastSaveAttempt = 0, lastNetworkAttempt = 0, buttonAt = 0;
// Unpaired indicator (see unpairedBlink): cached bond count, refreshed at most
// once per second because the host store walk must not run per frame.
int bondedPeerCount = 0;
bool bondsKnown = false, blinkPhase = false, blinkPainted = false;
uint32_t bondsCheckedAt = 0;

// Service indicator: while the board holds no BLE bond, every active LED blinks
// pure blue at 1 Hz so a factory-wiped (8 s BOOT) board is identifiable until a
// client pairs. It blinks regardless of state.on and never touches state or NVS.
// Returns true when this frame belongs to the indicator, so the caller skips the
// normal effect/render; the next frame after pairing or connecting renders again.
bool unpairedBlink(uint32_t now) {
  // A live central or an unreadable store must never blink falsely.
  if (!lightble::ready() || lightble::connected()) { blinkPainted = false; return false; }
  if (!bondsKnown || uint32_t(now - bondsCheckedAt) >= 1000) {
    bondedPeerCount = lightble::bondCount(); // >0 paired, 0 unpaired, -1 store error.
    bondsCheckedAt = now;
    bondsKnown = true;
  }
  if (bondedPeerCount != 0) { blinkPainted = false; return false; }
  const bool phase = (now / 1000) & 1;
  if (blinkPainted && phase == blinkPhase) return true; // Strip already shows this phase.
  blinkPhase = phase;
  blinkPainted = true;
  // 255 through a strip brightness of kMaxOutput is the same PWM ceiling the
  // normal render uses, so the blue is as bright as 100% UI.
  pixels.setBrightness(config::kMaxOutput);
  const uint16_t color = phase ? 0 : pixels.Color(0, 0, 255);
  for (size_t i = 0; i < light::ledCount(); ++i) pixels.setPixelColor(i, color);
  pixels.show();
  pixels.setBrightness(255); // Normal rendering scales per pixel instead.
  return true;
}
void renderLight() {
  if (unpairedBlink(millis())) return; // Indicator owns the strip; state stays untouched.
  // Pixels past the active count render black (see light::outputColor), so the
  // strip length can change without clearing the stored palette.
  for (size_t i = 0; i < light::kCount; ++i) {
    const light::Color c = light::outputColor(state, i, config::kMaxOutput, effectPhaseMs);
    pixels.setPixelColor(i, pixels.Color(c.r, c.g, c.b));
  }
  pixels.show();
}
void markChanged() {
  dirty = !hasSavedState || !light::equal(state, savedState);
  changedAt = millis();
  renderLight();
}
void applyState(const LightState &next, light::SavePolicy policy) {
  autoSaveEnabled = policy != light::SavePolicy::None;
  if (!light::equal(next, state)) {
    if (next.effect != state.effect || (!state.on && next.on)) {
      effectPhaseMs = 0;
      effectTick = millis();
    }
    state = next;
    ++revision;
    markChanged();
  }
}
void animateLight() {
  if (otaRebootPending) return; // Strip freezes while the reboot is scheduled.
  const uint32_t now = millis();
  const uint32_t elapsed = now - effectTick;
  effectTick = now;
  const bool animating = state.on && state.effect != light::Effect::Static;
  if (animating) effectPhaseMs = light::advancePhase(effectPhaseMs, elapsed, state.periodMs);
  if (uint32_t(now - lastFrame) < 20) return;
  lastFrame = now;
  // The unpaired indicator needs a frame clock even when nothing else animates,
  // so the cadence check runs ahead of the static/off shortcut.
  if (unpairedBlink(now)) return;
  if (!animating) return;
  renderLight(); // No Flash writes; no blocking animation delays.
}
// The active LED count lives in its own NVS key, so the palette record (v6,
// 237 bytes, 72 colours) stays byte-identical when the count changes.
bool saveLedCount() {
  if (!storageReady) return false;
  const bool ok = preferences.putUChar("led_count", light::ledCount()) == 1;
  if (ok) countDirty = false; // Cleared only by a successful write; otherwise retried.
  else storageOk = false;
  return ok;
}
bool saveState() {
  lastSaveAttempt = millis();
  if (!storageReady) return false;
  bool ok = true;
  if (hasSavedState && light::equal(state, savedState)) dirty = false;
  else {
    const light::Record value = light::encode(state);
    ok = preferences.putBytes("state_v2", value.data(), value.size()) == value.size();
    if (ok) { savedState = state; hasSavedState = true; dirty = false; }
  }
  // The count lives in its own key: one save attempt covers both keys, so a failed
  // count write is retried here instead of being masked by a later palette save.
  if (countDirty && !saveLedCount()) ok = false;
  storageOk = ok && !countDirty;
  return storageOk;
}
void loadLedCount() {
  // Missing or invalid values fall back to the factory default (not the physical
  // maximum): an erased board lights the 30-LED strip it ships with.
  if (!light::setLedCount(preferences.getUChar("led_count", uint8_t(config::kDefaultLedCount))))
    light::setLedCount(uint8_t(config::kDefaultLedCount));
}
void noCache() {
  server.sendHeader("Cache-Control", "no-store, max-age=0");
  server.sendHeader("X-Content-Type-Options", "nosniff");
}
void sendState(int code = 200) {
  char response[300];
  snprintf(response, sizeof(response),
           "{\"color\":\"#%02X%02X%02X\",\"brightness\":%u,\"on\":%s,"
           "\"saved\":%s,\"storageOk\":%s,\"maxOutput\":%u,\"advanced\":%s,\"savePolicy\":\"%s\"}",
           state.colors[0].r, state.colors[0].g, state.colors[0].b, state.brightness, state.on ? "true" : "false",
           (!dirty && storageOk) ? "true" : "false", storageOk ? "true" : "false",
           config::kMaxOutput, (!light::uniform(state) || state.effect != light::Effect::Static) ? "true" : "false",
           autoSaveEnabled ? "auto" : "none");
  noCache();
  server.send(code, "application/json", response);
}
void badRequest(const char *message) {
  noCache();
  server.send(400, "application/json", String("{\"error\":\"") + message + "\"}");
}
bool parseBrightness(const String &text, uint8_t &value) {
  if (text.length() == 0 || text.length() > 3) return false;
  unsigned result = 0;
  for (size_t i = 0; i < text.length(); ++i) {
    if (text[i] < '0' || text[i] > '9') return false;
    result = result * 10 + text[i] - '0';
  }
  if (result > 100) return false;
  value = result;
  return true;
}
void updateLight() {
  if (!server.hasArg("color") || !server.hasArg("brightness") || !server.hasArg("on")) {
    badRequest("Required: color, brightness, on"); return;
  }
  LightState next = state;
  const String color = server.arg("color");
  light::Color rgb;
  if (color.length() != 7 || !light::parseColor(color.c_str(), rgb)) { badRequest("Invalid color"); return; }
  next.colors.fill(rgb);
  next.effect = light::Effect::Static; // Legacy UI explicitly takes over as solid color.
  if (!parseBrightness(server.arg("brightness"), next.brightness)) {
    badRequest("Brightness must be 0..100"); return;
  }
  const String on = server.arg("on"), save = server.arg("save");
  if (on != "0" && on != "1") { badRequest("On must be 0 or 1"); return; }
  if (server.hasArg("save") && save != "0" && save != "1") {
    badRequest("Save must be 0 or 1"); return;
  }
  next.on = on == "1";
  applyState(next, light::SavePolicy::Auto);
  if (save == "1" && !saveState()) { sendState(503); return; }
  sendState();
}
void sendJson(JsonDocument &document, int code = 200) {
  String body;
  serializeJson(document, body);
  noCache();
  server.send(code, "application/json", body);
}
void apiError(int code, const char *name, const char *message, bool applied = false) {
  StaticJsonDocument<384> document;
  JsonObject error = document.createNestedObject("error");
  error["code"] = name; error["message"] = message;
  document["applied"] = applied;
  sendJson(document, code);
}
void fillState(JsonObject document, int code = 200) {
  document["apiVersion"] = 1; document["revision"] = revision;
  document["on"] = state.on; document["brightness"] = state.brightness;
  const size_t count = light::ledCount();
  document["ledCount"] = count;
  JsonArray palette = document.createNestedArray("pixels");
  for (size_t i = 0; i < count; ++i) {
    JsonObject pixel = palette.createNestedObject();
    char color[8];
    snprintf(color, sizeof(color), "#%02X%02X%02X", state.colors[i].r, state.colors[i].g, state.colors[i].b);
    pixel["index"] = i; pixel["color"] = color;
  }
  JsonObject effect = document.createNestedObject("effect");
  effect["type"] = state.effect == light::Effect::Breathe ? "breathe" :
                   (state.effect == light::Effect::Flow ? "flow" : "static");
  effect["phaseMs"] = light::phaseMsFor(state, effectPhaseMs); // 0..periodMs-1; 0 for static
  effect["periodMs"] = state.periodMs;
  effect["minPercent"] = state.minPercent; effect["maxPercent"] = state.maxPercent;
  effect["tail"] = state.tail; effect["curve"] = light::curveName(state.curve);
  effect["gamma"] = light::tailGamma(state);
  document["saved"] = !dirty && storageOk; document["storageOk"] = storageOk;
  document["savePolicy"] = autoSaveEnabled ? "auto" : "none";
  document["maxOutput"] = config::kMaxOutput;
  document["applied"] = true;
  if (code == 503) {
    JsonObject error = document.createNestedObject("error");
    error["code"] = "storage_failed";
    error["message"] = "Light applied but Flash save failed";
  }
}
void fillInfo(JsonObject document) {
  document["apiVersion"] = 1; document["firmwareVersion"] = config::kFirmwareVersion;
  document["device"] = "Xlightbox"; document["deviceId"] = WiFi.softAPmacAddress();
  document["ota"] = true;
  const esp_partition_t *otaPartition = esp_ota_get_running_partition();
  document["otaPartition"] = otaPartition ? otaPartition->label : "unknown";
  document["otaPending"] = otaVerifyPending; // true until the 10 s health hold confirms the image
  document["ledCount"] = light::ledCount();
  document["maxLedCount"] = unsigned(light::kCount); document["maxOutput"] = config::kMaxOutput;
  document["maxRequestBytes"] = 4096; document["autoSaveMs"] = config::kAutoSaveMs;
  document["bonds"] = lightble::bondCount(); // Stored bond count; -1 when the host store is unreadable.
  JsonArray effects = document.createNestedArray("effects"); effects.add("static"); effects.add("breathe"); effects.add("flow");
  JsonObject breathing = document.createNestedObject("breathe");
  breathing["minPeriodMs"] = light::kMinPeriod; breathing["maxPeriodMs"] = light::kMaxPeriod;
  breathing["synchronized"] = true;
  JsonObject flow = document.createNestedObject("flow");
  flow["minPeriodMs"] = light::kMinPeriod; flow["maxPeriodMs"] = light::kMaxPeriod;
  flow["maxTail"] = light::ledCount();
  JsonObject gamma = flow.createNestedObject("gamma");
  gamma["min"] = light::kMinTailGamma; gamma["max"] = light::kMaxTailGamma;
  gamma["default"] = light::kDefaultGammaQ / 50.0;
  JsonArray curves = document.createNestedArray("curves");
  curves.add("linear"); curves.add("easeIn"); curves.add("easeOut");
  curves.add("easeInOut"); curves.add("cosine");
  JsonArray transports = document.createNestedArray("transports");
  transports.add("wifi"); transports.add("ble");
  JsonObject ble = document.createNestedObject("ble");
  ble["protocolVersion"] = 1; ble["serviceUuid"] = lightble::kService;
  ble["maxMessageBytes"] = lightble::kMaxMessage; ble["maxFrameBytes"] = lightble::kMaxFrame;
  ble["encrypted"] = true; ble["maxConnections"] = 1; ble["ready"] = lightble::ready();
}
void apiState(int code = 200) {
  DynamicJsonDocument document(8192); // 72-pixel palette needs ~5.5 KB.
  fillState(document.to<JsonObject>(), code);
  // ArduinoJson drops members silently past the pool size; never send a partial reply.
  if (document.overflowed()) { apiError(500, "internal", "response exceeds JSON capacity"); return; }
  sendJson(document, code);
}
void apiInfo() {
  DynamicJsonDocument document(2048);
  fillInfo(document.to<JsonObject>());
  sendJson(document);
}
void processBle() {
  const lightble::Assembly* request = lightble::poll();
  if (!request) return;
  DynamicJsonDocument input(8192), output(8192);
  JsonObject body = output.createNestedObject("body");
  int status = 200;
  const char* error = light::parseBody(request->data.data(), request->size, input);
  const char* errorCode = "invalid_json";
  if (!error && input.overflowed()) { error = "request exceeds parser capacity"; errorCode = "invalid_argument"; }
  lightble::Operation op;
  if (!error) { errorCode = "invalid_argument"; error = lightble::operation(input.as<JsonVariantConst>(), op); }
  if (!error) {
    if (op == lightble::Operation::Info) fillInfo(body);
    else if (op == lightble::Operation::Get) fillState(body);
    else if (op == lightble::Operation::Save) {
      autoSaveEnabled = true; status = saveState() ? 200 : 503; fillState(body, status);
    } else {
      LightState next;
      light::SavePolicy policy;
      uint8_t count = light::ledCount();
      error = light::parseUpdate(input["state"].as<JsonVariantConst>(), state, next, policy, count);
      if (!error) {
        const bool countChanged = count != light::ledCount();
        if (countChanged && light::setLedCount(count)) { ++revision; countDirty = true; }
        applyState(next, policy);
        if (countChanged) markChanged(); // Repaint so pixels past the new count go dark.
        if (countDirty && !saveLedCount()) status = 503;
        if (policy == light::SavePolicy::Now && !saveState()) status = 503;
        fillState(body, status);
      }
    }
  }
  if (error) {
    status = 400;
    JsonObject detail = body.createNestedObject("error");
    detail["code"] = errorCode; detail["message"] = error; body["applied"] = false;
  }
  // ArduinoJson drops members silently past the pool size; a truncated state reply must
  // never reach the client as a success.
  if (output.overflowed()) {
    output.clear();
    status = 500;
    JsonObject failure = output.createNestedObject("body");
    JsonObject detail = failure.createNestedObject("error");
    detail["code"] = "internal"; detail["message"] = "response exceeds JSON capacity";
    failure["applied"] = false;
  }
  output["status"] = status;
  String serialized; serializeJson(output, serialized);
  lightble::respond(serialized.c_str(), serialized.length());
}
bool readApiBody(JsonDocument &document, bool optional = false) {
  const String body = server.arg("plain");
  if (!server.header("Transfer-Encoding").isEmpty()) {
    apiError(400, "invalid_argument", "Use Content-Length; chunked requests are unsupported"); return false;
  }
  const long length = server.header("Content-Length").toInt();
  if (optional && length == 0 && server.args() == 0) { document.to<JsonObject>(); return true; }
  String type = server.header("Content-Type");
  const int semicolon = type.indexOf(';');
  if (semicolon >= 0) type = type.substring(0, semicolon);
  type.trim();
  if (!type.equalsIgnoreCase("application/json")) {
    apiError(415, "unsupported_media_type", "Use Content-Type: application/json"); return false;
  }
  if (body.length() > 4096) {
    apiError(413, "payload_too_large", "JSON body exceeds 4096 bytes"); return false;
  }
  if (length != long(body.length()) || server.args() != 1 || !server.hasArg("plain")) {
    apiError(400, "invalid_argument", "Send a JSON body with Content-Length and no query parameters"); return false;
  }
  const char *error = light::parseBody(body.c_str(), body.length(), document);
  if (error) { apiError(400, "invalid_json", error); return false; }
  // A truncated parse would silently drop fields and apply a partial configuration.
  if (document.overflowed()) { apiError(413, "payload_too_large", "JSON body exceeds parser capacity"); return false; }
  return true;
}
void apiUpdate() {
  DynamicJsonDocument document(8192); // A 72-pixel payload deserializes to ~5 KB.
  if (!readApiBody(document)) return;
  LightState next;
  light::SavePolicy policy;
  uint8_t count = light::ledCount();
  const char *error = light::parseUpdate(document.as<JsonVariantConst>(), state, next, policy, count);
  if (error) { apiError(400, "invalid_argument", error); return; }
  const bool countChanged = count != light::ledCount();
  if (countChanged && light::setLedCount(count)) { ++revision; countDirty = true; }
  applyState(next, policy);
  if (countChanged) markChanged(); // Repaint so pixels past the new count go dark.
  if (countDirty && !saveLedCount()) { apiState(503); return; }
  if (policy == light::SavePolicy::Now && !saveState()) { apiState(503); return; }
  apiState();
}
void apiSave() {
  DynamicJsonDocument document(3072);
  if (!readApiBody(document, true)) return;
  if (!document.is<JsonObject>() || document.size() != 0) {
    apiError(400, "invalid_argument", "Save accepts only an empty object or empty body"); return;
  }
  autoSaveEnabled = true;
  apiState(saveState() ? 200 : 503);
}
void apiBleReset() {
  // Clearing a stale bond is the only recovery for an AuthenticationFailed pairing,
  // so it stays reachable over Wi-Fi even when no central can complete encryption.
  if (!lightble::ready()) { apiError(503, "unavailable", "BLE is not initialized"); return; }
  if (!lightble::resetBonds()) { apiError(503, "unavailable", "BLE bond reset failed"); return; }
  noCache();
  server.send(200, "application/json", "{\"apiVersion\":1,\"bleReset\":true}");
}
void resetOtaRequest() {
  otaActive = false; otaSawFile = false; otaDuplicate = false; otaTooSmall = false;
  otaFailed = false; otaComplete = false; otaBytes = 0; otaError = "";
  // otaRebootPending/otaRebootAt stay set: a scheduled reboot outlives the request.
}
void sendOtaError(int code, const char *name, const char *message) {
  DynamicJsonDocument document(512);
  document["apiVersion"] = 1;
  document["ota"] = false;
  JsonObject error = document.createNestedObject("error");
  error["code"] = name; error["message"] = message;
  sendJson(document, code);
}
void otaUpload() {
  // Non-multipart bodies take WebServer's raw path, which reuses the upload
  // callback without an HTTPUpload object; ignore them so the finish handler
  // reports the missing file part instead of dereferencing null.
  if (!server.header("Content-Type").startsWith("multipart/")) return;
  HTTPUpload &u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    if (otaSawFile || otaActive || otaRebootPending) {
      otaDuplicate = true;
      if (otaError.length() == 0) otaError = "Firmware update already in progress";
      return;
    }
    resetOtaRequest();
    otaSawFile = true;
    otaActive = true;
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      otaFailed = true; otaActive = false;
      otaError = Update.errorString();
      Update.abort();
    }
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (!otaActive || otaFailed || u.currentSize == 0) return;
    if (Update.write(u.buf, u.currentSize) != u.currentSize) {
      otaFailed = true; otaActive = false;
      otaError = Update.errorString();
      Update.abort();
      return;
    }
    otaBytes += u.currentSize;
  } else if (u.status == UPLOAD_FILE_END) {
    if (!otaActive || otaFailed) { otaActive = false; return; }
    otaActive = false;
    if (otaBytes < kOtaMinBytes) {
      otaTooSmall = true;
      Update.abort();
      return;
    }
    if (!Update.end(true)) { // Verify the image before switching the boot slot.
      otaFailed = true;
      otaError = Update.errorString();
      return;
    }
    otaComplete = true;
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    resetOtaRequest(); // The request is dead; the handler will not run.
  }
}
void otaFinish() {
  if (!otaSawFile) {
    sendOtaError(400, "invalid_argument", "Send the image as a multipart file part");
    resetOtaRequest();
    return;
  }
  if (otaDuplicate) {
    const String message = otaError.length() ? otaError : String("Firmware update already in progress");
    sendOtaError(400, "invalid_argument", message.c_str());
    resetOtaRequest();
    return;
  }
  if (otaActive) { // A malformed part ended before UPLOAD_FILE_END.
    Update.abort(); otaActive = false;
    otaFailed = true;
    if (otaError.length() == 0) otaError = "Upload incomplete";
  }
  if (otaTooSmall) {
    sendOtaError(400, "invalid_argument", "Firmware image is smaller than 65536 bytes");
    resetOtaRequest();
    return;
  }
  if (!otaComplete || otaFailed) {
    const String message = otaError.length() ? otaError : String(Update.errorString());
    sendOtaError(422, "ota_failed", message.length() ? message.c_str() : "Firmware update failed");
    resetOtaRequest();
    return;
  }
  otaRebootPending = true;
  otaRebootAt = millis() + kOtaRebootDelayMs;
  StaticJsonDocument<128> document;
  document["apiVersion"] = 1; document["ota"] = true;
  document["bytes"] = otaBytes; document["reboot"] = true;
  sendJson(document); // Flushed before loop() restarts the chip.
  resetOtaRequest();
}
void wrongMethod(const char *allowed) {
  server.sendHeader("Allow", allowed);
  apiError(405, "method_not_allowed", "HTTP method is not supported on this resource");
}
void portalRedirect() {
  noCache();
  server.sendHeader("Location", "http://192.168.4.1/");
  server.send(302, "text/plain", "Open http://192.168.4.1/");
}
void configureRoutes() {
  const char *headers[] = {"Content-Type", "Content-Length", "Transfer-Encoding"};
  server.collectHeaders(headers, 3);
  server.on("/", HTTP_GET, []() {
    noCache();
    server.send_P(200, "text/html; charset=utf-8", kIndexHtml);
  });
  server.on("/api/state", HTTP_GET, []() { sendState(); });
  server.on("/api/light", HTTP_POST, updateLight);
  server.on("/api/v1/info", HTTP_ANY, []() {
    if (server.method() == HTTP_GET) apiInfo(); else wrongMethod("GET");
  });
  server.on("/api/v1/state", HTTP_ANY, []() {
    if (server.method() == HTTP_GET) apiState();
    else if (server.method() == HTTP_POST) apiUpdate();
    else wrongMethod("GET, POST");
  });
  server.on("/api/v1/save", HTTP_ANY, []() {
    if (server.method() == HTTP_POST) apiSave(); else wrongMethod("POST");
  });
  server.on("/api/v1/ble/reset", HTTP_ANY, []() {
    if (server.method() == HTTP_POST) apiBleReset(); else wrongMethod("POST");
  });
  server.on("/api/v1/ota", HTTP_ANY, []() {
    if (server.method() == HTTP_POST) otaFinish(); else wrongMethod("POST");
  }, otaUpload);
  server.on("/favicon.ico", HTTP_GET, []() { server.send(204); });
  // Return a redirect, NOT the OS's internet-success response.
  const char *probes[] = {"/generate_204", "/gen_204", "/hotspot-detect.html",
      "/library/test/success.html", "/success.html", "/connecttest.txt",
      "/ncsi.txt", "/redirect", "/canonical.html"};
  for (const char *path : probes) server.on(path, HTTP_GET, portalRedirect);
  server.onNotFound([]() {
    if (server.uri().startsWith("/api/v1/")) {
      apiError(404, "not_found", "API resource not found");
    } else if (server.uri().startsWith("/api/")) {
      noCache(); server.send(404, "application/json", "{\"error\":\"Not found or wrong method\"}");
    } else { portalRedirect(); }
  });
}
void startNetwork() {
  lastNetworkAttempt = millis();
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_AP);
  if (!WiFi.softAPConfig(apIp, apIp, netmask) ||
      !WiFi.softAP(config::kSsid, config::kPassword, 6, false, 4)) {
    Serial.println("AP start failed; retrying in 5 seconds"); return;
  }
  const esp_err_t powerResult = esp_wifi_set_max_tx_power(config::kWifiTxPowerQuarterDbm);
  if (powerResult != ESP_OK) {
    Serial.printf("Wi-Fi TX power configuration failed: %d\n", int(powerResult));
  }
  dns.setTTL(60);
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  if (!dns.start(53, "*", apIp)) {
    Serial.println("DNS start failed; retrying in 5 seconds"); return;
  }
  server.begin();
  networkReady = true;
  Serial.println("Xlightbox ready: http://192.168.4.1/");
}
void factoryReset() {
  // Runs from loop(), never from a request handler, so no BLE write or HTTP
  // request is in flight when the NVS partition disappears. NimBLE bonds,
  // the state blob and led_count all live in this partition.
  const esp_err_t result = nvs_flash_erase();
  if (result != ESP_OK) {
    Serial.printf("NVS erase failed rc=%d\n", int(result));
    return; // Keep running with the existing settings instead of rebooting half-wiped.
  }
  Serial.println("NVS erased, rebooting to defaults");
  Serial.flush();
  ESP.restart();
}
void checkResetButton() {
  const bool pressed = digitalRead(config::kResetPin) == LOW;
  if (!pressed) { resetArmed = true; factoryArmed = true; buttonDown = false; return; }
  if (!buttonDown) { buttonAt = millis(); buttonDown = true; }
  const uint32_t held = uint32_t(millis() - buttonAt);
  if (resetArmed && held >= config::kResetHoldMs) {
    applyState(LightState{}, light::SavePolicy::Now);
    saveState();
    resetArmed = false;
    Serial.println("Light restored to warm default");
  }
  // One continuous hold keeps counting past 3 s: at 8 s the whole NVS partition
  // is erased. factoryArmed latches the action to one attempt per press.
  if (factoryArmed && held >= config::kFactoryHoldMs) {
    factoryArmed = false;
    factoryReset();
  }
}
void checkSerialStatus() {
  // Read-only USB diagnostic. Available after startup; never prints credentials.
  if (!Serial.available() || Serial.read() != '?') return;
  char response[360];
  snprintf(response, sizeof(response),
           "{\"device\":\"Xlightbox\",\"uptimeMs\":%lu,\"apReady\":%s,"
           "\"clients\":%u,\"color\":\"#%02X%02X%02X\",\"brightness\":%u,"
           "\"on\":%s,\"saved\":%s,\"storageOk\":%s,\"freeHeap\":%u,\"bonds\":%d}",
           static_cast<unsigned long>(millis()), networkReady ? "true" : "false",
           WiFi.softAPgetStationNum(), state.colors[0].r, state.colors[0].g, state.colors[0].b, state.brightness,
           state.on ? "true" : "false", (!dirty && storageOk) ? "true" : "false",
           storageOk ? "true" : "false", ESP.getFreeHeap(), lightble::bondCount());
  Serial.println(response);
  wifi_config_t apConfig = {};
  const esp_err_t configResult = esp_wifi_get_config(WIFI_IF_AP, &apConfig);
  int8_t txPower = 0;
  const esp_err_t powerResult = esp_wifi_get_max_tx_power(&txPower);
  const String apName = WiFi.softAPSSID();
  const String apAddress = WiFi.softAPIP().toString();
  const String apMac = WiFi.softAPmacAddress();
  snprintf(response, sizeof(response),
           "{\"wifiMode\":%d,\"apConfigResult\":%d,\"ssidMatches\":%s,"
           "\"channel\":%u,\"hidden\":%u,\"authMode\":%u,\"beaconMs\":%u,"
           "\"txPowerResult\":%d,\"txPowerQuarterDbm\":%d,\"ip\":\"%s\",\"apMac\":\"%s\"}",
           int(WiFi.getMode()), int(configResult), apName == config::kSsid ? "true" : "false",
           apConfig.ap.channel, apConfig.ap.ssid_hidden, apConfig.ap.authmode,
           apConfig.ap.beacon_interval, int(powerResult), int(txPower),
           apAddress.c_str(), apMac.c_str());
  Serial.println(response);
  Serial.printf("{\"firmwareVersion\":\"%s\",\"bleReady\":%s,\"bleConnected\":%s,\"bleEncrypted\":%s}\n",
                config::kFirmwareVersion,
                lightble::ready() ? "true" : "false", lightble::connected() ? "true" : "false",
                lightble::encrypted() ? "true" : "false");
}
} // namespace

void setup() {
  Serial.begin(115200); // Never wait for a USB serial connection.
  pinMode(config::kResetPin, INPUT_PULLUP);
  pinMode(config::kLedPin, OUTPUT);
  digitalWrite(config::kLedPin, LOW);
  pixels.begin();
  storageReady = preferences.begin("xlightbox", false);
  storageOk = storageReady;
  if (storageReady) {
    if (preferences.isKey("state_v2")) {
      const size_t length = preferences.getBytesLength("state_v2");
      uint8_t stored[light::kRecordSize]{};
      if ((length == light::kRecordSize || length == light::kRecordSizeV5 ||
           length == light::kRecordSizeV4 || length == light::kRecordSizeV3 ||
           length == light::kRecordSizeV2) &&
          preferences.getBytes("state_v2", stored, length) == length &&
          light::decode(stored, length, state)) {
        savedState = state; hasSavedState = true;
      }
    } else {
      light::decodeLegacy(preferences.getULong64("state", 0), state);
    }
    loadLedCount(); // Active LED count must be known before the first render.
  }
  effectTick = millis();
  markChanged(); // Restore the LEDs BEFORE starting Wi-Fi.
  configureRoutes();
  WiFi.persistent(false);
  startNetwork();
  // A fresh OTA image starts in ESP_OTA_IMG_PENDING_VERIFY. Hold for kOtaVerifyMs and
  // then confirm, so a hardware fault just after the update still rolls back.
  {
    esp_ota_img_states_t runningState = ESP_OTA_IMG_UNDEFINED;
    const esp_partition_t *runningPartition = esp_ota_get_running_partition();
    if (runningPartition &&
        esp_ota_get_state_partition(runningPartition, &runningState) == ESP_OK &&
        runningState == ESP_OTA_IMG_PENDING_VERIFY) {
      otaVerifyPending = true;
      otaVerifyAt = millis() + config::kOtaVerifyMs;
      Serial.printf("OTA image pending verification; confirming in %u ms\n",
                    unsigned(config::kOtaVerifyMs));
    }
  }
  // begin() reports host/GATT readiness only; an advertising start failure is logged and
  // retried by keepAdvertising(), so it no longer looks like a dead BLE stack here.
  if (!lightble::begin()) Serial.println("BLE initialization failed; Wi-Fi remains available");
}
void loop() {
  animateLight();
  processBle();
  // Own watchdog, after the request poll so a restart never lands inside a request.
  lightble::keepAdvertising(millis());
  if (networkReady) { dns.processNextRequest(); server.handleClient(); }
  else if (uint32_t(millis() - lastNetworkAttempt) >= 5000) startNetwork();
  if (otaVerifyPending && networkReady && int32_t(millis() - otaVerifyAt) >= 0) {
    const esp_err_t rc = esp_ota_mark_app_valid_cancel_rollback();
    if (rc == ESP_OK) {
      otaVerifyPending = false;
      Serial.println("OTA image confirmed; rollback cancelled");
    } else if (!otaConfirmFailLogged) {
      otaConfirmFailLogged = true;
      Serial.printf("OTA confirm failed rc=%d; bootloader will roll back\n", int(rc));
    }
  }
  if (otaRebootPending && int32_t(millis() - otaRebootAt) >= 0) {
    Serial.println("OTA image staged, rebooting");
    Serial.flush();
    ESP.restart();
  }
  checkResetButton();
  checkSerialStatus();
  const uint32_t now = millis();
  if ((dirty || countDirty) && autoSaveEnabled && uint32_t(now - changedAt) >= config::kAutoSaveMs &&
      uint32_t(now - lastSaveAttempt) >= config::kAutoSaveMs) saveState();
  delay(2);
}
