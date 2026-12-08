#pragma once

#include <NimBLEDevice.h>
#include <array>
#include "../../utils/ShortLock.h"

namespace geoputer::ble {

inline constexpr char DeviceName[] = "Geoputer";
inline constexpr uint16_t NoConnection = BLE_HS_CONN_HANDLE_NONE;
inline constexpr uint32_t NoPasskey = UINT32_MAX;

class GattService {
public:
    virtual ~GattService() = default;
    virtual const char* uuid() const = 0;
    virtual bool install(NimBLEServer& server) = 0;
    virtual void disconnected(uint16_t handle) = 0;
};

class BleStack final : private NimBLEServerCallbacks {
public:
    enum class Phase : uint8_t { Starting, Advertising, Pairing, Connected, Failed, ResumingAdvertising };
    struct State {
        uint16_t handle = NoConnection;
        bool authenticated = false;
        uint32_t passkey = NoPasskey;
        uint32_t activity_at = 0;
    };

    bool begin(const std::array<GattService*, 2>& services, int32_t idle_timeout_ms = 0);
    void poll(uint32_t now);
    void stop();
    State state();
    Phase phase() const { return phase_; }
    void activity(uint16_t handle, uint32_t now);

private:
    void onConnect(NimBLEServer*, NimBLEConnInfo& info) override;
    void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) override;
    uint32_t onPassKeyDisplay() override;
    void onAuthenticationComplete(NimBLEConnInfo& info) override;

    std::array<GattService*, 2> services_{};
    NimBLEServer* server_ = nullptr;
    NimBLEAdvertising* advertising_ = nullptr;
    ShortLock lock_;
    State state_{};
    uint32_t advertise_retry_at_ = 0;
    int32_t idle_timeout_ms_ = 0;
    Phase phase_ = Phase::Starting;
    bool stopping_ = false;
};

} // namespace geoputer::ble
