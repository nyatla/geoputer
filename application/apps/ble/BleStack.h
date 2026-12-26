#pragma once

#include <NimBLEDevice.h>
#include <array>
#include "../../utils/ShortLock.h"
#include "../../BootMode.h"
#include "../../Config.h"

namespace geoputer::ble {

inline constexpr char DeviceName[] = "Geoputer";
inline constexpr uint16_t NoConnection = BLE_HS_CONN_HANDLE_NONE;
inline constexpr uint32_t NoPasskey = UINT32_MAX;
inline constexpr unsigned MaxBonds = 3;
using PeerId = uint64_t;
using BondList = std::array<PeerId, MaxBonds>;

class GattService {
public:
    virtual ~GattService() = default;
    virtual const char* uuid() const = 0;
    virtual bool install(NimBLEServer& server) = 0;
    virtual void disconnected(uint16_t handle) = 0;
};

class BleStack final : private NimBLEServerCallbacks {
public:
    using Services = std::array<GattService*, 4>;
    enum class Phase : uint8_t { Starting, Advertising, Pairing, Connected, Failed, ResumingAdvertising };
    struct State {
        uint16_t handle = NoConnection;
        bool authenticated = false;
        uint32_t passkey = NoPasskey;
        uint32_t activity_at = 0;
        PeerId peer = 0;
        bool disconnecting = false;
        bool phy_requested = false;
        bool interval_pending = false;
        uint32_t authenticated_at = 0;
        uint32_t generation = 0;
        uint8_t pairing_seconds = 0;
        bool new_pairing = false;
        bool pairing_timed_out = false;
    };

    bool begin(const Services& services, BlePhy phy, int32_t idle_timeout_ms = 0);
    struct Diagnostics {
        enum Flag : uint8_t { Security = 1, PhyRequest = 2, Disconnect = 4, Phy = 8, Interval = 16, IntervalRequest = 32 };
        int32_t security_error = 0;
#if GEOPUTER_DIAGNOSTICS
        uint32_t disconnect_reason = 0;
        uint8_t tx_phy = 0, rx_phy = 0;
        bool phy_requested = false;
#endif
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
        int32_t interval_result = 0;
        uint16_t interval = 0, latency = 0, timeout = 0;
        uint16_t interval_min = 0, interval_max = 0;
#endif
        uint8_t valid = 0;
        bool phy_accepted = false;
    };
    Diagnostics diagnostics();
    void poll(uint32_t now);
    void stop();
    bool disconnect(uint32_t generation = 0);
    bool startPairing(uint32_t now);
    bool cancelPairing();
    static bool pairingRequestAllowed(uint16_t handle);
    bool forget(PeerId peer);
    BondList bonds() const;
    State state();
    Phase phase() const { return phase_; }
    void activity(uint16_t handle, uint32_t now);
    void serviceFileInterval(bool transferring, uint32_t now);

private:
    void onConnect(NimBLEServer*, NimBLEConnInfo& info) override;
    void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) override;
    uint32_t onPassKeyDisplay() override;
    void onAuthenticationComplete(NimBLEConnInfo& info) override;
    void onPhyUpdate(NimBLEConnInfo& info, uint8_t tx, uint8_t rx) override;
    void requestPhy(const State& connection, uint32_t now);
    void onConnParamsUpdate(NimBLEConnInfo& info) override;
    void requestInterval(const State& connection, const ble_gap_upd_params& params);
    bool pairingOpen(uint32_t now) const;
    bool closePairing(uint32_t now, bool expired_only);

    struct FileInterval {
        uint32_t generation = 0, last_transfer_at = 0;
        uint16_t original = 0, latency = 0, timeout = 0;
        bool restoring = false;
    } file_interval_;

    Diagnostics diagnostics_;
    Services services_{};
    NimBLEServer* server_ = nullptr;
    NimBLEAdvertising* advertising_ = nullptr;
    ShortLock lock_;
    State state_{};
    uint32_t generation_ = 0;
    uint32_t advertise_retry_at_ = 0;
    uint32_t pairing_deadline_ = 0;
    int32_t idle_timeout_ms_ = 0;
    Phase phase_ = Phase::Starting;
    bool stopping_ = false;
    bool pairing_timed_out_ = false;
    BlePhy phy_ = BlePhy::OneM;
};

} // namespace geoputer::ble
