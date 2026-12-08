#pragma once
#include "../../task/storage/StorageBaseTypes.h"
#include "../../task/storage/StorageActivity.h"
#include "../../task/storage/log/LogTypes.h"
#include "../../task/storage/log/LogAction.h"

namespace geoputer {

enum class LogTarget : uint8_t { Recording, Paused, Stopped };
enum class LogControlError : uint8_t { None, Busy, Unavailable, Stale, Invalid };

struct BleLogView {
    CardState card = CardState::Unknown;
    RecordingSnapshot recording{};
    LogSnapshot log{};
    SdAccessSnapshot sd{};
    uint64_t started_utc_ms = UINT64_MAX;
    uint32_t session_id = 0;
    LogError error = LogError::None;
    bool gps_available = true;
    bool control_pending = false;
    bool stopping = false;

    bool stopped() const { return !control_pending && loggerStopped(recording,log); }
    bool allowed(LogAction action) const {
        if (control_pending || stopping || log.closing) return false;
        switch (action) {
            case LogAction::Start: return gps_available && card == CardState::Mounted && stopped();
            case LogAction::Resume: return card == CardState::Mounted && recording.state == RecordingState::Paused;
            case LogAction::Pause: return recording.state == RecordingState::Starting || recording.state == RecordingState::Recording;
            case LogAction::Stop: return recording.state != RecordingState::Stopped;
        }
        return false;
    }
};

struct LogControlResult {
    LogControlError error;
    uint32_t session_id;
};

struct LogTargetDecision {
    LogControlError error = LogControlError::None;
    bool change = false;
    LogAction action = LogAction::Start;
};

inline LogTargetDecision decideLogTarget(const BleLogView& view, LogTarget target, uint32_t session,
                                         bool supplied, bool clock_available) {
    const auto state = view.recording.state;
    if (supplied && (!session || session != view.session_id)) return {LogControlError::Stale};
    if (view.control_pending || view.stopping || view.log.closing) return {LogControlError::Busy};
    if (state == RecordingState::Stopped) {
        if (target == LogTarget::Stopped) return {};
        if (target != LogTarget::Recording) return {LogControlError::Invalid};
        if (supplied) return {LogControlError::Stale};
        if (!view.gps_available || view.card != CardState::Mounted || !clock_available)
            return {LogControlError::Unavailable};
        return {LogControlError::None,true,LogAction::Start};
    }
    if (!supplied) return {LogControlError::Invalid};
    if ((target == LogTarget::Recording && state != RecordingState::Paused) ||
        (target == LogTarget::Paused && state == RecordingState::Paused)) return {};
    const auto action = target == LogTarget::Stopped ? LogAction::Stop :
                        target == LogTarget::Paused ? LogAction::Pause : LogAction::Resume;
    if (action == LogAction::Resume && view.card != CardState::Mounted) return {LogControlError::Unavailable};
    return {LogControlError::None,true,action};
}

} // namespace geoputer
