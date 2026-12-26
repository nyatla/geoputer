#include "BleStack.h"

#include <atomic>
#include <esp_system.h>
#include "../../Config.h"
#include "../../utils/SyncClientBase.h"
#include "../../utils/CdcDiagnostic.h"

// NimBLE-Arduino 2.5.1 otherwise deletes the saved bond on repeat pairing.
extern "C" int __wrap_ble_gap_repeat_pairing_event(const struct ble_gap_repeat_pairing*) {
    return BLE_GAP_REPEAT_PAIRING_IGNORE;
}

extern "C" bool geoputer_ble_accept_pair_request(uint16_t handle) {
    return geoputer::ble::BleStack::pairingRequestAllowed(handle);
}

namespace geoputer::ble {
namespace {
constexpr uint32_t AdvertisingRetryMs = 250;
constexpr uint32_t PairingWindowMs = 60'000;
std::atomic<BleStack*> pairing_stack{nullptr};
constexpr uint32_t PhyDelayAfterAuthMs = 2500;
static_assert(MaxBonds == CONFIG_BT_NIMBLE_MAX_BONDS);
static_assert(CONFIG_BT_NIMBLE_NVS_PERSIST);

PeerId peerId(const NimBLEAddress& address) {
    return static_cast<uint64_t>(address) | (uint64_t(address.getType()) << 48);
}

class BondStorePolicy final : public NimBLEDeviceCallbacks {
    int onStoreStatus(struct ble_store_status_event*, void*) override {
        // Require local removal to free space rather than evicting a saved peer.
        return BLE_HS_ESTORE_CAP;
    }
};

BondStorePolicy bond_store_policy;
}

bool BleStack::begin(const Services& services, BlePhy phy, int32_t idle_timeout_ms) {
    phy_ = phy;
    idle_timeout_ms_ = idle_timeout_ms;
    phase_ = Phase::Failed;
    services_ = services;
    if (!NimBLEDevice::init(DeviceName)) return false;
    // Start the legacy advertisement and initial link on 1M in both modes.
    // A 2M-only default can prevent a Windows connection from reaching pairing.
    const int phy_status = ble_gap_set_prefered_default_le_phy(BLE_GAP_LE_PHY_1M_MASK, BLE_GAP_LE_PHY_1M_MASK);
    if (phy_status) writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[BLE] default PHY request failed: ");
        text.append(phy_status);
    });
    NimBLEDevice::setDeviceCallbacks(&bond_store_policy);
    NimBLEDevice::setSecurityAuth(true, true, true);
    NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
    server_ = NimBLEDevice::createServer();
    advertising_ = NimBLEDevice::getAdvertising();
    if (!server_ || !advertising_) return false;
    server_->setCallbacks(this, false);
    // Restart from the application loop after services have discarded the old connection.
    server_->advertiseOnDisconnect(false);
    NimBLEAdvertisementData advertisement;
    if (!advertisement.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP)) return false;
    for (auto* service : services_) {
        if (service && (!service->install(*server_) || !advertisement.addServiceUUID(NimBLEUUID(service->uuid()))))
            return false;
    }
    NimBLEAdvertisementData scan_response;
    if (!scan_response.setName(DeviceName)) return false;
    advertising_->enableScanResponse(true);
    if (!server_->start() || !advertising_->setAdvertisementData(advertisement) ||
        !advertising_->setScanResponseData(scan_response)) return false;
    pairing_stack.store(this);
    if (advertising_->start()) {
        phase_ = Phase::Advertising;
    } else {
        phase_ = Phase::ResumingAdvertising;
        advertise_retry_at_ = taskTimeMs() + AdvertisingRetryMs;
    }
    return true;
}

BleStack::State BleStack::state() {
    const auto now = taskTimeMs();
    ShortLock::Guard guard(lock_);
    auto result = state_;
    result.pairing_timed_out = pairing_timed_out_;
    if (pairingOpen(now)) result.pairing_seconds = (pairing_deadline_ - now + 999) / 1000;
    if (result.disconnecting) {
        result.authenticated = false;
        result.passkey = NoPasskey;
    }
    return result;
}

// Call with lock_ held.
bool BleStack::pairingOpen(uint32_t now) const {
    return pairing_deadline_ && static_cast<int32_t>(pairing_deadline_ - now) > 0;
}

