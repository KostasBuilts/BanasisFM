// Copy to secrets/secrets.h (ignored by git) and change every value.
#pragma once

static constexpr const char *AP_PASS = "change-me-ap";     // WPA2, 8-63 chars
static constexpr const char *WEB_USER = "admin";           // Basic auth for the web UI and /update
static constexpr const char *WEB_PASS = "change-me-web";
static constexpr const char *OTA_PASS = "change-me-ota";   // ArduinoOTA; same value in secrets.ini
