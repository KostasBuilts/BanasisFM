// BLE control channel for the phone app.
//
// Uses the Nordic UART Service (NUS) layout so it works with generic apps like
// "Serial Bluetooth Terminal" or "nRF Connect":
//   Service  6E400001-B5A3-F393-E0A9-E50E24DCCA9E
//   RX       6E400002-...  phone -> ESP32  (write / write without response)
//   TX       6E400003-...  ESP32 -> phone  (notify)
//
// Security: the phone must pair with a 6-digit passkey (asked once, then the
// phone is remembered). A phone that fails or skips pairing is disconnected.
//
// Commands are text lines and MUST end with '\n'. A command may be split across
// several writes, or several commands sent in one write. Replies are
// '\n'-terminated lines; a reply longer than the MTU is split across several
// notifications, so the app must join bytes until '\n' before decoding UTF-8.
#pragma once

#include <stddef.h>
#include <stdint.h>

static constexpr size_t BLE_CMD_MAX_LEN = 128;

// Start the BLE GATT server and advertising. Call after the A2DP sink is
// started, because A2DP brings up the controller in dual (BTDM) mode.
bool bleControlBegin(const char *deviceName, uint32_t passkey);

// Fetch the next received command line (non-blocking). Returns false if none.
bool bleControlNextCommand(char *out, size_t outLen);

// Send a line to the connected phone. A '\n' is appended. No-op if no phone is connected.
void bleControlSend(const char *line);
