#include "apps/ble/NusRequests.h"
#include "apps/ble/NusService.h"

#include <cassert>
#include <cstdio>

namespace {
geoputer::ble::BleStack::State radio;
}

namespace geoputer::ble {
BleStack::State BleStack::state() { return radio; }
void BleStack::activity(uint16_t, uint32_t) {}
void BleStack::onConnect(NimBLEServer*, NimBLEConnInfo&) {}
void BleStack::onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) {}
void BleStack::onAuthenticationComplete(NimBLEConnInfo&) {}
void BleStack::onPhyUpdate(NimBLEConnInfo&, uint8_t, uint8_t) {}
void BleStack::onConnParamsUpdate(NimBLEConnInfo&) {}
uint32_t BleStack::onPassKeyDisplay() { return NoPasskey; }
}

int main() {
    using namespace geoputer;
    using namespace geoputer::ble;

    BleStack stack;
    NusService service(stack);
    NimBLEServer server;
    assert(service.install(server));
    auto& rx = server.nus.rx;
    auto& tx = server.nus.tx;
    assert(rx.properties & NIMBLE_PROPERTY::WRITE_AUTHEN);
    assert(tx.properties == NIMBLE_PROPERTY::NOTIFY);

    NusRequests requests;
    const auto settings = defaultSettings();
    const GpsSnapshot gps{};
    NusState state{settings,gps,{},0,100,0};
    state.log_owner = &service;
    state.ble_link_info = [](void* owner, CommandTransport::Session session) {
        return static_cast<NusService*>(owner)->linkInfo(session);
    };
    const auto pump = [&] { for (unsigned i = 0; i < 80; ++i) requests.poll(service,state); };

    NimBLEConnInfo peer(7);
    radio.handle = peer.getConnHandle();
    tx.subscribe(peer,1);
    rx.receive(peer,"/sys.info\n");
    assert(!service.session());
    radio.authenticated = true;
    pump();
    assert(tx.output.empty()); // A write before authentication was discarded.

    const auto first = service.session();
    assert(first);
    rx.receive(peer,"/sys.");
    pump();
    assert(tx.output.empty());
    rx.receive(peer,"info\n");
    pump();
    assert(tx.output.find(R"("minor":3)") != std::string::npos);
    assert(tx.output.find(R"("mtu":23)") != std::string::npos);
    assert(tx.output.back() == '\n');
    assert(tx.notified_handle == radio.handle && tx.largest_notification <= 20);

    // A partial response and the next queued command belong to the old subscription.
    tx.output.clear();
    rx.receive(peer,"/sys.info\n/sys.");
    requests.poll(service,state);
    assert(!tx.output.empty() && tx.output.find('\n') == std::string::npos);
    tx.stalled = true;
    const auto sent = tx.output.size();
    pump();
    assert(tx.output.size() == sent);
    tx.output.clear();
    tx.subscribe(peer,0);
    assert(!service.session());
    tx.subscribe(peer,1);
    const auto second = service.session();
    assert(second && first != second);
    tx.stalled = false;
    pump();
    assert(tx.output.empty());

    // No callbacks may consume old RX or write TX once authentication ends.
    rx.receive(peer,"/sys.info\n");
    radio.authenticated = false;
    uint8_t byte = 0;
    assert(!service.read(second,&byte,1));
    assert(!service.write(second,&byte,1));
    assert(!service.maxWriteSize(second));
    service.disconnected(radio.handle);
    radio = {};
    pump();
    assert(tx.output.empty());

    // NimBLE may reuse the same connection handle. Require a fresh subscription.
    radio.handle = peer.getConnHandle();
    radio.authenticated = true;
    rx.receive(peer,"/sys.info\n");
    pump();
    assert(!service.session() && tx.output.empty());
    tx.subscribe(peer,1);
    const auto third = service.session();
    assert(third && third != second);
    service.close(second);
    assert(server.disconnected_handle == NoConnection);
    const auto request = R"({"jsonrpc":"2.0","id":17,"method":"sys.info"})" "\n";
    rx.receive(peer,request);
    pump();
    assert(tx.output.find(R"("id":17)") != std::string::npos);
    assert(std::count(tx.output.begin(),tx.output.end(),'\n') == 1);

    service.close(third);
    assert(server.disconnected_handle == radio.handle && !service.session());
    std::puts("PASS: production NUS transport from GATT callbacks through commands and reconnect");
}
