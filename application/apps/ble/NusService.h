#pragma once

#include "BleStack.h"
#include <cstddef>

namespace geoputer::ble {

class NusService final : public GattService, private NimBLECharacteristicCallbacks {
public:
    explicit NusService(BleStack& stack) : stack_(stack) {}
    const char* uuid() const override { return "6e400001-b5a3-f393-e0a9-e50e24dcca9e"; }
    bool install(NimBLEServer& server) override;
    void disconnected(uint16_t handle) override;

    // The application owns the byte-stream consumer. A zero session means the
    // peer is unauthenticated, unsubscribed, or the stream has failed.
    using Session = uint32_t;
    struct LinkInfo {
        uint16_t mtu = 0;
        uint16_t interval = 0; // 1.25 ms per unit
        uint16_t latency = 0;
        uint16_t timeout = 0; // 10 ms per unit
        uint16_t notify_payload = 0;
        uint8_t tx_phy = 0, rx_phy = 0;
    };

    Session session();
    LinkInfo linkInfo(Session session);
    uint16_t notifyPayload(Session session);
    size_t read(Session session, uint8_t* bytes, size_t capacity);
    // Sends at most one ATT payload. The caller retains any unsent bytes.
    size_t write(Session session, const uint8_t* bytes, size_t size);
    void close(Session session);

private:
    void onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo& info) override;
    void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) override;
    void resetStream(uint16_t subscriber);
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