bool BleStack::startPairing(uint32_t now) {
    if (phase_ != Phase::Advertising || NimBLEDevice::getNumBonds() >= static_cast<int>(MaxBonds)) return false;
    ShortLock::Guard guard(lock_);
    if (state_.handle != NoConnection || pairing_deadline_) return false;
    pairing_timed_out_ = false;
    pairing_deadline_ = now + PairingWindowMs;
    if (!pairing_deadline_) pairing_deadline_ = 1;
    return true;
}

bool BleStack::closePairing(uint32_t now, bool expired_only) {
    uint32_t connection = 0;
    {
        ShortLock::Guard guard(lock_);
        if (!pairing_deadline_ || (expired_only && pairingOpen(now))) return true;
        pairing_deadline_ = 0;
        pairing_timed_out_ = expired_only;
        if (state_.new_pairing) {
            connection = state_.generation;
            state_.passkey = NoPasskey;
        }
    }
    return !connection || disconnect(connection);
}

bool BleStack::cancelPairing() {
    return closePairing(taskTimeMs(), false);
}

bool BleStack::pairingRequestAllowed(uint16_t handle) {
    auto* stack = pairing_stack.load();
    if (!stack) return false;
    const auto now = taskTimeMs();
    ShortLock::Guard guard(stack->lock_);
    const auto& connection = stack->state_;
    return connection.handle == handle && connection.new_pairing && !connection.disconnecting &&
           stack->pairingOpen(now);
}

void BleStack::activity(uint16_t handle, uint32_t now) {
    if (idle_timeout_ms_ <= 0) return;
    ShortLock::Guard guard(lock_);
    if (state_.handle == handle) state_.activity_at = now;
}

void BleStack::poll(uint32_t now) {
    if (stopping_ || phase_ == Phase::Failed || !advertising_) return;
    closePairing(now, true);
    const auto current = state();
    if (current.handle != NoConnection) {
        phase_ = current.authenticated ? Phase::Connected : Phase::Pairing;
        if (current.new_pairing && !current.pairing_seconds) {
            disconnect(current.generation);
        } else if (idle_timeout_ms_ > 0 &&
            static_cast<int32_t>(now - current.activity_at) >= idle_timeout_ms_) {
            disconnect(current.generation);
        } else if (phy_ == BlePhy::TwoM && current.authenticated && !current.phy_requested) {
            requestPhy(current, now);
        }
        return;
    }
    if (advertising_->isAdvertising()) {
        phase_ = Phase::Advertising;
        return;
    }
    // Advertising stops before the host delivers onConnect. Give that event
    // time to reach us before requesting another connectable advertisement.
    if (phase_ != Phase::ResumingAdvertising) {
        phase_ = Phase::ResumingAdvertising;
        advertise_retry_at_ = now + AdvertisingRetryMs;
        return;
    }
    if (static_cast<int32_t>(now - advertise_retry_at_) < 0) return;
    if (advertising_->start()) phase_ = Phase::Advertising;
    else advertise_retry_at_ = now + AdvertisingRetryMs;
}

void BleStack::stop() {
    stopping_ = true;
    pairing_stack.store(nullptr);
    cancelPairing();
    if (advertising_) advertising_->stop();
    disconnect();
}

bool BleStack::disconnect(uint32_t generation) {
    uint16_t handle;
    {
        ShortLock::Guard guard(lock_);
        if (generation && state_.generation != generation) return true;
        generation = state_.generation;
        handle = state_.handle;
        if (handle == NoConnection || state_.disconnecting) return true;
        if (!server_) return false;
        state_.disconnecting = true;
    }
    if (server_->disconnect(handle)) return true;
    ShortLock::Guard guard(lock_);
    if (state_.generation != generation) return true;
    state_.disconnecting = false;
    return false;
}

BondList BleStack::bonds() const {
    BondList result{};
    if (!server_ || phase_ == Phase::Failed) return result;
    const auto count = NimBLEDevice::getNumBonds();
    for (int i = 0; i < count && i < static_cast<int>(result.size()); ++i)
        result[i] = peerId(NimBLEDevice::getBondedAddress(i));
    return result;
}

bool BleStack::forget(PeerId peer) {
    if (!peer || !server_ || phase_ == Phase::Failed) return false;
    const NimBLEAddress address(peer & 0xffffffffffffULL, peer >> 48);
    if (!NimBLEDevice::isBonded(address)) return true;
    // Removing a peer's IRK requires advertising to be idle. poll() restarts it.
    if (advertising_->isAdvertising() && !advertising_->stop()) return false;
    if (state().peer == peer && !disconnect()) return false;
    return NimBLEDevice::deleteBond(address);
}

