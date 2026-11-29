#pragma once
#include "app.h"

// BLE setup service. Protocol: newline-terminated JSON messages, chunked to fit the MTU.
#define BLE_SERVICE_UUID "5d0a0001-7a3e-4c1b-9f6e-2b8c4d1e0a01"
#define BLE_RX_UUID "5d0a0002-7a3e-4c1b-9f6e-2b8c4d1e0a01"  // client -> device (write)
#define BLE_TX_UUID "5d0a0003-7a3e-4c1b-9f6e-2b8c4d1e0a01"  // device -> client (notify)

void bleBegin(const String& name);
void bleAdvertise(bool on);
bool bleAdvertising();
bool bleConnected();
// Next complete message from the client, or empty string.
String blePoll();
void bleSend(JsonDocument& doc);
void bleLog(const String& msg);
