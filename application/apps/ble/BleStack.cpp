#include "BleStack.h"

#include <esp_system.h>
#include "../../utils/SyncClientBase.h"

namespace geoputer::ble {
namespace {
constexpr uint32_t AdvertisingRetryMs = 250;
}

bool BleStack::begin(const std::array<GattService*, 2>& services, int32_t idle_timeout_ms) {
    idle_timeout_ms_ = idle_timeout_ms;
    phase_ = Phase::Failed;
    services_ = services;
    if (!NimBLEDevice::init(DeviceName)) return false;
    NimBLEDevice::setSecurityAuth(false, true, true);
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
    return state_;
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
    const auto current = state();
    if (server_ && current.handle != NoConnection) server_->disconnect(current.handle);
}

void BleStack::onConnect(NimBLEServer*, NimBLEConnInfo& info) {
    const auto handle = info.getConnHandle();
    const uint32_t now = taskTimeMs();
    bool accepted = false;
    {
        ShortLock::Guard guard(lock_);
        accepted = state_.handle == NoConnection;
        if (accepted) state_ = {handle, false, NoPasskey, now};
    }
    if (!accepted || !NimBLEDevice::startSecurity(handle)) server_->disconnect(handle);
}

void BleStack::onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int) {
    const auto handle = info.getConnHandle();
    if (state().handle != handle) return;
    for (auto* service : services_) {
        if (service) service->disconnected(handle);
    }
    ShortLock::Guard guard(lock_);
    state_ = {};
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
        if (state_.handle != handle) return;
        state_.authenticated = authenticated;
        state_.passkey = NoPasskey;
        state_.activity_at = now;
    }
    if (!authenticated) server_->disconnect(handle);
}

} // namespace geoputer::ble
