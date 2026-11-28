// Firmware updates: ArduinoOTA, the shared image check, and rollback validation after an update.
#pragma once

void otaBegin();    // starts ArduinoOTA, only once an admin password exists
void otaLoop();     // loop task: ArduinoOTA.handle() and the one-time validation at 30 s
// Call after Update.end() succeeded. False if the new image is not a BanasisFM image;
// the boot slot is then pointed back at the running one.
bool otaImageOk();
