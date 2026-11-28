// BanasisFM - ESP32 Bluetooth A2DP receiver -> PCM5102 I2S DAC
//            + BLE control channel for a phone app
//
// Wiring (PCM5102):
//   BCK  -> GPIO26
//   DIN  -> GPIO25
//   LCK  -> GPIO33
//   SCK  -> GND   (the PCM5102 generates its own master clock)
//   VIN  -> 3.3V/5V, GND -> GND
//   On most purple PCM5102 boards: FLT, DEMP, FMT -> GND and XSMT -> 3.3V (unmute)
//
// The ESP32 has one 2.4 GHz radio and one Bluetooth controller running in
// dual mode: Bluetooth Classic carries the A2DP audio, BLE carries commands.

#include <Arduino.h>
#include <atomic>

#include "AudioTools.h"
#include "BluetoothA2DPSink.h"
#include "ble_control.h"
#include "text_utils.h"

static constexpr const char *DEVICE_NAME = "BanasisFM";

// 6-digit code the phone asks for when pairing with the BLE control link.
// Change it before you use the speaker for real.
static constexpr uint32_t BLE_PASSKEY = 482913;

static constexpr int DAC_PIN_BCK = 26;
static constexpr int DAC_PIN_DIN = 25;
static constexpr int DAC_PIN_LCK = 33;

// Metadata often arrives just after the "audio started" event, so wait a
// moment before printing it.
static constexpr uint32_t METADATA_PRINT_DELAY_MS = 1000;

I2SStream i2s;
BluetoothA2DPSink a2dp_sink(i2s);

// ---------------------------------------------------------------------------
// Track metadata
// ---------------------------------------------------------------------------

// Written from the Bluetooth task, read from loop(), so guarded by a spinlock.
static constexpr size_t TAG_LEN = 128;
struct TrackInfo {
  char title[TAG_LEN] = "";
  char artist[TAG_LEN] = "";
  char album[TAG_LEN] = "";
};
static TrackInfo track;
static portMUX_TYPE trackLock = portMUX_INITIALIZER_UNLOCKED;

static std::atomic<bool> metadataPrintPending{false};
static std::atomic<uint32_t> metadataPrintAt{0};

static TrackInfo getTrack() {
  portENTER_CRITICAL(&trackLock);
  TrackInfo copy = track;
  portEXIT_CRITICAL(&trackLock);
  return copy;
}

static void clearMetadata() {
  portENTER_CRITICAL(&trackLock);
  track = TrackInfo{};
  portEXIT_CRITICAL(&trackLock);
}

static const char *orDash(const char *s) { return s[0] ? s : "-"; }

static void printMetadata() {
  TrackInfo t = getTrack();
  Serial.println("---- Now playing ----");
  Serial.printf("Name:   %s\n", orDash(t.title));
  Serial.printf("Album:  %s\n", orDash(t.album));
  Serial.printf("Artist: %s\n", orDash(t.artist));
}

// ---------------------------------------------------------------------------
// A2DP callbacks (run in the Bluetooth task)
// ---------------------------------------------------------------------------

static void onConnectionState(esp_a2d_connection_state_t state, void *) {
  Serial.printf("[BT] Connection: %s\n", a2dp_sink.to_str(state));
  if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) clearMetadata();
}

static void onAudioState(esp_a2d_audio_state_t state, void *) {
  Serial.printf("[BT] Audio: %s\n", a2dp_sink.to_str(state));
  if (state == ESP_A2D_AUDIO_STATE_STARTED) {
    metadataPrintAt = millis() + METADATA_PRINT_DELAY_MS;
    metadataPrintPending = true;
  }
}

static void onMetadata(uint8_t id, const uint8_t *text) {
  char *dst = nullptr;
  switch (id) {
    case ESP_AVRC_MD_ATTR_TITLE:  dst = track.title;  break;
    case ESP_AVRC_MD_ATTR_ARTIST: dst = track.artist; break;
    case ESP_AVRC_MD_ATTR_ALBUM:  dst = track.album;  break;
    default: return;
  }
  char tag[TAG_LEN];
  copyTag(tag, sizeof(tag), reinterpret_cast<const char *>(text));
  portENTER_CRITICAL(&trackLock);
  memcpy(dst, tag, TAG_LEN);
  portEXIT_CRITICAL(&trackLock);
}

// ---------------------------------------------------------------------------
// BLE commands (handled in loop(), not in the BLE task). Each ends with '\n'.
//
//   PING            -> PONG
//   STATUS          -> STATUS bt=<connected|disconnected> audio=<state> vol=<0-127>
//   NOW             -> TITLE <title>, ALBUM <album>, ARTIST <artist>  (three lines)
//   VOL <0-127>     -> OK VOL <n>      set the A2DP output volume
//   RGB <r> <g> <b> -> OK RGB r g b    placeholder for the future RGB lights
// ---------------------------------------------------------------------------

