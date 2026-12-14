#include "FileTransferService.h"
#include "../../utils/SyncClientBase.h"

namespace geoputer::ble {

bool FileTransferService::install(NimBLEServer& server) {
    auto* service = server.createService(uuid());
    if (!service) return false;
    // File Glider reads the version before subscribing and sending write commands.
    // Use the read as its pairing gate, like LN Feature for Geoputer Remote.
    auto* version = service->createCharacteristic("adaf0100-4669-6c65-5472-616e73666572",
        NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN,4);
    transfer_ = service->createCharacteristic("adaf0200-4669-6c65-5472-616e73666572",
        NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN |
        NIMBLE_PROPERTY::NOTIFY,512);
    if (!version || !transfer_) return false;
    const uint8_t value[]{4,0,0,0};
    version->setValue(value,sizeof(value));
    transfer_->setCallbacks(this);
    server_ = &server;
    return true;
}

void FileTransferService::reset(uint16_t subscriber) {
    subscriber_ = subscriber;
    receiver_.reset();
    if (!++session_) ++session_;
}

void FileTransferService::disconnected(uint16_t) {
    ShortLock::Guard guard(lock_);
    reset(NoConnection);
}

void FileTransferService::onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t value) {
    const auto handle = info.getConnHandle();
    if (stack_.state().handle != handle) return;
    ShortLock::Guard guard(lock_);
    const auto subscriber = (value & 1) ? handle : NoConnection;
    if (subscriber != subscriber_) reset(subscriber);
}

void FileTransferService::onWrite(NimBLECharacteristic* attribute, NimBLEConnInfo& info) {
    const auto connection = stack_.state();
    if (!connection.authenticated || connection.handle != info.getConnHandle()) return;
    const auto value = attribute->getValue();
    bool accepted;
    {
        ShortLock::Guard guard(lock_);
        if (subscriber_ != connection.handle) return;
        accepted = receiver_.append(value.data(),value.size());
        if (!accepted) reset(NoConnection);
    }
    if (accepted) stack_.activity(connection.handle,taskTimeMs());
    else stack_.disconnect();
}

uint32_t FileTransferService::session() {
    const auto state = stack_.state();
    ShortLock::Guard guard(lock_);
    return state.authenticated && state.handle == subscriber_ ? session_ : 0;
}

BleStack::State FileTransferService::peer(uint32_t session) {
    const auto state = stack_.state();
    ShortLock::Guard guard(lock_);
    return session && state.authenticated && state.handle == subscriber_ && session == session_
        ? state : BleStack::State{};
}

uint32_t FileTransferService::connection(uint32_t session) {
    return peer(session).generation;
}

bool FileTransferService::receive(uint32_t session, file_transfer::Command& command) {
    ShortLock::Guard guard(lock_);
    return session && session_ == session && receiver_.take(command);
}

size_t FileTransferService::notifyLimit(uint32_t session) {
    const auto state = peer(session);
    if (!state.authenticated) return 0;
    const auto mtu = server_->getPeerMTU(state.handle);
    return mtu > 3 ? std::min<size_t>(file_transfer::NotifyBytes,mtu - 3) : 0;
}

bool FileTransferService::send(uint32_t session, const uint8_t* bytes, size_t size) {
    const auto state = peer(session);
    if (!state.authenticated) return false;
    return transfer_->notify(bytes,size,state.handle);
}

void FileTransferService::close(uint32_t session) {
    if (connection(session)) stack_.disconnect();
}

} // namespace geoputer::ble
