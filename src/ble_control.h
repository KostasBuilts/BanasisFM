// BLE control channel for the phone app.
//
// Uses the Nordic UART Service (NUS) layout so it works out of the box with
// generic apps like "nRF Connect" or "Serial Bluetooth Terminal":
//   Service  6E400001-B5A3-F393-E0A9-E50E24DCCA9E
//   RX       6E400002-...  phone -> ESP32  (write / write without response)
//   TX       6E400003-...  ESP32 -> phone  (notify)
//
// Commands are text lines. One BLE write may hold one command, or several
// separated by '\n'. Replies are '\n'-terminated lines; a reply longer than
// the negotiated MTU is split across several notifications.
#pragma once

#include <stddef.h>

static constexpr size_t BLE_CMD_MAX_LEN = 128;

// Start the BLE GATT server and advertising. Call after the A2DP sink is
// started, because A2DP brings up the controller in dual (BTDM) mode.
bool bleControlBegin(const char *deviceName);

// Fetch the next received command line (non-blocking). Returns false if none.
bool bleControlNextCommand(char *out, size_t outLen);

// Send a line to the connected phone. A '\n' is appended. No-op if no phone is connected.
void bleControlSend(const char *line);

bool bleControlConnected();