static void handleCommand(char *cmd) {
  Serial.printf("[BLE] Command: %s\n", cmd);

  char *args = strchr(cmd, ' ');
  if (args) *args++ = '\0';
  else args = cmd + strlen(cmd);

  char reply[TAG_LEN + 32];

  if (!strcasecmp(cmd, "PING")) {
    bleControlSend("PONG");

  } else if (!strcasecmp(cmd, "STATUS")) {
    snprintf(reply, sizeof(reply), "STATUS bt=%s audio=%s vol=%d",
             a2dp_sink.is_connected() ? "connected" : "disconnected",
             a2dp_sink.to_str(a2dp_sink.get_audio_state()), a2dp_sink.get_volume());
    bleControlSend(reply);

  } else if (!strcasecmp(cmd, "NOW")) {
    TrackInfo t = getTrack();
    snprintf(reply, sizeof(reply), "TITLE %s", t.title);
    bleControlSend(reply);
    snprintf(reply, sizeof(reply), "ALBUM %s", t.album);
    bleControlSend(reply);
    snprintf(reply, sizeof(reply), "ARTIST %s", t.artist);
    bleControlSend(reply);

  } else if (!strcasecmp(cmd, "VOL")) {
    int vol;
    if (sscanf(args, "%d", &vol) == 1 && vol >= 0 && vol <= 127) {
      a2dp_sink.set_volume(vol);
      snprintf(reply, sizeof(reply), "OK VOL %d", vol);
      bleControlSend(reply);
    } else {
      bleControlSend("ERR VOL expects 0-127");
    }

  } else if (!strcasecmp(cmd, "RGB")) {
    int r, g, b;
    if (sscanf(args, "%d %d %d", &r, &g, &b) == 3 && r >= 0 && r <= 255 && g >= 0 &&
        g <= 255 && b >= 0 && b <= 255) {
      // TODO: drive the RGB lights here.
      Serial.printf("[RGB] r=%d g=%d b=%d\n", r, g, b);
      snprintf(reply, sizeof(reply), "OK RGB %d %d %d", r, g, b);
      bleControlSend(reply);
    } else {
      bleControlSend("ERR RGB expects 3 values 0-255");
    }

  } else {
    snprintf(reply, sizeof(reply), "ERR unknown command: %s", cmd);
    bleControlSend(reply);
  }
}

// ---------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  Serial.println("\nBanasisFM Bluetooth receiver starting...");

  // I2S output to the PCM5102. Defaults are 44.1 kHz, 16-bit stereo; the A2DP
  // sink switches the sample rate automatically if the phone sends 48 kHz.
  auto cfg = i2s.defaultConfig(TX_MODE);
  cfg.pin_bck = DAC_PIN_BCK;
  cfg.pin_ws = DAC_PIN_LCK;
  cfg.pin_data = DAC_PIN_DIN;
  cfg.i2s_format = I2S_STD_FORMAT;  // Philips I2S, what the PCM5102 expects with FMT low
  i2s.begin(cfg);

  // Dual mode: without this the library starts Classic-only and frees the BLE memory.
  a2dp_sink.set_default_bt_mode(ESP_BT_MODE_BTDM);

  a2dp_sink.set_on_connection_state_changed(onConnectionState);
  a2dp_sink.set_on_audio_state_changed(onAudioState);
  a2dp_sink.set_avrc_metadata_attribute_mask(ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST |
                                             ESP_AVRC_MD_ATTR_ALBUM);
  a2dp_sink.set_avrc_metadata_callback(onMetadata);
  a2dp_sink.set_auto_reconnect(true);  // reconnect to the last paired phone on boot

  a2dp_sink.start(DEVICE_NAME);
  Serial.printf("[BT] Discoverable as \"%s\"\n", DEVICE_NAME);

  // BLE must start after A2DP so it reuses the already running dual-mode stack.
  bleControlBegin(DEVICE_NAME, BLE_PASSKEY);

  Serial.printf("[MEM] Free heap after Bluetooth start: %lu bytes\n", (unsigned long)ESP.getFreeHeap());
}

void loop() {
  if (metadataPrintPending && (int32_t)(millis() - metadataPrintAt) >= 0) {
    metadataPrintPending = false;
    printMetadata();
  }

  char cmd[BLE_CMD_MAX_LEN];
  while (bleControlNextCommand(cmd, sizeof(cmd))) {
    handleCommand(cmd);
  }

  delay(10);
}
