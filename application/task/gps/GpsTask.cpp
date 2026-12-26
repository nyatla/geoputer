#include "../../utils/CdcDiagnostic.h"
#include "GpsTask.h"
#include "../../utils/SyncClient.h"
#include "../../utils/SystemClock.h"
#include <HardwareSerial.h>

namespace geoputer {

void GpsTask::startReceiver() {
    if (ready_) return;
    ready_ = static_cast<bool>(uart_);
    if (ready_) {
        // The UART was opened at boot. Start with fresh NMEA even if the
        // user waited before requesting a clock sample.
        uart_.flush(false);
        receiver_.begin(taskTimeMs());
    }
    startup_rx_.store(ready_ ? StartupGps::UartReady : StartupGps::Error, std::memory_order_relaxed);
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[GPS] UART ");
        text.append(ready_ ? "ready" : "failed");
    });
}

void GpsTask::handle(const GpsRequest& request) {
    if (request.source != TaskId::Application || request.request_id == 0) return;
    prepareSyncReturn(pending_return_, TaskId::GPS, request, ++sequence_);
    auto& result = pending_return_.payload.result;
    if (request.kind == MessageKind::StartGpsReception) {
        startReceiver();
        result.status = ready_ ? OperationStatus::Ok : OperationStatus::Unavailable;
    } else if (request.kind == MessageKind::GetGpsStatus) {
        result.status = ready_ ? OperationStatus::Ok : OperationStatus::Unavailable;
    }
    result.gps = receiver_.snapshot();
    if (!ready_) result.gps.reception = GpsReception::Unavailable;
    has_return_ = true;
}

void GpsTask::sendReturn() {
    if (has_return_ && results_ && sendSpeculative(*results_, pending_return_) == SpeculativeResult::Queued) has_return_ = false;
    // Retain the completed value on queue-full; reception continues without repeating the operation.
}

void GpsTask::notify() {
    if (!notifications_ || !receiver_.changed()) return;
    AppNotification event{};
    event.kind = receiver_.sampleChanged() ? MessageKind::GpsSampleReady : MessageKind::GpsStatusChanged;
    event.source = TaskId::GPS;
    event.sequence = ++sequence_;
    event.sent_at_ms = taskTimeMs();
    event.payload.gps = receiver_.snapshot();
    if (failed_revision_ && failed_revision_ != event.payload.gps.revision) {
        if constexpr (config::DetailedDiagnostics) ++coalesced_;  // Retain the latest snapshot when the notification queue is full.
        failed_revision_ = 0;
    }
    if (sendSpeculative(*notifications_, event) == SpeculativeResult::Queued) {
        failed_revision_ = 0;
        receiver_.notificationSent();
    } else {
        failed_revision_ = event.payload.gps.revision;
    }
}

void GpsTask::run() {
    if (clock_slot_) startReceiver();
    TickType_t wake = xTaskGetTickCount();
    if (snapshot_slot_ && !ready_) {
        GpsSnapshot unavailable{};
        unavailable.reception = GpsReception::Unavailable;
        snapshot_slot_->publish(unavailable);
    }
    uint32_t snapshot_revision = 0;
    uint32_t received_bytes = 0;
    uint32_t diagnostic_at = taskTimeMs();
    for (;;) {
        if (!clock_slot_) sendReturn();
        GpsRequest request{};
        if (!clock_slot_ && !has_return_ && inbox().receive(request)) {
            handle(request);
            sendReturn();
        }
        if (ready_) {
            // Never wait for a fix. Bound UART work to revisit commands and return retries regularly.
            const uint32_t now = taskTimeMs();
            for (unsigned bytes = 0; bytes < 1024 && uart_.available(); ++bytes) {
                const int byte = uart_.read();
                if (byte >= 0) {
                    if constexpr (config::DetailedDiagnostics) ++received_bytes;
                    receiver_.feed(static_cast<char>(byte), now);
                }
            }
            receiver_.poll(now);
            const auto& sample = receiver_.snapshot();
            if (clock_slot_) {
                const auto reception = sample.reception;
                const auto startup = reception == GpsReception::NoData ? StartupGps::NoData :
                    reception == GpsReception::Waiting ? StartupGps::UartReady : StartupGps::Receiving;
                startup_rx_.store(startup, std::memory_order_relaxed);
            }
            if (snapshot_slot_ && sample.revision != snapshot_revision) {
                snapshot_slot_->publish(sample);
                snapshot_revision = sample.revision;
            }
            if (sample.sample_seq != clock_sample_seq_) {
                clock_sample_seq_ = sample.sample_seq;
                const auto clock_sample = GpsClockSample::from(sample);
                if (clock_sample.utc_ms != UINT64_MAX) {
                    synchronizeGpsClock(clock_sample.utc_ms);
                    if (clock_slot_) clock_slot_->publish(clock_sample);
                }
            }
            if (!clock_slot_) notify();
            else receiver_.notificationSent();
            if (config::DetailedDiagnostics && now - diagnostic_at >= 5000) {
                diagnostic_at = now;
                writeCdcDiagnostic([&](ConsoleText& text) {
                    text.append("[GPS] RX=");
                    text.append(static_cast<unsigned long>(received_bytes));
                    text.append(" NMEA=");
                    text.append(static_cast<unsigned long>(receiver_.receivedSentences()));
                    text.append(" rejected=");
                    text.append(static_cast<unsigned long>(receiver_.rejectedSentences()));
                    text.append(" coalesced=");
                    text.append(static_cast<unsigned long>(coalesced_));
                    text.append(" state=");
                    text.append(gpsReceptionName(receiver_.snapshot().reception));
                });
            }
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(20));
    }
}

}  // namespace geoputer
