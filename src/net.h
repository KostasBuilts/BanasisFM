// Wi-Fi: join the saved network, fall back to a WPA2 hotspot, and find the way back.
#pragma once

#include <stdint.h>

enum class NetMode : uint8_t { CONNECTING, STA, STA_LOST, AP };

struct NetStatus {
  NetMode mode;
  char ssid[33];
  int8_t rssi;  // 0 in AP mode
  char ip[16];
};

// All functions run in the loop task only.
void netBegin();
void netLoop();
bool netSaveCreds(const char *ssid, const char *pass);  // validates and stores; caller reboots
bool netUp();  // STA connected or hotspot running
void netStatus(NetStatus &out);
const char *netModeStr(NetMode m);
#ifdef TEST_HOOKS
void netForceAp();
#endif
