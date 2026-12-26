#pragma once

#include "../NimBLEDevice.h"
#include <algorithm>
#include <cassert>
#include <string>
#include <string_view>

namespace NIMBLE_PROPERTY {
inline constexpr unsigned WRITE = 1, WRITE_NR = 2, WRITE_ENC = 4, WRITE_AUTHEN = 8, NOTIFY = 16;
}

class NimBLEConnInfo {
public:
    explicit NimBLEConnInfo(uint16_t handle) : handle_(handle) {}
    uint16_t getConnHandle() const { return handle_; }
    uint16_t getConnInterval() const { return 24; }
    uint16_t getConnLatency() const { return 0; }
    uint16_t getConnTimeout() const { return 400; }
    uint16_t getMTU() const { return 23; }

private:
    uint16_t handle_;
};

class NimBLECharacteristic {
public:
    void setCallbacks(NimBLECharacteristicCallbacks* callbacks) { callbacks_ = callbacks; }
    void subscribe(NimBLEConnInfo& peer, uint16_t flags) { callbacks_->onSubscribe(this,peer,flags); }
    void receive(NimBLEConnInfo& peer, std::string_view bytes) {
        value_ = bytes;
        callbacks_->onWrite(this,peer);
        value_ = {};
    }
    template<class Copy>
    bool copyValueTo(Copy copy) const {
        return copy(reinterpret_cast<const uint8_t*>(value_.data()),value_.size());
    }
    bool notify(const uint8_t* bytes, size_t size, uint16_t handle) {
        if (stalled) return false;
        notified_handle = handle;
        largest_notification = std::max(largest_notification,size);
        output.append(reinterpret_cast<const char*>(bytes),size);
        return true;
    }

    unsigned properties = 0;
    bool stalled = false;
    uint16_t notified_handle = BLE_HS_CONN_HANDLE_NONE;
    size_t largest_notification = 0;
    std::string output;

private:
    NimBLECharacteristicCallbacks* callbacks_ = nullptr;
    std::string_view value_;
};

class NimBLEService {
public:
    NimBLECharacteristic* createCharacteristic(const char* uuid, unsigned properties, unsigned) {
        const std::string_view id(uuid);
        assert(id == "6e400002-b5a3-f393-e0a9-e50e24dcca9e" || id == "6e400003-b5a3-f393-e0a9-e50e24dcca9e");
        auto& characteristic = id[7] == '2' ? rx : tx;
        characteristic.properties = properties;
        return &characteristic;
    }
    NimBLECharacteristic rx, tx;
};

class NimBLEServer {
public:
    NimBLEService* createService(const char* uuid) {
        assert(std::string_view(uuid) == "6e400001-b5a3-f393-e0a9-e50e24dcca9e");
        return &nus;
    }
    NimBLEConnInfo getPeerInfoByHandle(uint16_t handle) const { return NimBLEConnInfo(handle); }
    uint16_t getPeerMTU(uint16_t handle) const { return getPeerInfoByHandle(handle).getMTU(); }
    bool getPhy(uint16_t, uint8_t*, uint8_t*) const { return false; }
    void disconnect(uint16_t handle) { disconnected_handle = handle; }

    NimBLEService nus;
    uint16_t disconnected_handle = BLE_HS_CONN_HANDLE_NONE;
};
