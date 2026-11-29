// BanasisFM: Bluetooth A2DP receiver -> PCM5102A, controlled from a Wi-Fi web UI.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_ota_ops.h>

#include "admin.h"
#include "audio.h"
#include "events.h"
#include "net.h"
#include "ota.h"
#include "web.h"

static constexpr uint32_t HEAP_LOG_MS = 60000;
static constexpr uint32_t STATUS_PERIOD_MS = 1000;

static bool rebootPending = false;
static uint32_t rebootAt = 0;

static void scheduleReboot() {  // short delay so the last WebSocket frame goes out
  rebootPending = true;
  rebootAt = millis() + 500;
}

static const char *resetReasonStr(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_SW: return "SW";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WDT";
    case ESP_RST_TASK_WDT: return "TASK_WDT";
    case ESP_RST_WDT: return "WDT";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    default: return "OTHER";
  }
}

static void logHeap() {
  Serial.printf("[MEM] internal free %u, min %u, largest %u\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

static void broadcastStatus() {
  AudioStatus a;
  audioStatus(a);
  NetStatus n;
  netStatus(n);

  JsonDocument doc;
  doc["t"] = "status";
  JsonObject bt = doc["bt"].to<JsonObject>();
  bt["conn"] = audioConnStr(a.conn);
  bt["audio"] = audioStateStr(a.audio);
  bt["vol"] = a.vol;
  bt["rate"] = a.rate;
  bt["title"] = a.title;
  bt["artist"] = a.artist;
  bt["album"] = a.album;
  JsonObject wifi = doc["wifi"].to<JsonObject>();
  wifi["mode"] = netModeStr(n.mode);
  wifi["ssid"] = n.ssid;
  wifi["rssi"] = n.rssi;
  wifi["ip"] = n.ip;
  JsonObject sys = doc["sys"].to<JsonObject>();
  sys["fw"] = FW_VERSION;
  sys["slot"] = esp_ota_get_running_partition()->label;
  sys["up"] = millis() / 1000;
  sys["heap"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  sys["psram"] = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  sys["reset"] = resetReasonStr(esp_reset_reason());
#ifdef TEST_HOOKS
  sys["test"] = true;
#else
  sys["test"] = false;
#endif

  static char buf[1536];  // three 127-byte tags, up to doubled by JSON escaping, plus ~300 bytes of fields
  serializeJson(doc, buf, sizeof(buf));
  webBroadcast(buf);
}

static void broadcastOta(const Ev &e) {
  JsonDocument doc;
  doc["t"] = "ota";
  doc["state"] = e.state;
  doc["msg"] = e.msg;
  char buf[128];
  serializeJson(doc, buf, sizeof(buf));
  webBroadcast(buf);
}

static void handleCommand(const Cmd &c) {
  switch (c.type) {
    case CMD_VOL:
      audioSetVolume(c.v);
      break;
    case CMD_WIFI:
      if (netSaveCreds(c.ssid, c.pass)) {
        Serial.printf("[NET] Saved \"%s\", rebooting\n", c.ssid);
        scheduleReboot();
      } else {
        webBroadcast("{\"t\":\"error\",\"msg\":\"Invalid Wi-Fi credentials\"}");
      }
      break;
    case CMD_SET_ADMIN:
      if (adminSave(c.pass)) {
        Serial.println("[SYS] Admin password set, rebooting");
        scheduleReboot();
      } else {
        Serial.println("[SYS] Could not save the admin password");
      }
      break;
    case CMD_CHECK:
      otaCheckNow();
      break;
    case CMD_REBOOT:
      Serial.println("[SYS] Reboot requested");
      scheduleReboot();
      break;
#ifdef TEST_HOOKS
    case CMD_FORCE_AP:
      netForceAp();
      break;
    case CMD_CRASH:
      Serial.println("[TEST] Simulated crash");
      Serial.flush();
      abort();
#endif
    default:
      break;
  }
}

void setup() {
  Serial.begin(115200);
  Serial.printf("\nBanasisFM %s, slot %s, reset %s\n", FW_VERSION, esp_ota_get_running_partition()->label,
                resetReasonStr(esp_reset_reason()));
  eventsBegin();
  adminBegin();
  audioBegin();
  netBegin();
  webBegin();
  otaBegin();
  if (!adminPassword()[0]) Serial.println("[SYS] No admin password yet: open the web UI to set one");
  logHeap();
}

void loop() {
  netLoop();
  webLoop();
  otaLoop();

  Cmd c;
  while (nextCmd(c)) handleCommand(c);

  bool changed = false;
  Ev e;
  while (nextEvent(e)) {
    if (e.type == EV_OTA) broadcastOta(e);
    else changed = true;
  }
  static uint32_t lastStatus = 0;
  if (webClients() && (changed || millis() - lastStatus >= STATUS_PERIOD_MS)) {
    lastStatus = millis();
    broadcastStatus();
  }

  static uint32_t lastHeapLog = 0;
  if (millis() - lastHeapLog >= HEAP_LOG_MS) {
    lastHeapLog = millis();
    logHeap();
  }

  if (rebootPending && (int32_t)(millis() - rebootAt) >= 0) {
    Serial.flush();
    ESP.restart();
  }
  delay(10);
}
