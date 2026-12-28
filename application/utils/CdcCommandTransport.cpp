#include "CdcCommandTransport.h"
#include "Console.h"
#include <Arduino.h>
#include <tusb.h>
#include <limits>

namespace geoputer {
namespace {

constexpr uint8_t consoleInterface = 0;
std::atomic<bool> direct_rx{false};
std::atomic<CommandTransport::Session> line{0};
std::atomic<void (*)(void*)> activity_handler{nullptr};
std::atomic<bool> tx_wake{false};
std::atomic<bool> tx_ready{false};
constexpr uint32_t ActivityHoldMs = 200;
std::atomic<uint32_t> activity_until{0};

void recordUsbActivity() {
    const uint32_t until = millis() + ActivityHoldMs;
    activity_until.store(until ? until : 1, std::memory_order_relaxed);
}
void* activity_context = nullptr;

void discardInput() {
    if (direct_rx) {
        if (tud_mounted()) tud_cdc_n_read_flush(consoleInterface);
        return;
    }
    for (int pending = Console.available(); pending > 0; --pending)
        if (Console.read() < 0) break;
}

void notifyActivity() {
    const auto handler = activity_handler.load();
    if (handler && Console.commandModeReady()) handler(activity_context);
}

void notifyTx() {
    if (!tx_wake.load()) return;
    tx_ready.store(true);
    notifyActivity();
}

void onCdcEvent(void*, esp_event_base_t, int32_t event, void*) {
    switch (event) {
        case ARDUINO_USB_CDC_CONNECTED_EVENT:
            line.store((line.load() + 2) | 1);
            break;
        case ARDUINO_USB_CDC_DISCONNECTED_EVENT:
        case ARDUINO_USB_CDC_RX_OVERFLOW_EVENT: {
            const auto next = line.load() + 2;
            const bool close = event == ARDUINO_USB_CDC_DISCONNECTED_EVENT ||
                               (Console.commandModeReady() && !CdcCommandTransport::system().legacyUi());
            line.store(close ? next & ~CommandTransport::Session(1) : next);
            discardInput();
            Console.discardCommandOutput();
            break;
        }
        case ARDUINO_USB_CDC_TX_EVENT:
            recordUsbActivity();
            notifyTx();
            return;
        case ARDUINO_USB_CDC_RX_EVENT:
            recordUsbActivity();
            break;
        default:
            return;
    }
    notifyActivity();
}

} // namespace

extern "C" void __real_tud_cdc_rx_cb(uint8_t interface);
extern "C" void __wrap_tud_cdc_rx_cb(uint8_t interface) {
    if (direct_rx && interface == consoleInterface) {
        // Keep data in TinyUSB until App can consume it. A full FIFO
        // leaves the OUT endpoint unarmed until tud_cdc_n_read().
        if (tud_cdc_n_available(interface)) recordUsbActivity();
        notifyActivity();
    } else {
        __real_tud_cdc_rx_cb(interface);
    }
}

void CdcCommandTransport::useDirectRx() {
    direct_rx = true;
}

void CdcCommandTransport::listen() {
    Console.onEvent(onCdcEvent);
}

CommandTransport::Session CdcCommandTransport::connection() {
    const auto current = line.load();
    return current & 1 ? current : 0;
}

void CdcCommandTransport::setActivityHandler(void (*handler)(void*), void* context) {
    activity_context = context;
    activity_handler.store(handler);
}

void CdcCommandTransport::setTxWake(bool enabled) {
    tx_wake.store(enabled);
    if (!enabled) tx_ready.store(false);
}

bool CdcCommandTransport::activityLit() {
    const auto until = activity_until.load(std::memory_order_relaxed);
    return until && (until - millis() - 1u) < ActivityHoldMs;
}

bool CdcCommandTransport::txReady() {
    return tx_ready.load();
}

bool CdcCommandTransport::takeTxReady() {
    return tx_ready.exchange(false);
}

uint16_t CdcCommandTransport::pendingTx(Session session) {
    return Console.pendingCommandOutput(session);
}

bool CdcCommandTransport::inputPending() const {
    return enabled_ && (direct_rx ? tud_cdc_n_available(consoleInterface) > 0 : Console.available() > 0);
}

void CdcCommandTransport::enable() {
    if (enabled_) return;
    discardInput();
    enabled_ = Console.enterCommandMode();
}

void CdcCommandTransport::startCommands() {
    if (commands_started_) return;
    discardInput();
    commands_started_ = true;
}

CommandTransport::Session CdcCommandTransport::currentSession() const {
    const auto current = line.load();
    return enabled_ && (current & 1) && closed_ != current && Console.commandModeReady() &&
           (!legacy_ui_ || Console.legacySession() == current) ? current : 0;
}

CommandTransport::Session CdcCommandTransport::session() {
    const auto current = line.load();
    if (!enabled_ || !(current & 1) || closed_ == current || !Console) {
        if (!legacy_ui_) discardInput();
        return 0;
    }
    if (currentSession() != current) return 0;
    if (opened_ != current) {
        // Start the new connection on an LF boundary.
        constexpr uint8_t newline = '\n';
        if (opened_ && !legacy_ui_ && !Console.discardCommandOutput()) return 0;
        if (!Console.tryWriteCommand(current,&newline,1)) return 0;
        opened_ = current;
    }
    return line.load() == current ? current : 0;
}

size_t CdcCommandTransport::read(Session session, uint8_t* bytes, size_t capacity) {
    if (!session || this->session() != session) return 0;
    return direct_rx ? tud_cdc_n_read(consoleInterface,bytes,capacity) : Console.read(bytes,capacity);
}

uint16_t CdcCommandTransport::maxWriteSize(Session session) {
    return session && this->session() == session ? 64 : 0;
}

size_t CdcCommandTransport::write(Session session, const uint8_t* bytes, size_t size) {
    if (!session || this->session() != session) return 0;
    return Console.tryWriteCommand(session,bytes,size);
}

size_t CdcCommandTransport::writeBuffered(Session session, const uint8_t* bytes, size_t size) {
    if (!session || currentSession() != session || opened_ != session) return 0;
    return Console.tryWriteCommand(session, bytes, size, false);
}

size_t CdcCommandTransport::writeBlock(Session session, const uint8_t* bytes, size_t size) {
    if (!session || currentSession() != session || opened_ != session) return 0;
    return Console.tryWriteBlock(session,bytes,size);
}

bool CdcCommandTransport::txSourcePending() {
    return Console.txSourcePending();
}

void CdcCommandTransport::flush(Session session) {
    if (currentSession() == session) Console.flushOutput(session);
}

bool CdcCommandTransport::sendDebug(const void* context, void (*emit)(const void*, CommandJsonWriter&)) {
    return sendJson([&](CommandJsonWriter& json) {
        json.object();
        json.field("event", "debug");
        json.key("data");
        json.object();
        json.key("text");
        json.beginText();
        emit(context, json);
        json.endText();
        json.end();
        json.end();
        json.newline();
    });
}

bool CdcCommandTransport::sendJson(const void* context,
                                   void (*emit)(const void*, CommandJsonWriter&), bool wait) {
    const auto expected = currentSession();
    if (!expected) return false;
    auto& output = Console.output();
    while (!output.tryAcquire()) {
        if (!wait || currentSession() != expected) return false;
        delay(1);
    }
    output.start(millis());
    CommandJsonWriter::Cursor cursor{};
    struct Sink {
        CdcCommandTransport& transport;
        CdcOutput& output;
        Session session;
    } sink{*this, output, expected};
    bool complete = false;
    if (session() == expected) {
        CommandJsonWriter json([](void* opaque, std::string_view part) -> size_t {
            auto& tx = *static_cast<Sink*>(opaque);
            size_t offset = 0;
            while (offset < part.size()) {
                const auto now = millis();
                if (tx.transport.currentSession() != tx.session || !tx.output.inTime(now)) break;
                const auto bytes = reinterpret_cast<const uint8_t*>(part.data() + offset);
                const auto sent = tx.transport.writeBuffered(tx.session, bytes, part.size() - offset);
                if (sent) {
                    offset += sent;
                    tx.output.recordWrite(now);
                } else {
                    tx.transport.flush(tx.session);
                    delay(1);
                }
            }
            return offset;
        }, &sink, std::numeric_limits<size_t>::max(), cursor);
        emit(context, json);
        flush(expected);
        complete = json.complete() && currentSession() == expected;
    }
    if (!complete) output.abort(*this, expected);
    output.release();
    notifyTx(); // A file response may be waiting for this output lease.
    return complete;
}

void CdcCommandTransport::close(Session session) {
    if (!session || line.load() != session) return;
    closed_ = session;
    if (legacy_ui_) Console.closeText(session);
    else {
        discardInput();
        Console.discardCommandOutput();
    }
}

} // namespace geoputer
