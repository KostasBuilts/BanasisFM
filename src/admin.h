// Admin password for the web UI, /update and ArduinoOTA. Chosen on first boot, kept in NVS.
#pragma once

#include <stddef.h>

static constexpr const char *ADMIN_USER = "admin";

void adminBegin();                        // loads the password from NVS
const char *adminPassword();              // "" until one is set; read-only after adminBegin()
bool adminValid(const char *pass, size_t len);
bool adminSave(const char *pass);         // loop task only (NVS write)
