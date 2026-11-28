#include "audio.h"

#include <Arduino.h>
#include <esp_bt_main.h>

#include "AudioTools.h"
#include "BluetoothA2DPSink.h"
#include "config.h"
#include "events.h"
#include "text_utils.h"

namespace {

// Built in audioBegin(): their constructors allocate, which panics during static init.
I2SStream *i2s = nullptr;
BluetoothA2DPSink *sink = nullptr;

// Written by the BT task, read by loop() and async_tcp: copy in/out under the lock.
AudioStatus st;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

template <typename F>
void update(F change) {
  portENTER_CRITICAL(&lock);
  change(st);
  portEXIT_CRITICAL(&lock);
  postEvent({EV_STATUS, nullptr, ""});
}

void onConnection(esp_a2d_connection_state_t s, void *) {
  Serial.printf("[BT] Connection: %s\n", audioConnStr(s));
  update([s](AudioStatus &a) {
    a.conn = s;
    if (s == ESP_A2D_CONNECTION_STATE_DISCONNECTED) a.title[0] = a.artist[0] = a.album[0] = '\0';
  });
}

void onAudioState(esp_a2d_audio_state_t s, void *) {
  Serial.printf("[BT] Audio: %s\n", audioStateStr(s));
  update([s](AudioStatus &a) { a.audio = s; });
}

void onMetadata(uint8_t id, const uint8_t *text) {
  char tag[TAG_LEN];
  copyTag(tag, sizeof(tag), reinterpret_cast<const char *>(text));
  update([id, &tag](AudioStatus &a) {
    char *dst = id == ESP_AVRC_MD_ATTR_TITLE    ? a.title
                : id == ESP_AVRC_MD_ATTR_ARTIST ? a.artist
                : id == ESP_AVRC_MD_ATTR_ALBUM  ? a.album
                                                : nullptr;
    if (dst) memcpy(dst, tag, TAG_LEN);
  });
}

void onVolume(int v) {  // phone changed the absolute volume
  Serial.printf("[BT] Volume: %d\n", v);
  update([v](AudioStatus &a) { a.vol = v; });
}

void onSampleRate(uint16_t rate) {
  Serial.printf("[BT] Sample rate: %u\n", rate);
  update([rate](AudioStatus &a) { a.rate = rate; });
}

}  // namespace

void audioBegin() {
  i2s = new I2SStream();
  sink = new BluetoothA2DPSink(*i2s);
  auto cfg = i2s->defaultConfig(TX_MODE);
  cfg.pin_bck = DAC_PIN_BCK;
  cfg.pin_ws = DAC_PIN_LCK;
  cfg.pin_data = DAC_PIN_DIN;
  cfg.i2s_format = I2S_STD_FORMAT;  // Philips I2S, what the PCM5102A expects with FMT low
  i2s->begin(cfg);

  sink->set_on_connection_state_changed(onConnection);
  sink->set_on_audio_state_changed(onAudioState);
  sink->set_avrc_metadata_attribute_mask(ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST |
                                        ESP_AVRC_MD_ATTR_ALBUM);
  sink->set_avrc_metadata_callback(onMetadata);
  sink->set_avrc_rn_volumechange(onVolume);
  sink->set_sample_rate_callback(onSampleRate);
  sink->set_auto_reconnect(true);
  sink->start(BT_NAME);  // default mode is ESP_BT_MODE_CLASSIC_BT
  update([](AudioStatus &a) { a.vol = sink->get_volume(); });
  Serial.printf("[BT] Discoverable as \"%s\"\n", BT_NAME);
}

bool audioReady() { return sink && esp_bluedroid_get_status() == ESP_BLUEDROID_STATUS_ENABLED; }

bool audioPlaying() {
  portENTER_CRITICAL(&lock);
  bool playing = st.audio == ESP_A2D_AUDIO_STATE_STARTED;
  portEXIT_CRITICAL(&lock);
  return playing;
}

void audioSetVolume(uint8_t vol) {
  if (vol > 127) vol = 127;
  sink->set_volume(vol);
  update([vol](AudioStatus &a) { a.vol = vol; });
}

void audioPause() { sink->pause(); }

void audioStatus(AudioStatus &out) {
  portENTER_CRITICAL(&lock);
  out = st;
  portEXIT_CRITICAL(&lock);
}

const char *audioConnStr(esp_a2d_connection_state_t s) {
  switch (s) {
    case ESP_A2D_CONNECTION_STATE_CONNECTED: return "connected";
    case ESP_A2D_CONNECTION_STATE_CONNECTING: return "connecting";
    case ESP_A2D_CONNECTION_STATE_DISCONNECTING: return "disconnecting";
    default: return "disconnected";
  }
}

const char *audioStateStr(esp_a2d_audio_state_t s) {
  // IDF 5.5: STOPPED and REMOTE_SUSPEND are aliases of SUSPEND (esp_a2dp_api.h:168).
  return s == ESP_A2D_AUDIO_STATE_STARTED ? "started" : "stopped";
}
