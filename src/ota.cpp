#include "ota.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <NetworkClientSecure.h>
#include <esp_ota_ops.h>

#include "admin.h"
#include "audio.h"
#include "config.h"
#include "events.h"
#include "net.h"
#include "text_utils.h"

// The core marks a new image valid at boot unless this returns true (esp32-hal-misc.c:315).
// We decide ourselves, 30 s after boot, in validateOnce().
extern "C" bool verifyRollbackLater() { return true; }

namespace {

void validateOnce() {
  static bool done = false;
  if (done || millis() < ROLLBACK_CHECK_MS) return;
  done = true;

  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
      state != ESP_OTA_IMG_PENDING_VERIFY)
    return;  // not a fresh OTA image (USB flash, or already validated)

  size_t heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  bool ok = audioReady() && netUp() && heap > ROLLBACK_MIN_HEAP;
  Serial.printf("[OTA] Validation: audio=%d net=%d heap=%u -> %s\n", audioReady(), netUp(), (unsigned)heap,
                ok ? "valid" : "rollback");
  Serial.flush();
  if (ok) esp_ota_mark_app_valid_cancel_rollback();
  else esp_ota_mark_app_invalid_rollback_and_reboot();
}

bool pullRequested = false;
// ponytail: "daily" counts uptime, so a radio rebooted more often than every 24 h never checks; use SNTP time if that matters.
uint32_t nextPull = OTA_PULL_PERIOD_MS;

void report(const char *state, const char *msg = "") {
  Ev e{EV_OTA, state, ""};
  strlcpy(e.msg, msg, sizeof(e.msg));
  postEvent(e);
  Serial.printf("[OTA] Pull: %s %s\n", state, msg);
}

// Blocks loop() for the download; audio has its own task and is idle anyway.
void pull() {
  NetStatus n;
  netStatus(n);
  if (n.mode != NetMode::STA) return report("error", "needs the home Wi-Fi");
  if (audioPlaying()) return report("error", "audio is playing");
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < OTA_PULL_MIN_HEAP) return report("error", "low memory");
  report("checking");

  NetworkClientSecure client;
  client.useBuiltinCACertBundle();
  char remote[16] = "";
  {
    HTTPClient http;
    http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);  // latest/download/... redirects to the asset host
    if (!http.begin(client, String(GH_RELEASE_URL) + "version.json")) return report("error", "bad URL");
    int code = http.GET();
    if (code != HTTP_CODE_OK) {
      char m[32];
      snprintf(m, sizeof(m), "version.json HTTP %d", code);
      http.end();
      return report("error", m);
    }
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getString());
    http.end();
    if (err) return report("error", "bad version.json");
    strlcpy(remote, doc["version"] | "", sizeof(remote));
  }
  if (!semverNewer(remote, FW_VERSION)) return report("uptodate", FW_VERSION);

  report("downloading", remote);
  HTTPUpdate updater;
  updater.rebootOnUpdate(false);
  updater.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  if (updater.update(client, String(GH_RELEASE_URL) + "firmware.bin") != HTTP_UPDATE_OK)
    return report("error", updater.getLastErrorString().c_str());
  if (!otaImageOk()) return report("error", "not a BanasisFM image");
  report("rebooting", remote);
  postCmd(CMD_REBOOT);
}

void pullWhenDue() {
  if (!pullRequested && (int32_t)(millis() - nextPull) < 0) return;
  bool onDemand = pullRequested;
  pullRequested = false;
  NetStatus n;
  netStatus(n);
  if (!onDemand && (audioPlaying() || n.mode != NetMode::STA)) {
    nextPull = millis() + OTA_PULL_RETRY_MS;  // daily check: try again in an hour
    return;
  }
  nextPull = millis() + OTA_PULL_PERIOD_MS;
  pull();
}

}  // namespace

void otaCheckNow() { pullRequested = true; }

// ponytail: checked after the write, so ArduinoOTA's client already saw "OK"; check the first chunk's app header to fail early.
bool otaImageOk() {
  const esp_partition_t *next = esp_ota_get_boot_partition();  // Update.end() just pointed boot here
  esp_app_desc_t desc{};
  if (next != esp_ota_get_running_partition() && esp_ota_get_partition_description(next, &desc) == ESP_OK &&
      strncmp(desc.project_name, esp_app_get_description()->project_name, sizeof(desc.project_name)) == 0)
    return true;
  Serial.printf("[OTA] Rejected image \"%.32s\": not %s\n", desc.project_name, esp_app_get_description()->project_name);
  esp_ota_set_boot_partition(esp_ota_get_running_partition());
  return false;
}

void otaBegin() {
  const esp_partition_t *running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY)
    Serial.printf("[OTA] New image in %s, validating in %u s\n", running->label, (unsigned)(ROLLBACK_CHECK_MS / 1000));

  if (!adminPassword()[0]) return;  // never run ArduinoOTA without a password
  ArduinoOTA.setHostname(MDNS_HOST)
      .setPassword(adminPassword())
      .setMdnsEnabled(false)  // net already runs the mDNS responder
      .setRebootOnSuccess(false)
      .onStart([] {
        Serial.println("[OTA] ArduinoOTA start");
        audioPause();
      })
      .onEnd([] {
        if (otaImageOk()) postCmd(CMD_REBOOT);
      })
      .onError([](ota_error_t e) { Serial.printf("[OTA] ArduinoOTA error %u\n", (unsigned)e); });
  ArduinoOTA.begin();
}

void otaLoop() {
  if (adminPassword()[0]) ArduinoOTA.handle();
  validateOnce();
  pullWhenDue();
}
