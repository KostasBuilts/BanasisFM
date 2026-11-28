#include "ble_control.h"

#include <Arduino.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>

#include <atomic>

#include "text_utils.h"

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
LineBuffer<BLE_CMD_MAX_LEN> rxLines;  // only used from the BLE task

// Hand one command to loop(). Runs in the BLE task, so it must stay short.
void enqueue(const char *line) {
  Command cmd;
  strlcpy(cmd.text, line, sizeof(cmd.text));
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
    rxLines.clear();  // don't glue the last phone's half command onto the next one
    Serial.println("[BLE] Phone disconnected");
    s->startAdvertising();  // be discoverable again for the next connection
  }
};

class SecurityCallbacks : public BLESecurityCallbacks {
  void onAuthenticationComplete(esp_ble_auth_cmpl_t result) override {
    if (result.success) {
      Serial.println("[BLE] Phone paired");
      return;
    }
    // Frees the connection slot so a stranger can't keep the real app locked out.
    Serial.printf("[BLE] Pairing failed (reason 0x%x), disconnecting\n", result.fail_reason);
    server->disconnect(server->getConnId());
  }
};

class RxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *c) override {
    String value = c->getValue();
    rxLines.feed(value.c_str(), value.length(), enqueue);
  }
};

}  // namespace

bool bleControlBegin(const char *deviceName, uint32_t passkey) {
  commandQueue = xQueueCreate(8, sizeof(Command));
  if (!commandQueue) return false;

  if (!BLEDevice::init(deviceName)) {
    Serial.println("[BLE] Init failed");
    return false;
  }
  BLEDevice::setMTU(247);  // let the phone negotiate bigger packets

  // Passkey pairing: the board has no screen, so it acts as "display only" and
  // the phone asks the user to type the fixed passkey. Pairing starts as soon
  // as a phone connects; bonded phones reconnect without asking again.
  BLESecurity::setPassKey(true, passkey);
  BLESecurity::setCapability(ESP_IO_CAP_OUT);
  BLESecurity::setAuthenticationMode(true, true, true);  // bond, MITM protection, Secure Connections
  BLEDevice::setSecurityCallbacks(new SecurityCallbacks());

  server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());

  BLEService *service = server->createService(NUS_SERVICE_UUID);

  txChar = service->createCharacteristic(NUS_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  BLE2902 *cccd = new BLE2902();
  cccd->setAccessPermissions(ESP_GATT_PERM_READ_ENC_MITM | ESP_GATT_PERM_WRITE_ENC_MITM);
  txChar->addDescriptor(cccd);

  BLECharacteristic *rxChar = service->createCharacteristic(
      NUS_RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rxChar->setAccessPermissions(ESP_GATT_PERM_WRITE_ENC_MITM);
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
