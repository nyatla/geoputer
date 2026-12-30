#include "utils/Console.h"
#include "utils/CdcDiagnostic.h"
#include "utils/CdcCommandTransport.h"
#include "task/ui/AppUiCdc.h"
#include <Arduino.h>
#include <device/usbd_pvt.h>
#include <tusb.h>
#include <cassert>
#include <cstdio>
#include <string>

using namespace geoputer;

static unsigned arduinoRxCalls = 0;
extern "C" void __real_tud_cdc_rx_cb(uint8_t) { ++arduinoRxCalls; }
extern "C" void __wrap_tud_cdc_rx_cb(uint8_t);

int main() {
    const auto wire = [] { return std::string_view(HostCdc::output.data(), HostCdc::size); };
    const auto writePlain = [](std::string_view message) {
        return Console.writeText(&message, [](const void* context, ConsoleText& text) {
            text.append(*static_cast<const std::string_view*>(context));
        });
    };
    auto& cdc = CdcCommandTransport::system();
    CdcCommandTransport::listen();
    assert(!writePlain("no USB") && wire().empty());

    Console.emit(ARDUINO_USB_CDC_CONNECTED_EVENT);
    constexpr std::string_view label =
        "[MODE-MEM] long diagnostic field that crosses the USB FIFO without contiguous storage";
    assert(Console.writeText(&label, [](const void* context, ConsoleText& text) {
        text.append(*static_cast<const std::string_view*>(context));
        text.append(" free=");
        text.append(UINT64_MAX);
        text.append(" code=");
        text.append(-12);
        text.append(" hex=");
        text.append(LogHex{1});
        text.append(" lat=");
        text.append(LogCoordinate{-0.001});
        text.append(" lon=");
        text.append(LogCoordinate{139.9999999});
    }));
    assert(wire().substr(0, label.size()) == label);
    assert(wire().substr(label.size()) ==
           " free=18446744073709551615 code=-12 hex=01 lat=-0.001000 lon=140.000000\n");

    const auto previous = Console.legacySession();
    Console.emit(ARDUINO_USB_CDC_RX_OVERFLOW_EVENT);
    assert(Console.legacySession() && previous != Console.legacySession());
    assert(writePlain("raw console remains open after receive overflow"));

    HostCdc::budget = 0;
    const auto first_stall = millis();
    assert(!writePlain("no room"));
    assert(millis() - first_stall == CdcOutput::StallMs && Console.legacySession());

    HostCdc::budget = 7;
    const auto partial_stall = millis();
    assert(!writePlain("interrupted after seven bytes"));
    assert(millis() - partial_stall == CdcOutput::StallMs && !Console.legacySession());
    Console.emit(ARDUINO_USB_CDC_DISCONNECTED_EVENT);
    Console.emit(ARDUINO_USB_CDC_CONNECTED_EVENT);
    HostCdc::budget = HostCdc::output.size() - HostCdc::size;
    assert(writePlain("new connection"));

    assert(Console.output().tryAcquire());
    cdc.enable();
    assert(!Console.commandModeReady());
    Console.output().release();
    cdc.enable();
    assert(cdc.session() && !writePlain("raw data in command mode"));
    unsigned wake_count = 0;
    cdc.setActivityHandler([](void* context) { ++*static_cast<unsigned*>(context); }, &wake_count);
    Console.emit(ARDUINO_USB_CDC_TX_EVENT);
    assert(wake_count == 0);
    cdc.setTxWake(true);
    Console.emit(ARDUINO_USB_CDC_TX_EVENT);
    assert(wake_count == 1);
    assert(cdc.txReady() && cdc.takeTxReady() && !cdc.takeTxReady());
    const auto state_session = cdc.currentSession();
    HostCdc::tx_in_flight = true;
    assert(cdc.pendingTx(state_session) == 1); // Empty FIFO, one USB transfer in flight.
    HostCdc::tx_in_flight = false;
    assert(cdc.pendingTx(state_session) == 0);
    uint8_t frame_bytes[4097]{};
    frame_bytes[0] = 42;
    assert(cdc.writeBlock(state_session + 2,frame_bytes,sizeof(frame_bytes)) == 0);
    assert(cdc.writeBlock(state_session,frame_bytes,sizeof(frame_bytes)) == 4096);
    assert(HostCdc::tx_block_size == 4096 && HostCdc::tx_block == frame_bytes);
    assert(cdc.txSourcePending());
    assert(cdc.pendingTx(state_session) == 1);
    assert(cdc.writeBlock(state_session,frame_bytes,sizeof(frame_bytes)) == 0);
    assert(HostCdc::tx_block[0] == 42);
    HostCdc::tx_in_flight = false;
    assert(cdc.pendingTx(state_session) == 0);
    assert(!cdc.txSourcePending());
    assert(cdc.writeBlock(state_session,frame_bytes+4096,1) == 1);
    assert(HostCdc::tx_block_size == 1 && HostCdc::tx_block == frame_bytes+4096);
    HostCdc::tx_in_flight = false;
    assert(!cdc.txSourcePending());

    cdc.setTxWake(false);
    Console.emit(ARDUINO_USB_CDC_TX_EVENT);
    assert(wake_count == 1);
    Console.emit(ARDUINO_USB_CDC_RX_EVENT);
    assert(wake_count == 2);
    assert(cdc.activityLit());
    HostCdc::time += 499;
    assert(cdc.activityLit());
    Console.emit(ARDUINO_USB_CDC_TX_EVENT);
    HostCdc::time += 499;
    assert(cdc.activityLit());
    HostCdc::time += 1;
    assert(!cdc.activityLit());
    cdc.setActivityHandler(nullptr, nullptr);
    HostCdc::input = "/ss\n";
    cdc.startCommands();
    assert(!cdc.inputPending());
    HostCdc::input = "/key ENTER\n";
    cdc.startCommands();
    assert(cdc.inputPending());
    HostCdc::input = {};
    const auto emit = [](CommandJsonWriter& json) {
        json.object();
        json.field("event", "debug");
        json.key("data");
        json.object();
        json.field("text", "current diagnostic");
        json.end();
        json.end();
        json.newline();
    };
    constexpr std::string_view notification = R"({"event":"debug","data":{"text":"current diagnostic"}})" "\n";

    // A different task may wait while the current sender owns the lease.
    HostCdc::size = 0;
    assert(Console.output().tryAcquire());
    assert(!cdc.sendJson(emit));
    assert(wire().empty());
    HostCdc::onDelay = [] {
        Console.output().release();
        HostCdc::onDelay = nullptr;
    };
    assert(cdc.sendJson(emit, true));
    assert(wire() == notification);

    // A stall before the first byte keeps the session. A partial JSON closes it.
    HostCdc::budget = 0;
    const auto session = cdc.currentSession();
    assert(!cdc.sendJson(emit) && cdc.currentSession() == session);
    HostCdc::budget = 7;
    assert(!cdc.sendJson(emit) && !cdc.currentSession());
    assert(Console.output().tryAcquire());
    Console.output().release();
    Console.emit(ARDUINO_USB_CDC_DISCONNECTED_EVENT);
    Console.emit(ARDUINO_USB_CDC_CONNECTED_EVENT);
    HostCdc::budget = HostCdc::output.size() - HostCdc::size;
    HostCdc::size = 0;
    assert(cdc.sendJson(emit));
    assert(wire() == "\n" + std::string(notification));
    cdc.enableDiagnostics();
    unsigned emitted = 0;
    const auto diagnostic = [&](ConsoleText& text) {
        ++emitted;
        text.append(label);
        text.append(" \"ready\" ");
        text.append(-42);
    };
    __wrap_tud_cdc_rx_cb(0);
    assert(arduinoRxCalls == 1); // Raw USB diagnostics still use the Arduino callback.
    cdc.useDirectRx();
    unsigned rawWakes = 0;
    cdc.setActivityHandler([](void* context) { ++*static_cast<unsigned*>(context); },&rawWakes);
    TinyUsbRx = "occupied FIFO";
    __wrap_tud_cdc_rx_cb(0);
    assert(arduinoRxCalls == 1 && rawWakes == 1 && TinyUsbRx == "occupied FIFO");
    const auto rawSession = cdc.session();
    HostCdc::input = "old Arduino queue";
    uint8_t two[2]{};
    assert(cdc.inputPending() && cdc.read(rawSession,two,sizeof(two)) == sizeof(two));
    assert(two[0] == 'o' && two[1] == 'c' && TinyUsbRx == "cupied FIFO");
    assert(HostCdc::input == "old Arduino queue");
    cdc.close(rawSession);
    assert(TinyUsbRx.empty());
    cdc.setActivityHandler(nullptr,nullptr);

    Console.emit(ARDUINO_USB_CDC_DISCONNECTED_EVENT);
    Console.emit(ARDUINO_USB_CDC_CONNECTED_EVENT);
    HostCdc::size = 0;
    HostCdc::budget = HostCdc::output.size();
    UiCdcExchange exchange;
    UiFrameBuffer buffer;
    {
        AppUiCdc ble(BootMode::BleRemote);
        constexpr std::string_view info = "/sys.info";
        std::string line(UiCommands::MaxLineBytes-info.size(), ' ');
        line += info;
        TinyUsbRx = line;
        for (unsigned i = 0; i < 8; ++i) ble.poll(cdc,exchange,millis(),true);
        assert(TinyUsbRx.empty() && !ble.sending());
        TinyUsbRx = "\r\n";
        ble.poll(cdc,exchange,millis(),true);
        for (unsigned i = 0; i < 16 && ble.sending(); ++i)
            ble.finish(cdc,exchange,buffer,millis());
        assert(!ble.sending() && wire().find("\"mode\":\"ble_remote\"") != wire().npos);
        assert(HostCdc::input == "old Arduino queue");
    }

    for (const auto mode : {BootMode::WifiManagement,BootMode::GpsLogger}) {
        AppUiCdc screenshot(mode);
        TinyUsbRx = "/ss\n";
        // A new CDC connection may consume FIFO space for the initial newline.
        screenshot.poll(cdc,exchange,millis(),true);
        assert(screenshot.sending());
        screenshot.finish(cdc,exchange,buffer,millis());
        assert(exchange.grantFrame(true));
        screenshot.finish(cdc,exchange,buffer,millis());
        assert(HostCdc::tx_block == buffer.data && exchange.frame() == UiCdcExchange::Frame::Borrowed);
        assert(!writeCdcDiagnostic(diagnostic) && emitted == 0);

        Console.emit(ARDUINO_USB_CDC_DISCONNECTED_EVENT);
        screenshot.finish(cdc,exchange,buffer,millis());
        assert(!screenshot.sending() && exchange.frame() == UiCdcExchange::Frame::Borrowed);
        HostCdc::mounted = false;
        HostCdc::tx_in_flight = false; // TinyUSB clears its software flags on unplug.
        screenshot.finish(cdc,exchange,buffer,millis());
        assert(exchange.frame() == UiCdcExchange::Frame::Borrowed);
        HostCdc::mounted = true; // The bus has been reset and configured again.
        screenshot.finish(cdc,exchange,buffer,millis());
        assert(exchange.frame() == UiCdcExchange::Frame::Idle);
        Console.emit(ARDUINO_USB_CDC_CONNECTED_EVENT);
    }
    // Unpublishing MSC disconnects CDC too. The panel must be able to draw
    // locally as soon as the copied screenshot reply is aborted.
    AppUiCdc msc(BootMode::UsbStorage);
    TinyUsbRx = "/ss\n";
    msc.poll(cdc,exchange,millis(),true);
    msc.finish(cdc,exchange,buffer,millis());
    assert(exchange.grantFrame(true));
    HostCdc::tx_block = nullptr;
    HostCdc::budget = 512;
    msc.finish(cdc,exchange,buffer,millis());
    assert(msc.sending() && exchange.frame() == UiCdcExchange::Frame::Borrowed);
    assert(!HostCdc::tx_block && !cdc.txSourcePending());
    HostCdc::mounted = false;
    Console.emit(ARDUINO_USB_CDC_DISCONNECTED_EVENT);
    msc.finish(cdc,exchange,buffer,millis());
    assert(!msc.sending() && exchange.frame() == UiCdcExchange::Frame::Idle);
    HostCdc::mounted = true;
    HostCdc::budget = HostCdc::output.size() - HostCdc::size;
    Console.emit(ARDUINO_USB_CDC_CONNECTED_EVENT);
    assert(writeCdcDiagnostic(diagnostic) && emitted == 1);
    assert(wire().find(R"( \"ready\" -42"}})" "\n") != wire().npos);

    std::puts("PASS: streamed console, legacy leases, direct TinyUSB RX and Wi-Fi/GPS frame loans");
}
