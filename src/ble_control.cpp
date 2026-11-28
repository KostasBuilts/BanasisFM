#include "ble_control.h"

#include <Arduino.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>

#include <atomic>

#define NUS_SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define NUS_RX_UUID      "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define NUS_TX_UUID      "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

namespace {

struct Command {
  char text[BLE_CMD_MAX_LEN];
};

BLEServer *server = nullptr;
BLECharacteristic *txChar = nullptr;
QueueHandle_t commandQueue = nullptr;
std::atomic<bool> connected{false};

// Push one command into the queue for loop() to handle. Runs in the BLE task,
// so it must stay short; the actual work happens in the main loop.
void enqueue(const char *start, size_t len) {
  while (len && (start[len - 1] == ' ' || start[len - 1] == '\t')) len--;
  while (len && (*start == ' ' || *start == '\t')) { start++; len--; }
  if (!len) return;

  Command cmd;
  len = min(len, sizeof(cmd.text) - 1);
  memcpy(cmd.text, start, len);
  cmd.text[len] = '\0';
  if (xQueueSend(commandQueue, &cmd, 0) != pdTRUE) {
    Serial.println("[BLE] Command queue full, dropped command");
  }
}

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *) override {
    connected = true;
    Serial.println("[BLE] Phone connected");
  }

  void onDisconnect(BLEServer *s) override {
    connected = false;
    Serial.println("[BLE] Phone disconnected");
    s->startAdvertising();  // be discoverable again for the next connection
  }
};

class RxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String value = c->getValue();
    const char *p = value.c_str();
    size_t len = value.length();

    // Split on newlines; text after the last newline is a command too.
    size_t lineStart = 0;
    for (size_t i = 0; i < len; i++) {
      if (p[i] == '\n' || p[i] == '\r') {
        enqueue(p + lineStart, i - lineStart);
        lineStart = i + 1;
      }
    }
    enqueue(p + lineStart, len - lineStart);
  }
};

}  // namespace

bool bleControlBegin(const char *deviceName) {
  commandQueue = xQueueCreate(8, sizeof(Command));
  if (!commandQueue) return false;

  if (!BLEDevice::init(deviceName)) {
    Serial.println("[BLE] Init failed");
    return false;
  }
  BLEDevice::setMTU(247);  // let the phone negotiate bigger packets

  server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());

  BLEService *service = server->createService(NUS_SERVICE_UUID);

  txChar = service->createCharacteristic(NUS_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  txChar->addDescriptor(new BLE2902());

  BLECharacteristic *rxChar = service->createCharacteristic(
      NUS_RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rxChar->setCallbacks(new RxCallbacks());

  service->start();

  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(NUS_SERVICE_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();

  Serial.println("[BLE] Advertising control service");
  return true;
}

bool bleControlNextCommand(char *out, size_t outLen) {
  Command cmd;
  if (!commandQueue || xQueueReceive(commandQueue, &cmd, 0) != pdTRUE) return false;
  strlcpy(out, cmd.text, outLen);
  return true;
}

void bleControlSend(const char *line) {
  if (!connected || !txChar) return;

  String msg = String(line) + "\n";

  // A notification can carry at most MTU - 3 bytes.
  uint16_t mtu = server->getPeerMTU(server->getConnId());
  size_t chunk = (mtu > 3) ? mtu - 3 : 20;

  const uint8_t *data = reinterpret_cast<const uint8_t *>(msg.c_str());
  for (size_t off = 0; off < msg.length(); off += chunk) {
    txChar->setValue(const_cast<uint8_t *>(data + off), min(chunk, msg.length() - off));
    txChar->notify();
  }
}

bool bleControlConnected() {
  return connected;
}