void BleStack::onConnect(NimBLEServer*, NimBLEConnInfo& info) {
    const auto handle = info.getConnHandle();
    const uint32_t now = taskTimeMs();
    const bool registered = NimBLEDevice::isBonded(info.getIdAddress());
    bool accepted = false;
    bool request_security = false;
    uint32_t generation = 0;
    {
        ShortLock::Guard guard(lock_);
        accepted = state_.handle == NoConnection;
        if (accepted) {
            if (!++generation_) ++generation_;
            state_ = {handle, false, NoPasskey, now, peerId(info.getIdAddress())};
            generation = state_.generation = generation_;
            state_.new_pairing = !registered && pairingOpen(now);
            request_security = registered || state_.new_pairing;
        }
    }
    if (!accepted) {
        server_->disconnect(handle);
        return;
    }
    if (!request_security) {
        disconnect(generation);
        return;
    }
    // The central restores encryption with its saved key or starts pairing.
    int result = 0;
    if (!NimBLEDevice::startSecurity(handle, &result)) {
        {
            ShortLock::Guard guard(lock_);
            diagnostics_.security_error = result;
            diagnostics_.valid |= Diagnostics::Security;
        }
        disconnect(generation);
    }
}

void BleStack::onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) {
    const auto handle = info.getConnHandle();
    State current;
    {
        ShortLock::Guard guard(lock_);
        if (state_.handle != handle) return;
        current = state_;
        state_.disconnecting = true;
#if GEOPUTER_DIAGNOSTICS
        if (phy_ == BlePhy::TwoM) {
            diagnostics_.disconnect_reason = uint32_t(reason);
            diagnostics_.phy_requested = current.phy_requested;
            diagnostics_.valid |= Diagnostics::Disconnect;
        }
#else
        (void)reason;
#endif
    }
    // A canceled registration can race with NimBLE persisting its keys.
    if (current.new_pairing && NimBLEDevice::isBonded(info.getIdAddress()))
        NimBLEDevice::deleteBond(info.getIdAddress());
    for (auto* service : services_) {
        if (service) service->disconnected(handle);
    }
    ShortLock::Guard guard(lock_);
    state_ = {};
}

uint32_t BleStack::onPassKeyDisplay() {
    const auto passkey = esp_random() % 1'000'000;
    const auto now = taskTimeMs();
    ShortLock::Guard guard(lock_);
    if (state_.new_pairing && !state_.disconnecting && pairingOpen(now)) state_.passkey = passkey;
    return passkey;
}

void BleStack::onAuthenticationComplete(NimBLEConnInfo& info) {
    const auto handle = info.getConnHandle();
    const bool authenticated = info.isEncrypted() && info.isAuthenticated() && NimBLEDevice::isBonded(info.getIdAddress());
    bool allowed = false;
    uint32_t generation = 0;
    const uint32_t now = taskTimeMs();
    {
        ShortLock::Guard guard(lock_);
        if (state_.handle != handle || state_.disconnecting) return;
        generation = state_.generation;
        allowed = authenticated && (!state_.new_pairing || pairingOpen(now));
        if (allowed) {
            if (!state_.authenticated) state_.authenticated_at = now;
            pairing_deadline_ = 0;
            state_.new_pairing = false;
        }
        state_.authenticated = allowed;
        state_.peer = peerId(info.getIdAddress());
        state_.passkey = NoPasskey;
        state_.activity_at = now;
    }
    if (!allowed) disconnect(generation);
}

void BleStack::requestPhy(const State& connection, uint32_t now) {
    if (now - connection.authenticated_at < PhyDelayAfterAuthMs) return;
    {
        ShortLock::Guard guard(lock_);
        if (state_.handle != connection.handle || !state_.authenticated || state_.disconnecting ||
            state_.authenticated_at != connection.authenticated_at || state_.phy_requested) return;
        state_.phy_requested = true;
    }
    // Keep the PHY procedure out of the encryption callback and let early GATT I/O settle.
    const bool accepted = server_->updatePhy(connection.handle, BLE_GAP_LE_PHY_2M_MASK,
                                             BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_CODED_ANY);
    ShortLock::Guard guard(lock_);
    diagnostics_.phy_accepted = accepted;
    if (config::DetailedDiagnostics || !accepted) diagnostics_.valid |= Diagnostics::PhyRequest;
    else diagnostics_.valid &= ~Diagnostics::PhyRequest;
}

