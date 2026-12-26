#include "Console.h"
#include "ConsoleText.h"
#include "CdcCommandTransport.h"
#include <Arduino.h>
#include <tusb.h>
#include <device/usbd_pvt.h>
#include <algorithm>

namespace geoputer {
ConsolePort Console;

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

uint16_t ConsolePort::pendingCommandOutput(CdcOutput::Session session) {
    constexpr uint8_t in_endpoint = 0x84; // Arduino USBCDC data IN endpoint.
    constexpr uint16_t fifo_size = CFG_TUD_CDC_TX_BUFSIZE;
    if (!tx_lock || xSemaphoreTake(tx_lock, 0) != pdTRUE) return UINT16_MAX;
    uint16_t pending = fifo_size + 1;
    if (CdcCommandTransport::connection() == session && tud_cdc_n_connected(itf)) {
        const auto queued = fifo_size - tud_cdc_n_write_available(itf);
        pending = queued + 1;
        // Claiming excludes both an in-flight transfer and a competing FIFO flush.
        if (!queued && usbd_edpt_claim(0, in_endpoint)) {
            pending = fifo_size - tud_cdc_n_write_available(itf);
            usbd_edpt_release(0, in_endpoint);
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
