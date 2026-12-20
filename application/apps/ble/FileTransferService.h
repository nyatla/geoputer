#pragma once

#include "BleStack.h"
#include "FileTransferProtocol.h"

namespace geoputer::ble {

class FileTransferService final : public GattService, private NimBLECharacteristicCallbacks {
public:
    explicit FileTransferService(BleStack& stack) : stack_(stack) {}
    const char* uuid() const override { return "febb"; }
    bool install(NimBLEServer& server) override;
    void disconnected(uint16_t handle) override;

    uint32_t session();
    uint32_t connection(uint32_t session);
    bool receive(uint32_t session, file_transfer::Command& command);
    void grant(uint32_t session, uint8_t* destination, size_t capacity);
    size_t notifyLimit(uint32_t session, uint16_t* peer_mtu = nullptr);
    bool send(uint32_t session, const uint8_t* bytes, size_t size);
    void close(uint32_t session);
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    uint32_t receivedAtUs() const { return taken_at_us_; }
    uint16_t connectionInterval(uint32_t session);
#endif

private:
    void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) override;
    void onWrite(NimBLECharacteristic* attribute, NimBLEConnInfo& info) override;
    void reset(uint16_t subscriber);
    BleStack::State peer(uint32_t session);
    BleStack& stack_;
    NimBLEServer* server_ = nullptr;
    NimBLECharacteristic* transfer_ = nullptr;
    ShortLock lock_;
    file_transfer::Receiver receiver_;
    uint32_t session_ = 0;
    uint16_t subscriber_ = NoConnection;
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    uint32_t received_at_us_ = 0, taken_at_us_ = 0;
#endif
};

} // namespace geoputer::ble
