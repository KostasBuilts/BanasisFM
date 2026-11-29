// The two queues between modules: events into loop(), commands from the web UI into loop().
#pragma once

#include <stdint.h>

enum EvType : uint8_t {
  EV_STATUS,  // some status snapshot changed; loop() re-broadcasts
  EV_OTA,     // OTA progress; state/msg below
};

struct Ev {
  EvType type;
  const char *state;  // string literal, e.g. "checking"
  char msg[32];
};

enum CmdType : uint8_t { CMD_VOL, CMD_WIFI, CMD_SET_ADMIN, CMD_CHECK, CMD_REBOOT, CMD_FORCE_AP, CMD_CRASH };

struct Cmd {
  CmdType type;
  int v;
  char ssid[33];
  char pass[65];  // Wi-Fi or admin password
};

void eventsBegin();
// Never block; a full queue drops the item (status is re-sent at 1 Hz anyway).
void postEvent(const Ev &e);
bool nextEvent(Ev &e);
bool postCmd(const Cmd &c);
bool postCmd(CmdType type);  // for commands without arguments
bool nextCmd(Cmd &c);
