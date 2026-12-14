#pragma once

#include "BleStack.h"

namespace geoputer::ble {

class BatteryService final : public GattService {
public:
    const char* uuid() const override { return "180F"; }
    bool install(NimBLEServer& server) override;
    void disconnected(uint16_t) override {}
    void publish(int percent);

private:
    NimBLECharacteristic* level_ = nullptr;
    uint8_t percent_ = 0;
};

} // namespace geoputer::ble
