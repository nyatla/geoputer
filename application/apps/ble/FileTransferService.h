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
    size_t notifyLimit(uint32_t session);
    bool send(uint32_t session, const uint8_t* bytes, size_t size);
    void close(uint32_t session);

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
};

} // namespace geoputer::ble
