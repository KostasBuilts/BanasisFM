#include "web.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include <Update.h>
#include <WiFi.h>

#include "admin.h"
#include "audio.h"
#include "events.h"
#include "ota.h"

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

// POST /update: one upload at a time. All callbacks run in async_tcp, so no lock is needed.
enum class Upload : uint8_t { WRITING, DENIED, FAILED, WRONG_IMAGE, DONE };
AsyncWebServerRequest *uploader = nullptr;
Upload upload = Upload::FAILED;

bool authorized(AsyncWebServerRequest *r) { return r->authenticate(ADMIN_USER, adminPassword()); }

void onUploadChunk(AsyncWebServerRequest *r, const String &, size_t index, uint8_t *data, size_t len, bool final) {
  if (index == 0) {
    if (uploader) return;  // busy: this request is answered with 409
    uploader = r;
    r->onDisconnect([r] {
      if (uploader != r) return;
      if (upload == Upload::WRITING) Update.abort();
      uploader = nullptr;
    });
    if (!authorized(r)) {
      upload = Upload::DENIED;
      return;
    }
    Serial.println("[OTA] Upload start");
    audioPause();
    upload = Update.begin(UPDATE_SIZE_UNKNOWN) ? Upload::WRITING : Upload::FAILED;
  }
  if (r != uploader || upload != Upload::WRITING) return;
  // ponytail: flash writes (and the otadata write in otaImageOk) block async_tcp a few ms per chunk;
  // move them to a loop-side buffer if the UI stalls during uploads.
  if (Update.write(data, len) != len) {
    Update.abort();
    upload = Upload::FAILED;
  } else if (final) {
    upload = !Update.end(true) ? Upload::FAILED : otaImageOk() ? Upload::DONE : Upload::WRONG_IMAGE;
  }
}

void onUploadDone(AsyncWebServerRequest *r) {
  if (r != uploader) {
    if (!authorized(r)) return r->requestAuthentication(AUTH_BASIC, "BanasisFM");
    return r->send(uploader ? 409 : 400, "text/plain", uploader ? "Another update is running" : "No firmware file");
  }
  Upload result = upload;
  if (result == Upload::WRITING) {  // body ended without the final chunk
    Update.abort();
    result = Upload::FAILED;
  }
  uploader = nullptr;
  switch (result) {
    case Upload::DENIED: return r->requestAuthentication(AUTH_BASIC, "BanasisFM");
    case Upload::WRONG_IMAGE: return r->send(400, "text/plain", "Not a BanasisFM image");
    case Upload::DONE: {
      Serial.println("[OTA] Upload done");
      r->send(200, "text/plain", "OK");
      postCmd(CMD_REBOOT);
      return;
    }
    default: return r->send(500, "text/plain", Update.errorString());
  }
}

// First boot: no admin password yet, so only the setup form is served. No token, no /ws, no /update.
// ponytail: whoever reaches the radio first sets the password (trust on first use); add a hardware button if that matters.
void beginSetupMode() {
  server.on("/setup", HTTP_GET, [](AsyncWebServerRequest *r) { r->send(200, "text/plain", "setup"); });
  server.on("/setup", HTTP_POST, [](AsyncWebServerRequest *r) {
    const AsyncWebParameter *p = r->getParam("pass", true);
    if (!p || !adminValid(p->value().c_str(), p->value().length())) return r->send(400, "text/plain", "8-63 characters");
    Cmd cmd{};
    cmd.type = CMD_SET_ADMIN;
    strlcpy(cmd.pass, p->value().c_str(), sizeof(cmd.pass));
    r->send(postCmd(cmd) ? 200 : 503);
  });
}

}  // namespace

void webBegin() {
  server.on("/", HTTP_GET, sendUi);
  server.on("/hotspot-detect.html", HTTP_GET, toPortal);
  server.on("/generate_204", HTTP_GET, toPortal);
  server.onNotFound([](AsyncWebServerRequest *r) {
    if (WiFi.getMode() & WIFI_AP) toPortal(r);
    else r->send(404);
  });

  if (!adminPassword()[0]) {
    beginSetupMode();
    server.begin();
    return;
  }

  snprintf(token, sizeof(token), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
  basicAuth.setUsername(ADMIN_USER);
  basicAuth.setPassword(adminPassword());
  basicAuth.setRealm("BanasisFM");
  // ponytail: Basic auth over plain HTTP, readable by anyone sniffing the LAN/hotspot; use Digest or TLS outside a trusted network.
  basicAuth.setAuthType(AUTH_BASIC);
  basicAuth.generateHash();

  ws.onEvent(onWsEvent);
  ws.addMiddleware([](AsyncWebServerRequest *r, ArMiddlewareNext next) {
    const AsyncWebParameter *t = r->getParam("t");
    if (!t || t->value() != token) return r->send(401);
    next();
  });
  server.addHandler(&ws);
  server.on("/token", HTTP_GET, [](AsyncWebServerRequest *r) { r->send(200, "text/plain", token); })
      .addMiddleware(&basicAuth);
  server.on("/update", HTTP_POST, onUploadDone, onUploadChunk);  // auth checked inside, per chunk 0 and at the end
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
