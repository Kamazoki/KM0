#include "ble_setup.h"
#include <NimBLEDevice.h>
#include <deque>

static NimBLEServer* server = nullptr;
static NimBLECharacteristic* tx = nullptr;
static volatile bool connected = false;
static volatile uint16_t connHandle = 0;
static bool advertising = false;
static std::string rxBuf;
static std::deque<String> inbox;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

class ServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, ble_gap_conn_desc* desc) override {
    connected = true;
    connHandle = desc->conn_handle;
    rxBuf.clear();
  }
  void onDisconnect(NimBLEServer* s) override {
    connected = false;
    if (advertising) NimBLEDevice::startAdvertising();
  }
};

class RxCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c) override {
    std::string v = c->getValue();
    rxBuf += v;
    if (rxBuf.size() > 4096) rxBuf.clear();  // garbage guard
    size_t nl;
    while ((nl = rxBuf.find('\n')) != std::string::npos) {
      String line = String(rxBuf.substr(0, nl).c_str());
      rxBuf.erase(0, nl + 1);
      if (!line.length()) continue;
      portENTER_CRITICAL(&mux);
      inbox.push_back(line);
      portEXIT_CRITICAL(&mux);
    }
  }
};

void bleBegin(const String& name) {
  NimBLEDevice::init(name.c_str());
  NimBLEDevice::setMTU(517);
  NimBLEDevice::setPower(ESP_PWR_LVL_P6);
  server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCB());
  NimBLEService* svc = server->createService(BLE_SERVICE_UUID);
  NimBLECharacteristic* rx = svc->createCharacteristic(BLE_RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR, 512);
  rx->setCallbacks(new RxCB());
  tx = svc->createCharacteristic(BLE_TX_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY, 512);
  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(BLE_SERVICE_UUID);
  adv->setScanResponse(true);
}

void bleAdvertise(bool on) {
  if (!server) return;
  advertising = on;
  if (on) NimBLEDevice::startAdvertising();
  else {
    NimBLEDevice::stopAdvertising();
    if (connected) server->disconnect(connHandle);
  }
}

bool bleAdvertising() { return advertising; }
bool bleConnected() { return connected; }

String blePoll() {
  String out;
  portENTER_CRITICAL(&mux);
  if (!inbox.empty()) {
    out = inbox.front();
    inbox.pop_front();
  }
  portEXIT_CRITICAL(&mux);
  return out;
}

void bleSend(JsonDocument& doc) {
  String s;
  serializeJson(doc, s);
  Serial.printf("[reply] %s\n", s.c_str());  // also visible over USB (commands can come from serial too)
  if (!connected || !tx) return;
  s += '\n';
  size_t chunk = server->getPeerMTU(connHandle);
  chunk = chunk > 23 ? chunk - 3 : 20;
  if (chunk > 180) chunk = 180;
  for (size_t i = 0; i < s.length(); i += chunk) {
    String part = s.substring(i, min(s.length(), i + chunk));
    tx->setValue((const uint8_t*)part.c_str(), part.length());
    tx->notify();
    delay(12);
  }
}

void bleLog(const String& msg) {
  JsonDocument d;
  d["type"] = "log";
  d["msg"] = msg;
  bleSend(d);
}
