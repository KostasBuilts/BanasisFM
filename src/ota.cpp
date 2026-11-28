#include "ota.h"

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <esp_ota_ops.h>

#include "admin.h"
#include "audio.h"
#include "config.h"
#include "events.h"
#include "net.h"

// The core marks a new image valid at boot unless this returns true (esp32-hal-misc.c:315).
// We decide ourselves, 30 s after boot, in validateOnce().
extern "C" bool verifyRollbackLater() { return true; }

namespace {

void requestReboot() {
  Cmd c{};
  c.type = CMD_REBOOT;
  postCmd(c);
}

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

}  // namespace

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
        if (otaImageOk()) requestReboot();
      })
      .onError([](ota_error_t e) { Serial.printf("[OTA] ArduinoOTA error %u\n", (unsigned)e); });
  ArduinoOTA.begin();
}

void otaLoop() {
  if (adminPassword()[0]) ArduinoOTA.handle();
  validateOnce();
}
