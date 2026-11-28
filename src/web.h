// HTTP server: embedded UI, /token, /ws (JSON), captive-portal redirects.
#pragma once

#include <stddef.h>

void webBegin();
void webLoop();                       // loop task: drops dead WebSocket clients
void webBroadcast(const char *json);  // loop task
size_t webClients();
