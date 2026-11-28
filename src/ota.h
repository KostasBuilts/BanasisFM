// Firmware updates: ArduinoOTA, GitHub Releases pull, the shared image check, rollback validation.
#pragma once

void otaBegin();    // starts ArduinoOTA, only once an admin password exists
void otaLoop();     // loop task: ArduinoOTA, the 30 s validation, and the GitHub pull
void otaCheckNow(); // loop task: pull from GitHub Releases on the next otaLoop()
// Call after Update.end() succeeded. False if the new image is not a BanasisFM image;
// the boot slot is then pointed back at the running one.
bool otaImageOk();
