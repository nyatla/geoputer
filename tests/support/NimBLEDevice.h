#pragma once

#include <cstdint>

// Type-only adapter for host tests that inspect ApplicationMemory without BLE hardware.
inline constexpr uint16_t BLE_HS_CONN_HANDLE_NONE = 0xffff;
struct ble_gap_upd_params;
class NimBLEServer;
class NimBLEAdvertising;
class NimBLEConnInfo;
class NimBLECharacteristic;
class NimBLEServerCallbacks {
public:
    virtual ~NimBLEServerCallbacks() = default;
    virtual void onConnect(NimBLEServer*, NimBLEConnInfo&) {}
    virtual void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) {}
    virtual uint32_t onPassKeyDisplay() { return 0; }
    virtual void onAuthenticationComplete(NimBLEConnInfo&) {}
    virtual void onPhyUpdate(NimBLEConnInfo&, uint8_t, uint8_t) {}
    virtual void onConnParamsUpdate(NimBLEConnInfo&) {}
};
class NimBLECharacteristicCallbacks {
public:
    virtual ~NimBLECharacteristicCallbacks() = default;
    virtual void onRead(NimBLECharacteristic*, NimBLEConnInfo&) {}
    virtual void onWrite(NimBLECharacteristic*, NimBLEConnInfo&) {}
    virtual void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo&, uint16_t) {}
};
