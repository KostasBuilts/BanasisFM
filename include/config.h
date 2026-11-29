// Pins, names and timing in one place.
#pragma once

#include <stdint.h>

// PCM5102A (SCK -> GND, the DAC makes its own master clock; FMT low = Philips I2S).
static constexpr int DAC_PIN_BCK = 26;
static constexpr int DAC_PIN_DIN = 25;
static constexpr int DAC_PIN_LCK = 33;

static constexpr const char *BT_NAME = "BanasisFM";
static constexpr const char *AP_SSID = "BanasisFM";
// Public on purpose: the same on every radio, so a new owner can join and set the admin password.
static constexpr const char *AP_PASS = "banasisfm";
static constexpr const char *MDNS_HOST = "radio";  // radio.local

static constexpr uint32_t STA_CONNECT_TIMEOUT_MS = 15000;
static constexpr uint32_t STA_LOST_TO_AP_MS = 60000;
static constexpr uint32_t AP_RESCAN_MS = 120000;
static constexpr uint32_t ROLLBACK_CHECK_MS = 30000;
static constexpr uint32_t ROLLBACK_MIN_HEAP = 40 * 1024;
static constexpr uint32_t OTA_PULL_PERIOD_MS = 24UL * 3600 * 1000;
static constexpr uint32_t OTA_PULL_RETRY_MS = 3600UL * 1000;
static constexpr uint32_t OTA_PULL_MIN_HEAP = 45 * 1024;  // estimated TLS handshake peak; see TESTING.md

static constexpr const char *GH_RELEASE_URL =
    "https://github.com/KostasBuilts/BanasisFM/releases/latest/download/";
