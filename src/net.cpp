#include "net.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>

#include "audio.h"
#include "config.h"
#include "events.h"
#include "secrets.h"

namespace {

NetMode mode = NetMode::CONNECTING;
uint32_t since = 0;      // when the current mode started
uint32_t lastScan = 0;
char savedSsid[33] = "";
DNSServer dns;

void setMode(NetMode m) {
  mode = m;
  since = millis();
  Serial.printf("[NET] Mode: %s\n", netModeStr(m));
  postEvent({EV_STATUS, nullptr, ""});
}

void startAp() {
  if (WiFi.getMode() & WIFI_STA) {
    WiFi.setAutoReconnect(false);
    WiFi.disconnect();
  }
  WiFi.mode(WIFI_AP_STA);  // STA side stays idle, only used to scan for the home network
  WiFi.softAP(AP_SSID, AP_PASS);
  // Every name resolves to us, radio.local included; that is what opens the captive sheet.
  dns.start(53, "*", WiFi.softAPIP());
  lastScan = millis();
  setMode(NetMode::AP);
}

// Hotspot idle and home network back in range: reboot and join it.
void rescan() {
  int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  if (n >= 0) {
    for (int16_t i = 0; i < n; i++) {
      if (WiFi.SSID(i) == savedSsid) {
        Serial.printf("[NET] \"%s\" is back, rebooting to join it\n", savedSsid);
        Serial.flush();
        ESP.restart();
      }
    }
    WiFi.scanDelete();
  }
  if (millis() - lastScan < AP_RESCAN_MS) return;
  if (!savedSsid[0] || WiFi.softAPgetStationNum() > 0 || audioPlaying()) return;
  lastScan = millis();
  WiFi.scanNetworks(true);
}

void formatIp(char *out, IPAddress ip) { snprintf(out, 16, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]); }

}  // namespace

void netBegin() {
  WiFi.persistent(false);  // credentials live in our own NVS namespace
  WiFi.setHostname(MDNS_HOST);

  Preferences prefs;
  prefs.begin("net", false);  // read-write so the namespace gets created on first boot
  char pass[65] = "";
  if (prefs.isKey("ssid")) {
    prefs.getString("ssid", savedSsid, sizeof(savedSsid));
    prefs.getString("pass", pass, sizeof(pass));
  }
  prefs.end();

  if (savedSsid[0]) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(savedSsid, pass);
    setMode(NetMode::CONNECTING);
  } else {
    startAp();
  }

  // The mDNS responder serves both the STA and the AP interface.
  MDNS.begin(MDNS_HOST);
  MDNS.addService("http", "tcp", 80);
}

void netLoop() {
  bool connected = WiFi.status() == WL_CONNECTED;
  switch (mode) {
    case NetMode::CONNECTING:
      if (connected) setMode(NetMode::STA);
      else if (millis() - since > STA_CONNECT_TIMEOUT_MS) startAp();
      break;
    case NetMode::STA:
      if (!connected) setMode(NetMode::STA_LOST);  // the core keeps reconnecting on its own
      break;
    case NetMode::STA_LOST:
      if (connected) setMode(NetMode::STA);
      else if (millis() - since > STA_LOST_TO_AP_MS) startAp();
      break;
    case NetMode::AP:
      rescan();
      break;
  }
}

bool netSaveCreds(const char *ssid, const char *pass) {
  size_t s = strlen(ssid), p = strlen(pass);
  if (s < 1 || s > 32 || (p != 0 && (p < 8 || p > 63))) return false;  // WPA2 limits
  Preferences prefs;
  prefs.begin("net", false);
  bool ok = prefs.putString("ssid", ssid) == s && prefs.putString("pass", pass) == p;
  prefs.end();
  return ok;
}

bool netUp() { return mode == NetMode::STA || mode == NetMode::AP; }

void netStatus(NetStatus &out) {
  out.mode = mode;
  if (mode == NetMode::AP) {
    strlcpy(out.ssid, AP_SSID, sizeof(out.ssid));
    out.rssi = 0;
    formatIp(out.ip, WiFi.softAPIP());
  } else {
    strlcpy(out.ssid, savedSsid, sizeof(out.ssid));
    out.rssi = mode == NetMode::STA ? WiFi.RSSI() : 0;
    formatIp(out.ip, WiFi.localIP());
  }
}

const char *netModeStr(NetMode m) {
  switch (m) {
    case NetMode::STA: return "sta";
    case NetMode::STA_LOST: return "sta_lost";
    case NetMode::AP: return "ap";
    default: return "connecting";
  }
}

#ifdef TEST_HOOKS
void netForceAp() { startAp(); }
#endif
