#include "NusService.h"

#include "../../utils/SyncClientBase.h"
#include <algorithm>
#include <cstring>

namespace geoputer::ble {

bool NusService::install(NimBLEServer& server) {
    auto* service = server.createService(uuid());
    if (!service) return false;
    auto* rx = service->createCharacteristic("6e400002-b5a3-f393-e0a9-e50e24dcca9e",
        NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR |
        NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN, MaxAttributeBytes);
    tx_ = service->createCharacteristic("6e400003-b5a3-f393-e0a9-e50e24dcca9e",
        NIMBLE_PROPERTY::NOTIFY, MaxAttributeBytes);
    if (!rx || !tx_) return false;
    server_ = &server;
    rx->setCallbacks(this);
    tx_->setCallbacks(this);
    return true;
}

// Called with lock_ held.
void NusService::resetStream(uint16_t subscriber) {
    subscriber_ = subscriber;
    rx_head_ = rx_size_ = 0;
    if (++session_ == 0) ++session_;
}

void NusService::onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) {
    const auto handle = info.getConnHandle();
    const auto connection = stack_.state();
    if (connection.handle != handle) return;
    const auto subscriber = (value & 1) ? handle : NoConnection;
    {
        ShortLock::Guard guard(lock_);
        if (subscriber_ != subscriber) resetStream(subscriber);
    }
    if (connection.authenticated) stack_.activity(handle, taskTimeMs());
}

void NusService::disconnected(uint16_t) {
    ShortLock::Guard guard(lock_);
    resetStream(NoConnection);
    failed_ = false;
}

void NusService::onWrite(NimBLECharacteristic* characteristic, NimBLEConnInfo& info) {
    const auto handle = info.getConnHandle();
    const auto connection = stack_.state();
    if (connection.handle != handle || !connection.authenticated) return;
    size_t received = 0;
    bool accepted;
    {
        ShortLock::Guard guard(lock_);
        if (subscriber_ != handle || failed_) return;
        accepted = characteristic->copyValueTo([&](const uint8_t* data, size_t size) {
            if (!size) return true;
            if (size > RxCapacity - rx_size_) return false;
            const auto tail = (rx_head_ + rx_size_) % RxCapacity;
            const auto first = std::min(size, RxCapacity - tail);
            std::memcpy(rx_.data() + tail, data, first);
            std::memcpy(rx_.data(), data + first, size - first);
            rx_size_ += size;
            received = size;
            return true;
        });
        if (!accepted) {
            // Losing even one fragment invalidates the whole byte stream.
            resetStream(NoConnection);
            failed_ = true;
        }
    }
    if (!accepted) server_->disconnect(handle);
    else if (received) stack_.activity(handle, taskTimeMs());
}

void NusService::close(Session session) {
    const auto connection = stack_.state();
    {
        ShortLock::Guard guard(lock_);
        if (!session || session != session_ || failed_ || subscriber_ != connection.handle ||
            subscriber_ == NoConnection) return;
        resetStream(NoConnection);
        failed_ = true;
    }
    server_->disconnect(connection.handle);
}

// Called with lock_ held.
bool NusService::streamReady(const BleStack::State& connection, Session session) const {
    return session && session == session_ && connection.authenticated && subscriber_ != NoConnection &&
           subscriber_ == connection.handle && !failed_;
}

NusService::Session NusService::session() {
    const auto connection = stack_.state();
    ShortLock::Guard guard(lock_);
    return streamReady(connection,session_) ? session_ : 0;
}

uint16_t NusService::transmitHandle(Session session) {
    const auto connection = stack_.state();
    ShortLock::Guard guard(lock_);
    return server_ && streamReady(connection,session) ? connection.handle : NoConnection;
}

uint16_t NusService::payloadForMtu(uint16_t mtu) {
    return mtu < 23 ? 0 : std::min<uint16_t>(mtu - 3,MaxAttributeBytes);
}

uint16_t NusService::maxWriteSize(Session session) {
    const auto handle = transmitHandle(session);
    return handle == NoConnection ? 0 : payloadForMtu(server_->getPeerMTU(handle));
}

BleLinkInfo NusService::linkInfo(Session session) {
    const auto handle = transmitHandle(session);
    if (handle == NoConnection) return {};
    const auto peer = server_->getPeerInfoByHandle(handle);
    if (!peer.getConnInterval()) return {};
    const auto mtu = peer.getMTU();
    const auto payload = payloadForMtu(mtu);
    if (!payload) return {};
    BleLinkInfo link{mtu,peer.getConnInterval(),peer.getConnLatency(),peer.getConnTimeout(),payload};
    if (!server_->getPhy(handle,&link.tx_phy,&link.rx_phy)) link.tx_phy = link.rx_phy = 0;
    return link;
}

size_t NusService::read(Session session, uint8_t* bytes, size_t capacity) {
    if (!session || !bytes || !capacity) return 0;
    const auto connection = stack_.state();
    ShortLock::Guard guard(lock_);
    if (!streamReady(connection,session)) return 0;
    const auto count = std::min(capacity, rx_size_);
    const auto first = std::min(count, RxCapacity - rx_head_);
    std::memcpy(bytes, rx_.data() + rx_head_, first);
    std::memcpy(bytes + first, rx_.data(), count - first);
    rx_head_ = (rx_head_ + count) % RxCapacity;
    rx_size_ -= count;
    return count;
}

size_t NusService::write(Session session, const uint8_t* bytes, size_t size) {
    if (!bytes || !size) return 0;
    const auto handle = transmitHandle(session);
    if (handle == NoConnection) return 0;
    const auto count = std::min<size_t>(size,payloadForMtu(server_->getPeerMTU(handle)));
    if (!count || !tx_->notify(bytes,count,handle)) return 0;
    stack_.activity(handle,taskTimeMs());
    return count;
}

} // namespace geoputer::ble
