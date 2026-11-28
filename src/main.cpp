// M1 skeleton: links every library so the size budget is measured early.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include <ESPmDNS.h>
#include <HTTPUpdate.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WiFi.h>

#include "AudioTools.h"
#include "BluetoothA2DPSink.h"
#include "config.h"
#include "secrets.h"

// Built in setup(): their constructors allocate, which fails during global init.
I2SStream *i2s;
BluetoothA2DPSink *a2dp;
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");
DNSServer dns;

void setup() {
  Serial.begin(115200);
  Serial.printf("\nBanasisFM %s, PSRAM %u bytes\n", FW_VERSION, (unsigned)ESP.getPsramSize());

  i2s = new I2SStream();
  a2dp = new BluetoothA2DPSink(*i2s);
  auto cfg = i2s->defaultConfig(TX_MODE);
  cfg.pin_bck = DAC_PIN_BCK;
  cfg.pin_ws = DAC_PIN_LCK;
  cfg.pin_data = DAC_PIN_DIN;
  cfg.i2s_format = I2S_STD_FORMAT;
  i2s->begin(cfg);
  a2dp->start(BT_NAME);

  Preferences prefs;
  prefs.begin("net", true);
  String ssid = prefs.getString("ssid", "");
  prefs.end();
  if (ssid.length()) WiFi.begin(ssid.c_str());
  else WiFi.softAP(AP_SSID, AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());
  MDNS.begin(MDNS_HOST);

  server.addHandler(&ws);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *r) {
    JsonDocument doc;
    doc["fw"] = FW_VERSION;
    String out;
    serializeJson(doc, out);
    r->send(200, "application/json", out);
  });
  server.begin();

  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.begin();

  Serial.printf("[MEM] internal %u, psram %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void loop() {
  ArduinoOTA.handle();
  dns.processNextRequest();
  static bool pulled = false;
  if (!pulled && WiFi.isConnected()) {
    pulled = true;
    NetworkClientSecure client;
    client.useBuiltinCACertBundle();
    HTTPUpdate up;
    up.update(client, String(GH_RELEASE_URL) + "firmware.bin");
  }
  delay(10);
}
