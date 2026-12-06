// Glue between the SigmaStudio export (dsp/) and the ESP32 I2C driver.
#pragma once
#include <stdint.h>

// const keeps the export arrays in flash.
typedef const uint8_t ADI_REG_TYPE;

// devAddress is SigmaStudio's 8-bit form (0x68); address is the ADAU1401 sub-address.
void sigmaWriteBlock(uint8_t devAddress, uint16_t address, uint16_t length, const uint8_t *data);

#define SIGMA_WRITE_REGISTER_BLOCK(devAddress, address, length, pData) \
  sigmaWriteBlock((devAddress), (address), (length), (pData))
