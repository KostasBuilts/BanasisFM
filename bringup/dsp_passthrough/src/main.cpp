// ADAU1401 pass-through bring-up: load the SigmaStudio export over I2C, verify
// program RAM, then stream a 440 Hz tone over I2S.
#include <Arduino.h>
#include <Wire.h>
#include <math.h>

#include "AudioTools.h"
#include "banasis_IC_1.h"

static constexpr int PIN_BCK = 26;
static constexpr int PIN_LRCK = 33;
static constexpr int PIN_DATA = 25;
static constexpr int PIN_MCLK = 0;
static constexpr int PIN_SDA = 27;
static constexpr int PIN_SCL = 14;
static constexpr int PIN_RESETB = 32;

static constexpr uint8_t DSP_ADDR = DEVICE_ADDR_IC_1 >> 1;  // 7-bit, 0x34
static constexpr size_t I2C_MAX = 126;  // data bytes per transfer (Wire buffer 128 - 2 address)
static constexpr int SAMPLE_RATE = 44100;

static I2SStream i2s;
static unsigned i2cErrors = 0;

// Bytes per sub-address: parameter RAM 4, program RAM 5, registers sent in one piece.
static size_t wordSize(uint16_t address) {
  if (address < PROGRAM_ADDR_IC_1) return 4;
  if (address < 0x0800) return 5;
  return 0;
}

void sigmaWriteBlock(uint8_t devAddress, uint16_t address, uint16_t length, const uint8_t *data) {
  const size_t word = wordSize(address);
  const size_t chunk = word ? (I2C_MAX / word) * word : I2C_MAX;
  if (!word && length > I2C_MAX) {
    Serial.printf("ERROR: register block at 0x%04X too long (%u)\n", address, length);
    i2cErrors++;
    return;
  }
  for (size_t done = 0; done < length;) {
    const size_t n = min(chunk, (size_t)length - done);
    const uint16_t sub = address + (word ? done / word : 0);
    Wire.beginTransmission((uint8_t)(devAddress >> 1));
    Wire.write(sub >> 8);
    Wire.write(sub & 0xFF);
    Wire.write(data + done, n);
    const uint8_t rc = Wire.endTransmission();
    if (rc != 0) {
      Serial.printf("ERROR: I2C write at 0x%04X failed, code %u\n", sub, rc);
      i2cErrors++;
      return;
    }
    done += n;
  }
}

static bool readBlock(uint16_t sub, uint8_t *out, size_t n) {
  Wire.beginTransmission(DSP_ADDR);
  Wire.write(sub >> 8);
  Wire.write(sub & 0xFF);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(DSP_ADDR, n) != n) return false;
  return Wire.readBytes(out, n) == n;
}

static void verifyProgram() {
  constexpr size_t chunk = (I2C_MAX / 5) * 5;
  uint8_t buf[chunk];
  size_t mismatches = 0, first = 0;
  for (size_t done = 0; done < PROGRAM_SIZE_IC_1; done += chunk) {
    const size_t n = min(chunk, (size_t)PROGRAM_SIZE_IC_1 - done);
    if (!readBlock(PROGRAM_ADDR_IC_1 + done / 5, buf, n)) {
      Serial.printf("Program RAM verify: READ FAILED at byte %u\n", (unsigned)done);
      return;
    }
    for (size_t i = 0; i < n; i++) {
      if (buf[i] != Program_Data_IC_1[done + i] && mismatches++ == 0) first = done + i;
    }
  }
  if (mismatches == 0) {
    Serial.printf("Program RAM verify: MATCH (%u bytes)\n", (unsigned)PROGRAM_SIZE_IC_1);
  } else {
    Serial.printf("Program RAM verify: MISMATCH, %u bytes differ, first at byte %u\n",
                  (unsigned)mismatches, (unsigned)first);
  }
}

static bool writeCore(uint16_t value) {
  const uint8_t b[2] = {(uint8_t)(value >> 8), (uint8_t)(value & 0xFF)};
  const unsigned before = i2cErrors;
  sigmaWriteBlock(DEVICE_ADDR_IC_1, REG_COREREGISTER_IC_1_ADDR, 2, b);
  return i2cErrors == before;
}

static void printCore() {
  uint8_t b[2];
  if (readBlock(REG_COREREGISTER_IC_1_ADDR, b, 2)) {
    Serial.printf("Core register 0x081C = 0x%02X%02X (export writes 0x001C)\n", b[0], b[1]);
  } else {
    Serial.println("Core register 0x081C: READ FAILED");
  }
}

static bool startI2S() {
  auto cfg = i2s.defaultConfig(TX_MODE);
  cfg.sample_rate = SAMPLE_RATE;
  cfg.channels = 2;
  cfg.bits_per_sample = 32;
  cfg.i2s_format = I2S_STD_FORMAT;
  cfg.is_master = true;
  cfg.pin_bck = PIN_BCK;
  cfg.pin_ws = PIN_LRCK;
  cfg.pin_data = PIN_DATA;
  cfg.pin_mck = PIN_MCLK;
  cfg.use_apll = true;
  cfg.mclk_multiple = 256;  // 11.2896 MHz
  return i2s.begin(cfg);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== ADAU1401 pass-through bring-up ===");
  Serial.printf("I2S BCK %d LRCK %d DATA %d MCLK %d | SDA %d SCL %d | RESETB %d\n",
                PIN_BCK, PIN_LRCK, PIN_DATA, PIN_MCLK, PIN_SDA, PIN_SCL, PIN_RESETB);

  pinMode(PIN_RESETB, OUTPUT);
  digitalWrite(PIN_RESETB, LOW);

  // MCLK must be running before the DSP leaves reset so its PLL can lock.
  const bool i2sOk = startI2S();
  Serial.printf("I2S start: %s\n", i2sOk ? "OK" : "FAILED");
  delay(50);
  digitalWrite(PIN_RESETB, HIGH);
  delay(100);

  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  Wire.beginTransmission(DSP_ADDR);
  const uint8_t rc = Wire.endTransmission();
  if (rc != 0) {
    Serial.printf("I2C probe 0x%02X: NO ACK (code %u). Download skipped.\n", DSP_ADDR, rc);
    return;
  }
  Serial.printf("I2C probe 0x%02X: ACK\n", DSP_ADDR);

  default_download_IC_1();
  Serial.printf("default_download_IC_1() finished, %u I2C write errors\n", i2cErrors);

  // Stop the core while reading program RAM back, then restore the export's value.
  if (writeCore(0x0018)) {
    delay(5);
    verifyProgram();
  }
  writeCore(REG_COREREGISTER_IC_1_VALUE);
  delay(5);
  printCore();
  Serial.printf("Streaming 440 Hz over I2S. Total I2C write errors: %u\n", i2cErrors);
}

void loop() {
  static int32_t frames[128 * 2];
  static float phase = 0.0f;
  for (int i = 0; i < 128; i++) {
    const int32_t s = (int32_t)(sinf(phase) * 0.25f * 2147483647.0f);  // -12 dBFS
    frames[2 * i] = frames[2 * i + 1] = s;
    phase += 2.0f * (float)M_PI * 440.0f / SAMPLE_RATE;
    if (phase >= 2.0f * (float)M_PI) phase -= 2.0f * (float)M_PI;
  }
  i2s.write((const uint8_t *)frames, sizeof(frames));

  static uint32_t last = 0;
  if (millis() - last >= 5000) {
    last = millis();
    Serial.printf("alive %lu s\n", (unsigned long)(last / 1000));
  }
}
