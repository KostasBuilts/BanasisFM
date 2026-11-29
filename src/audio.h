// Bluetooth Classic A2DP sink -> PCM5102A over I2S, with AVRCP volume and metadata.
#pragma once

#include <esp_a2dp_api.h>
#include <stdint.h>

static constexpr size_t TAG_LEN = 128;

struct AudioStatus {
  esp_a2d_connection_state_t conn = ESP_A2D_CONNECTION_STATE_DISCONNECTED;
  esp_a2d_audio_state_t audio = ESP_A2D_AUDIO_STATE_SUSPEND;  // STOPPED is a deprecated alias
  uint8_t vol = 0;  // 0-127 (AVRCP absolute volume)
  uint16_t rate = 44100;
  char title[TAG_LEN] = "";
  char artist[TAG_LEN] = "";
  char album[TAG_LEN] = "";
};

void audioBegin();
bool audioReady();  // Bluedroid enabled and the sink started
bool audioPlaying();
void audioSetVolume(uint8_t vol);  // also tells the phone (absolute volume)
void audioPause();  // AVRCP pause to the phone; non-blocking
void audioStatus(AudioStatus &out);
const char *audioConnStr(esp_a2d_connection_state_t s);
const char *audioStateStr(esp_a2d_audio_state_t s);
