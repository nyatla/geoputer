#pragma once

#include "BleLinkInfo.h"
#include "BleStack.h"
#include "../common/CommandTransport.h"

namespace geoputer::ble {

class NusService final : public GattService, public CommandTransport, private NimBLECharacteristicCallbacks {
public:
    explicit NusService(BleStack& stack) : stack_(stack) {}
    const char* uuid() const override { return "6e400001-b5a3-f393-e0a9-e50e24dcca9e"; }
    bool install(NimBLEServer& server) override;
    void disconnected(uint16_t handle) override;

    // An authenticated peer must subscribe before the command stream is available.
    Session session() override;
    BleLinkInfo linkInfo(Session session);
    uint16_t maxWriteSize(Session session) override;
    size_t read(Session session, uint8_t* bytes, size_t capacity) override;
    // Sends at most one ATT payload. The caller retains any unsent bytes.
    size_t write(Session session, const uint8_t* bytes, size_t size) override;
    void close(Session session) override;

private:
    void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo& info) override;
    void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) override;
    void resetStream(uint16_t subscriber);
    bool streamReady(const BleStack::State& connection, Session session) const;
    uint16_t transmitHandle(Session session);
    static uint16_t payloadForMtu(uint16_t mtu);

    static constexpr size_t RxCapacity = 4096;
    static constexpr uint16_t MaxAttributeBytes = 512;
    BleStack& stack_;
    NimBLEServer* server_ = nullptr;
    NimBLECharacteristic* tx_ = nullptr;
    ShortLock lock_;
    std::array<uint8_t, RxCapacity> rx_{};
    size_t rx_head_ = 0;
    size_t rx_size_ = 0;
    uint16_t subscriber_ = NoConnection;
    Session session_ = 0;
    bool failed_ = false;
};

} // namespace geoputer::ble
