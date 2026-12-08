#pragma once

#include "BleStack.h"
#include "../../task/gps/GpsTypes.h"

namespace geoputer::ble {
class LocationService final : public GattService, private NimBLECharacteristicCallbacks {
public:
    explicit LocationService(BleStack& stack) : stack_(stack) {}
    const char* uuid() const override { return "1819"; }
    bool install(NimBLEServer& server) override;
    void disconnected(uint16_t handle) override;
    void publish(const GpsSnapshot& gps, const BleStack::State& connection, uint32_t now);
    bool subscribed();

private:
    void onRead(NimBLECharacteristic*, NimBLEConnInfo& info) override;
    void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) override;

    BleStack& stack_;
    NimBLECharacteristic* location_ = nullptr;
    ShortLock lock_;
    uint16_t subscriber_ = NoConnection;
    uint32_t subscription_revision_ = 0;
    uint32_t sent_subscription_ = 0, sent_sample_ = 0, sent_at_ = 0;
    bool sent_fix_ = false;
};
} // namespace geoputer::ble
