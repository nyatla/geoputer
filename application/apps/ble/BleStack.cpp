#include "BleStack.h"

#include <esp_system.h>
#include "../../Config.h"
#include "../../utils/SyncClientBase.h"
#include "../../utils/Console.h"

// NimBLE-Arduino 2.5.1 otherwise deletes the saved bond on repeat pairing.
extern "C" int __wrap_ble_gap_repeat_pairing_event(const struct ble_gap_repeat_pairing*) {
    return BLE_GAP_REPEAT_PAIRING_IGNORE;
}

namespace geoputer::ble {
namespace {
constexpr uint32_t AdvertisingRetryMs = 250;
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
    if (phy_status) Console.printf("[BLE] default PHY request failed: %d\n", phy_status);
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
    if (advertising_->start()) {
        phase_ = Phase::Advertising;
    } else {
        phase_ = Phase::ResumingAdvertising;
        advertise_retry_at_ = taskTimeMs() + AdvertisingRetryMs;
    }
    return true;
}

BleStack::State BleStack::state() {
    ShortLock::Guard guard(lock_);
    auto result = state_;
    if (result.disconnecting) result.authenticated = false;
    return result;
}

void BleStack::activity(uint16_t handle, uint32_t now) {
    if (idle_timeout_ms_ <= 0) return;
    ShortLock::Guard guard(lock_);
    if (state_.handle == handle) state_.activity_at = now;
}

void BleStack::poll(uint32_t now) {
    if (stopping_ || phase_ == Phase::Failed || !advertising_) return;
    const auto current = state();
    if (current.handle != NoConnection) {
        phase_ = current.authenticated ? Phase::Connected : Phase::Pairing;
        if (idle_timeout_ms_ > 0 &&
            static_cast<int32_t>(now - current.activity_at) >= idle_timeout_ms_) {
            server_->disconnect(current.handle);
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
    if (advertising_) advertising_->stop();
    disconnect();
}

bool BleStack::disconnect() {
    uint16_t handle;
    {
        ShortLock::Guard guard(lock_);
        handle = state_.handle;
        if (handle == NoConnection || state_.disconnecting) return true;
        if (!server_) return false;
        state_.disconnecting = true;
    }
    if (server_->disconnect(handle)) return true;
    ShortLock::Guard guard(lock_);
    if (state_.handle != handle) return true;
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
    bool accepted = false;
    {
        ShortLock::Guard guard(lock_);
        accepted = state_.handle == NoConnection;
        if (accepted) {
            if (!++generation_) ++generation_;
            state_ = {handle, false, NoPasskey, now, peerId(info.getIdAddress())};
            state_.generation = generation_;
        }
    }
    // A protected GATT operation lets the client initiate pairing with its own PIN prompt.
    if (!accepted) server_->disconnect(handle);
}

void BleStack::onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int reason) {
    const auto handle = info.getConnHandle();
    const auto current = state();
    if (current.handle != handle) return;
    if (config::DetailedDiagnostics && phy_ == BlePhy::TwoM)
        Console.printf("[BLE] disconnect reason=0x%x phy_requested=%u\n",reason,current.phy_requested);
    {
        ShortLock::Guard guard(lock_);
        state_ = {};
    }
    for (auto* service : services_) {
        if (service) service->disconnected(handle);
    }
}

uint32_t BleStack::onPassKeyDisplay() {
    const auto passkey = esp_random() % 1'000'000;
    ShortLock::Guard guard(lock_);
    state_.passkey = passkey;
    return passkey;
}

void BleStack::onAuthenticationComplete(NimBLEConnInfo& info) {
    const auto handle = info.getConnHandle();
    const bool authenticated = info.isEncrypted() && info.isAuthenticated();
    const uint32_t now = taskTimeMs();
    {
        ShortLock::Guard guard(lock_);
        if (state_.handle != handle || state_.disconnecting) return;
        if (authenticated && !state_.authenticated) state_.authenticated_at = now;
        state_.authenticated = authenticated;
        state_.peer = peerId(info.getIdAddress());
        state_.passkey = NoPasskey;
        state_.activity_at = now;
    }
    if (!authenticated) server_->disconnect(handle);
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
    if (config::DetailedDiagnostics || !accepted)
        Console.printf("[BLE] PHY request tx=2 rx=2 accepted=%u\n",accepted);
}

void BleStack::onPhyUpdate(NimBLEConnInfo&, uint8_t tx, uint8_t rx) {
    if (config::DetailedDiagnostics && phy_ == BlePhy::TwoM)
        Console.printf("[BLE] PHY tx=%u rx=%u\n",tx,rx);
}

} // namespace geoputer::ble
