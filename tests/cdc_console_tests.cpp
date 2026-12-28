#include "utils/Console.h"
#include "utils/CdcDiagnostic.h"
#include "utils/CdcCommandTransport.h"
#include "task/ui/AppUiCdc.h"
#include "task/ui/SerialUiTest.h"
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
    CdcCommandTransport cdc;
    CdcCommandTransport::listen();
    SerialUiTest::listen();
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

    HostCdc::size = 0;
    SerialUiTest serial;
    HostCdc::input = "/ss\n";
    Console.emit(ARDUINO_USB_CDC_RX_EVENT);
    serial.poll(true);
    static uint8_t frame[240 * 135 / 2]{};
    serial.finish(millis(), frame);
    assert(serial.holdingFrame() && wire().find("@SS BEGIN") != wire().npos);
    assert(!writePlain("would interrupt frame"));
    for (unsigned i = 0; serial.holdingFrame() && i < 64; ++i)
        serial.finish(millis(), frame);
    assert(!serial.holdingFrame());
    assert(writePlain("after frame"));
    assert(wire().find("@SS END\nafter frame\n") != wire().npos);
    assert(wire().find("would interrupt frame") == wire().npos);

    const auto previous = Console.legacySession();
    Console.emit(ARDUINO_USB_CDC_RX_OVERFLOW_EVENT);
    serial.poll(true);
    assert(Console.legacySession() && previous != Console.legacySession());
    assert(writePlain("Wi-Fi remains open after receive overflow"));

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
    uint8_t frame_bytes[1100]{};
    frame_bytes[0] = 42;
    assert(cdc.writeBlock(state_session + 2,frame_bytes,sizeof(frame_bytes)) == 0);
    assert(cdc.writeBlock(state_session,frame_bytes,sizeof(frame_bytes)) == 1024);
    assert(HostCdc::tx_block_size == 1024 && HostCdc::tx_block == frame_bytes);
    assert(cdc.txSourcePending());
    assert(cdc.pendingTx(state_session) == 1);
    assert(cdc.writeBlock(state_session,frame_bytes,sizeof(frame_bytes)) == 0);
    assert(HostCdc::tx_block[0] == 42);
    HostCdc::tx_in_flight = false;
    assert(cdc.pendingTx(state_session) == 0);
    assert(!cdc.txSourcePending());

    cdc.setTxWake(false);
    Console.emit(ARDUINO_USB_CDC_TX_EVENT);
    assert(wake_count == 1);
    Console.emit(ARDUINO_USB_CDC_RX_EVENT);
    assert(wake_count == 2);
    assert(cdc.activityLit());
    HostCdc::time += 199;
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
    // Wi-Fi diagnostics share the legacy reply's lease after structured startup.
    auto& system_cdc = CdcCommandTransport::system();
    system_cdc.enableDiagnostics(true);
    const auto previous_wifi = Console.legacySession();
    Console.emit(ARDUINO_USB_CDC_RX_OVERFLOW_EVENT);
    serial.poll(true);
    assert(Console.legacySession() && Console.legacySession() != previous_wifi);
    assert(!writePlain("raw Wi-Fi log"));
    HostCdc::size = 0;
    HostCdc::budget = HostCdc::output.size();
    HostCdc::input = "/ss\n";
    Console.emit(ARDUINO_USB_CDC_RX_EVENT);
    serial.poll(true);
    serial.finish(millis(), frame);
    assert(serial.holdingFrame());
    unsigned emitted = 0;
    const auto diagnostic = [&](ConsoleText& text) {
        ++emitted;
        text.append(label);
        text.append(" \"ready\" ");
        text.append(-42);
    };
    assert(!writeCdcDiagnostic(diagnostic) && emitted == 0);
    for (unsigned i = 0; serial.holdingFrame() && i < 64; ++i)
        serial.finish(millis(), frame);
    assert(!serial.holdingFrame());
    assert(writeCdcDiagnostic(diagnostic) && emitted == 1);
    assert(wire().find("@SS END\n\n{\"event\":\"debug\"") != wire().npos);
    assert(wire().find(R"( \"ready\" -42"}})" "\n") != wire().npos);
    __wrap_tud_cdc_rx_cb(0);
    assert(arduinoRxCalls == 1); // Legacy and BLE still use the Arduino RX path.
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
    AppUiCdc screenshot(BootMode::GpsLogger);
    UiCdcExchange exchange;
    UiFrameBuffer buffer;
    TinyUsbRx = "/ss\n";
    screenshot.poll(cdc,exchange,millis(),true);
    assert(screenshot.sending());
    screenshot.finish(cdc,exchange,buffer,millis());
    assert(exchange.grantFrame(true));
    screenshot.finish(cdc,exchange,buffer,millis());
    assert(HostCdc::tx_block == buffer.data && exchange.frame() == UiCdcExchange::Frame::Borrowed);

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

    std::puts("PASS: streamed console, legacy leases, command transition and notification-only TinyUSB RX");
}