void BleStack::onPhyUpdate(NimBLEConnInfo&, uint8_t tx, uint8_t rx) {
#if GEOPUTER_DIAGNOSTICS
    if (phy_ == BlePhy::TwoM) {
        ShortLock::Guard guard(lock_);
        diagnostics_.tx_phy = tx;
        diagnostics_.rx_phy = rx;
        diagnostics_.valid |= Diagnostics::Phy;
    }
#else
    (void)tx;
    (void)rx;
#endif
}

void BleStack::serviceFileInterval(bool transferring, uint32_t now) {
    constexpr uint16_t FastInterval = 12; // 15 ms, in 1.25 ms units.
    constexpr uint32_t RestoreDelayMs = 750;
    const auto connection = state();
    if (!connection.authenticated || file_interval_.generation != connection.generation) {
        file_interval_ = {};
        file_interval_.generation = connection.generation;
    }
    if (!connection.authenticated) return;
    auto& file = file_interval_;
    if (transferring) file.last_transfer_at = now;
    if (connection.interval_pending) return;

    if (transferring) {
        // Let encryption and the optional PHY update finish their early exchanges.
        const auto settle_ms = phy_ == BlePhy::TwoM ? PhyDelayAfterAuthMs + 500 : 1000u;
        if ((file.original && !file.restoring) || now - connection.authenticated_at < settle_ms) return;
    } else if (!file.original || file.restoring || now - file.last_transfer_at < RestoreDelayMs) {
        return;
    }

    const auto peer = server_->getPeerInfoByHandle(connection.handle);
    const auto actual = peer.getConnInterval();
    if (!actual) return;
    const bool at_original = actual >= file.original &&
        peer.getConnLatency() == file.latency && peer.getConnTimeout() == file.timeout;
    if (transferring) {
        // A new transfer may start while an earlier restore is completing.
        file.restoring = false;
        if (file.original && !at_original) return;
        file.original = actual;
        file.latency = peer.getConnLatency();
        file.timeout = peer.getConnTimeout();
        if (actual > FastInterval)
            requestInterval(connection,{FastInterval, FastInterval, 0, file.timeout,
                                        BLE_GAP_INITIAL_CONN_MIN_CE_LEN, BLE_GAP_INITIAL_CONN_MAX_CE_LEN});
    } else if (at_original) {
        file.original = 0;
    } else {
        file.restoring = true;
        requestInterval(connection,{file.original, file.original, file.latency, file.timeout,
                                    BLE_GAP_INITIAL_CONN_MIN_CE_LEN, BLE_GAP_INITIAL_CONN_MAX_CE_LEN});
    }
}

void BleStack::requestInterval(const State& connection, const ble_gap_upd_params& params) {
    {
        ShortLock::Guard guard(lock_);
        if (state_.generation != connection.generation || !state_.authenticated ||
            state_.disconnecting || state_.interval_pending) return;
        state_.interval_pending = true;
    }
    const int result = ble_gap_update_params(connection.handle,&params);
    if (result) {
        ShortLock::Guard guard(lock_);
        if (state_.generation == connection.generation) state_.interval_pending = false;
    }
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    ShortLock::Guard guard(lock_);
    diagnostics_.interval_min = params.itvl_min;
    diagnostics_.interval_max = params.itvl_max;
    diagnostics_.interval_result = result;
    diagnostics_.valid |= Diagnostics::IntervalRequest;
#endif
}

void BleStack::onConnParamsUpdate(NimBLEConnInfo& info) {
    ShortLock::Guard guard(lock_);
    if (state_.handle != info.getConnHandle()) return;
    state_.interval_pending = false;
#ifdef GEOPUTER_FILE_TRANSFER_TIMING
    diagnostics_.interval = info.getConnInterval();
    diagnostics_.latency = info.getConnLatency();
    diagnostics_.timeout = info.getConnTimeout();
    diagnostics_.valid |= Diagnostics::Interval;
#endif
}

BleStack::Diagnostics BleStack::diagnostics() {
    ShortLock::Guard guard(lock_);
    return diagnostics_;
}

} // namespace geoputer::ble
