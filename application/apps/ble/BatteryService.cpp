#include "BatteryService.h"

namespace geoputer::ble {

bool BatteryService::install(NimBLEServer& server) {
    auto* service = server.createService(uuid());
    if (!service) return false;
    level_ = service->createCharacteristic("2A19", NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY, 1);
    if (!level_) return false;
    level_->setValue(&percent_, sizeof(percent_));
    return true;
}

void BatteryService::publish(int percent) {
    if (percent < 0 || percent > 100 || percent == percent_) return;
    percent_ = static_cast<uint8_t>(percent);
    if (level_) {
        level_->setValue(&percent_, sizeof(percent_));
        // NimBLE dispatches the update using each client's CCCD, including bonded peers.
        level_->notify();
    }
}

} // namespace geoputer::ble
