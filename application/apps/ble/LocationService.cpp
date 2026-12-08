#include "LocationService.h"
#include "LocationPacket.h"

#include "../../utils/SyncClientBase.h"

namespace geoputer::ble {
namespace {
constexpr uint8_t LocationSupported = 1u << 2;
// Refresh the invalid-position status during a long wait for a fix.
constexpr uint32_t NoFixUpdateMs = 10'000;
}

bool LocationService::install(NimBLEServer& server) {
    auto* service = server.createService(uuid());
    if (!service) return false;
    auto* feature = service->createCharacteristic("2A6A", NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN, 4);
    location_ = service->createCharacteristic("2A67", NIMBLE_PROPERTY::NOTIFY, 10);
    if (!feature || !location_) return false;
    const uint8_t features[4]{LocationSupported, 0, 0, 0};
    feature->setValue(features, sizeof(features));
    feature->setCallbacks(this);
    location_->setCallbacks(this);
    return true;
}

void LocationService::onRead(NimBLECharacteristic*, NimBLEConnInfo& info) {
    stack_.activity(info.getConnHandle(), taskTimeMs());
}

void LocationService::onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) {
    const auto handle = info.getConnHandle();
    if (stack_.state().handle != handle) return;
    stack_.activity(handle, taskTimeMs());
    {
        ShortLock::Guard guard(lock_);
        subscriber_ = value & 1 ? handle : NoConnection;
        ++subscription_revision_;
    }
}

void LocationService::disconnected(uint16_t handle) {
    ShortLock::Guard guard(lock_);
    if (subscriber_ == handle) {
        subscriber_ = NoConnection;
        ++subscription_revision_;
    }
}

bool LocationService::subscribed() {
    ShortLock::Guard guard(lock_);
    return subscriber_ != NoConnection;
}

void LocationService::publish(const GpsSnapshot& gps, const BleStack::State& connection, uint32_t now) {
    if (!connection.authenticated) return;
    uint32_t subscription = 0;
    {
        ShortLock::Guard guard(lock_);
        if (subscriber_ != connection.handle) return;
        subscription = subscription_revision_;
    }
    const auto packet = encodeLocation(gps);
    const bool has_fix = packet.hasFix();
    const bool same_position = has_fix ? sent_sample_ == gps.sample_seq : now - sent_at_ < NoFixUpdateMs;
    if (sent_subscription_ == subscription && sent_fix_ == has_fix && same_position) return;
    if (!location_->notify(packet.bytes, packet.size, connection.handle)) return;
    sent_subscription_ = subscription;
    sent_sample_ = gps.sample_seq;
    sent_fix_ = has_fix;
    sent_at_ = now;
    stack_.activity(connection.handle, now);
}

} // namespace geoputer::ble
