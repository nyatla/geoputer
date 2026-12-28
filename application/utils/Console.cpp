#include "Console.h"
#include "ConsoleText.h"
#include "CdcCommandTransport.h"
#include <Arduino.h>
#include <tusb.h>
#include <device/usbd_pvt.h>
#include <algorithm>
#ifdef ARDUINO_ARCH_ESP32
#include <freertos/semphr.h>
#endif

namespace geoputer {
ConsolePort Console;

namespace {
constexpr uint8_t CdcInEndpoint = 0x84; // Arduino USBCDC data IN endpoint.
constexpr size_t CdcBlockBytes = 1024;
bool tx_source_pending = false; // Protected by Console's TX lock.
constexpr uint16_t CdcTxFifoSize = CFG_TUD_CDC_TX_BUFSIZE;
}

#ifdef ARDUINO_ARCH_ESP32
void ConsolePort::begin(unsigned long baud) {
    static StaticSemaphore_t mutex_storage;
    if (!tx_lock) tx_lock = xSemaphoreCreateMutexStatic(&mutex_storage);
    USBCDC::begin(baud);
}
#endif

size_t ConsolePort::write(uint8_t byte) {
    return write(&byte,1);
}

size_t ConsolePort::write(const uint8_t* bytes, size_t size) {
    TextWrite transaction(*this);
    if (!size || !transaction.session()) return 0;
    return TextWrite::send(&transaction, {reinterpret_cast<const char*>(bytes), size}) && transaction.finish() ? size : 0;
}

bool ConsolePort::enterCommandMode() {
    if (!tx_lock || !output_.tryAcquire()) return false;
    command_mode_.store(true);
    output_.release();
    return true;
}

CdcOutput::Session ConsolePort::textSession() const {
    return commandModeReady() ? 0 : legacySession();
}

CdcOutput::Session ConsolePort::legacySession() const {
    const auto session = CdcCommandTransport::connection();
    return session != text_closed_ ? session : 0;
}

bool ConsolePort::writeText(const void* context, Diagnostic emit) {
    TextWrite transaction(*this);
    if (!transaction.session()) return false;
    ConsoleText text(TextWrite::send, &transaction);
    emit(context, text);
    return text.append("\n") && transaction.finish();
}

void ConsolePort::closeText(CdcOutput::Session session) {
    if (CdcCommandTransport::connection() == session) text_closed_ = session;
    discardCommandOutput();
}

ConsolePort::TextWrite::TextWrite(ConsolePort& port) : port_(port) {
    if (!port_.textSession() || !port_.output_.tryAcquire()) return;
    session_ = port_.textSession();
    if (!session_) port_.output_.release();
    else port_.output_.start(millis());
}

ConsolePort::TextWrite::~TextWrite() {
    if (!session_) return;
    if (failed_ && port_.output_.startedWriting()) port_.closeText(session_);
    port_.output_.release();
}

bool ConsolePort::TextWrite::send(void* context, std::string_view text) {
    auto& transaction = *static_cast<TextWrite*>(context);
    if (transaction.failed_) return false;
    auto& port = transaction.port_;
    while (!text.empty()) {
        const auto now = millis();
        if (port.textSession() != transaction.session_ || !port.output_.inTime(now)) {
            transaction.failed_ = true;
            return false;
        }
        const auto count = port.tryWriteCommand(transaction.session_, reinterpret_cast<const uint8_t*>(text.data()), text.size(), false);
        if (count) {
            port.output_.recordWrite(now);
            text.remove_prefix(count);
        } else {
            port.flushOutput(transaction.session_);
            delay(1);
        }
    }
    return true;
}

bool ConsolePort::TextWrite::finish() {
    port_.flushOutput(session_);
    return port_.textSession() == session_;
}

void ConsolePort::flushOutput(CdcOutput::Session session) {
    if (!tx_lock || !tud_cdc_n_connected(itf) || xSemaphoreTake(tx_lock, 0) != pdTRUE) return;
    if (CdcCommandTransport::connection() == session) tud_cdc_n_write_flush(itf);
    xSemaphoreGive(tx_lock);
}

size_t ConsolePort::tryWriteCommand(CdcOutput::Session session, const uint8_t* bytes, size_t size, bool flush) {
    if (!tx_lock || !tud_cdc_n_connected(itf) || xSemaphoreTake(tx_lock, 0) != pdTRUE) return 0;
    const auto count = CdcCommandTransport::connection() == session
        ? std::min<size_t>(size, tud_cdc_n_write_available(itf)) : 0;
    const auto sent = count ? tud_cdc_n_write(itf,bytes,count) : 0;
    if (sent && flush) tud_cdc_n_write_flush(itf);
    xSemaphoreGive(tx_lock);
    return sent;
}

size_t ConsolePort::tryWriteBlock(CdcOutput::Session session, const uint8_t* bytes, size_t size) {
    if (!size || !tx_lock || !tud_cdc_n_connected(itf) || xSemaphoreTake(tx_lock, 0) != pdTRUE) return 0;
    size_t sent = 0;
    if (CdcCommandTransport::connection() == session) {
        if (tud_cdc_n_write_available(itf) < CdcTxFifoSize) {
            tud_cdc_n_write_flush(itf); // Earlier stream bytes must go first.
        } else if (usbd_edpt_claim(0, CdcInEndpoint)) {
            const auto count = std::min(size,CdcBlockBytes);
            // The IN controller reads from this source buffer until the request completes.
            if (usbd_edpt_xfer(0,CdcInEndpoint,const_cast<uint8_t*>(bytes),count)) {
                tx_source_pending = true;
                sent = count;
            }
        }
    }
    xSemaphoreGive(tx_lock);
    return sent;
}

bool ConsolePort::txSourcePending() {
    if (!tx_lock) return false;
    if (xSemaphoreTake(tx_lock, 0) != pdTRUE) return true;
    // TinyUSB can clear its endpoint flags on unmount before the hardware is reset.
    // Wait for a configured bus and an idle endpoint, even if DTR has gone low.
    if (tx_source_pending && tud_mounted() && usbd_edpt_claim(0,CdcInEndpoint)) {
        if (tud_mounted()) tx_source_pending = false;
        usbd_edpt_release(0,CdcInEndpoint);
    }
    const bool pending = tx_source_pending;
    xSemaphoreGive(tx_lock);
    return pending;
}

uint16_t ConsolePort::pendingCommandOutput(CdcOutput::Session session) {
    if (!tx_lock || xSemaphoreTake(tx_lock, 0) != pdTRUE) return UINT16_MAX;
    uint16_t pending = CdcTxFifoSize + 1;
    if (CdcCommandTransport::connection() == session && tud_cdc_n_connected(itf)) {
        const auto queued = CdcTxFifoSize - tud_cdc_n_write_available(itf);
        pending = queued + 1;
        // Claiming excludes both an in-flight transfer and a competing FIFO flush.
        if (!queued && usbd_edpt_claim(0, CdcInEndpoint)) {
            pending = CdcTxFifoSize - tud_cdc_n_write_available(itf);
            usbd_edpt_release(0, CdcInEndpoint);
        }
        if (queued) tud_cdc_n_write_flush(itf);
    }
    xSemaphoreGive(tx_lock);
    return pending;
}

bool ConsolePort::discardCommandOutput() {
    if (!tx_lock || xSemaphoreTake(tx_lock, 0) != pdTRUE) return false;
    tud_cdc_n_write_clear(itf);
    xSemaphoreGive(tx_lock);
    return true;
}

size_t ConsolePort::tryWriteLine(CdcOutput::Session session, const char* line, size_t size) {
    if (!tx_lock || !tud_cdc_n_connected(itf) || xSemaphoreTake(tx_lock, 0) != pdTRUE) return 0;
    size_t written = 0;
    if (legacySession() == session && tud_cdc_n_write_available(itf) >= size) {
        written = tud_cdc_n_write(itf, line, size);
        if (written) tud_cdc_n_write_flush(itf);
    }
    xSemaphoreGive(tx_lock);
    return written;
}
}
