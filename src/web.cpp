#include "web.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <WiFi.h>

#include "events.h"
#include "secrets.h"

// web/index.html, gzipped at build time by tools/gzip_ui.py (board_build.embed_files).
extern const uint8_t ui_start[] asm("_binary__pio_ui_index_html_gz_start");
extern const uint8_t ui_end[] asm("_binary__pio_ui_index_html_gz_end");

namespace {

AsyncWebServer server(80);
AsyncWebSocket ws("/ws");
AsyncAuthenticationMiddleware basicAuth;
char token[17];  // per boot; handed out by /token, required by /ws

// Runs in async_tcp: parse, validate, queue for loop(). Nothing here blocks.
void onWsEvent(AsyncWebSocket *, AsyncWebSocketClient *, AwsEventType type, void *arg, uint8_t *data,
               size_t len) {
  if (type == WS_EVT_CONNECT) {
    postEvent({EV_STATUS, nullptr, ""});  // send the new client a status right away
    return;
  }
  if (type != WS_EVT_DATA) return;
  auto *info = static_cast<AwsFrameInfo *>(arg);
  if (!info->final || info->index != 0 || info->len != len || info->opcode != WS_TEXT) return;

  JsonDocument doc;
  if (deserializeJson(doc, data, len)) return;
  const char *c = doc["c"] | "";
  Cmd cmd{};
  if (!strcmp(c, "vol")) {
    cmd.type = CMD_VOL;
    cmd.v = doc["v"] | -1;
    if (cmd.v < 0 || cmd.v > 127) return;
  } else if (!strcmp(c, "wifi")) {
    cmd.type = CMD_WIFI;
    const char *ssid = doc["ssid"] | "";
    const char *pass = doc["pass"] | "";
    if (strlen(ssid) >= sizeof(cmd.ssid) || strlen(pass) >= sizeof(cmd.pass)) return;
    strlcpy(cmd.ssid, ssid, sizeof(cmd.ssid));
    strlcpy(cmd.pass, pass, sizeof(cmd.pass));
  } else if (!strcmp(c, "check")) {
    cmd.type = CMD_CHECK;
  } else if (!strcmp(c, "reboot")) {
    cmd.type = CMD_REBOOT;
#ifdef TEST_HOOKS
  } else if (!strcmp(c, "forceap")) {
    cmd.type = CMD_FORCE_AP;
  } else if (!strcmp(c, "crash")) {
    cmd.type = CMD_CRASH;
#endif
  } else {
    Serial.printf("[WEB] Unknown command \"%s\"\n", c);
    return;
  }
  if (!postCmd(cmd)) Serial.println("[WEB] Command queue full, dropped");
}

void sendUi(AsyncWebServerRequest *r) {
  AsyncWebServerResponse *res = r->beginResponse(200, "text/html", ui_start, ui_end - ui_start);
  res->addHeader("Content-Encoding", "gzip");
  r->send(res);
}

// Phones probe these to detect a captive network; any reply but the expected one opens the sheet.
void toPortal(AsyncWebServerRequest *r) { r->redirect("http://192.168.4.1/"); }

}  // namespace

void webBegin() {
  snprintf(token, sizeof(token), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());

  basicAuth.setUsername(WEB_USER);
  basicAuth.setPassword(WEB_PASS);
  basicAuth.setRealm("BanasisFM");
  basicAuth.setAuthType(AUTH_BASIC);
  basicAuth.generateHash();

  ws.onEvent(onWsEvent);
  ws.addMiddleware([](AsyncWebServerRequest *r, ArMiddlewareNext next) {
    const AsyncWebParameter *t = r->getParam("t");
    if (!t || t->value() != token) return r->send(401);
    next();
  });
  server.addHandler(&ws);

  server.on("/", HTTP_GET, sendUi);
  server.on("/token", HTTP_GET, [](AsyncWebServerRequest *r) { r->send(200, "text/plain", token); })
      .addMiddleware(&basicAuth);
  server.on("/hotspot-detect.html", HTTP_GET, toPortal);
  server.on("/generate_204", HTTP_GET, toPortal);
  server.onNotFound([](AsyncWebServerRequest *r) {
    if (WiFi.getMode() & WIFI_AP) toPortal(r);
    else r->send(404);
  });
  server.begin();
}

void webLoop() {
  static uint32_t last = 0;
  if (millis() - last < 1000) return;
  last = millis();
  ws.cleanupClients();
}

void webBroadcast(const char *json) { ws.textAll(json); }

size_t webClients() { return ws.count(); }
