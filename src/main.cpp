// BanasisFM: Bluetooth A2DP receiver -> PCM5102A, controlled from a Wi-Fi web UI.
#include <Arduino.h>

#include "audio.h"
#include "events.h"
#include "net.h"

static constexpr uint32_t HEAP_LOG_MS = 10000;

static void logHeap() {
  Serial.printf("[MEM] internal free %u, min %u, largest %u\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

static void printStatus() {
  AudioStatus a;
  audioStatus(a);
  Serial.printf("[STATUS] bt=%s audio=%s vol=%u rate=%u title=\"%s\" artist=\"%s\" album=\"%s\"\n",
                audioConnStr(a.conn), audioStateStr(a.audio), a.vol, a.rate, a.title, a.artist,
                a.album);
  NetStatus n;
  netStatus(n);
  Serial.printf("[STATUS] wifi=%s ssid=\"%s\" rssi=%d ip=%s\n", netModeStr(n.mode), n.ssid, n.rssi, n.ip);
}

void setup() {
  Serial.begin(115200);
  Serial.printf("\nBanasisFM %s\n", FW_VERSION);
  eventsBegin();
  audioBegin();
  netBegin();
  logHeap();
}

void loop() {
  netLoop();
  bool changed = false;
  Ev e;
  while (nextEvent(e)) changed = true;
  if (changed) printStatus();

  static uint32_t lastHeapLog = 0;
  if (millis() - lastHeapLog >= HEAP_LOG_MS) {
    lastHeapLog = millis();
    logHeap();
  }
  delay(10);
}
