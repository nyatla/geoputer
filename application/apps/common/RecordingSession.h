#pragma once

#include "../../task/storage/log/LogAction.h"
#include "../../task/storage/log/LogTypes.h"

namespace geoputer {

// One instance per recorder, owned by the application task. Storage owns the
// writer's file and ring; this object retains only the point awaiting admission.
class RecordingSession {
public:
    struct Control {
        uint32_t id = 0;
        LogAction action = LogAction::Start;
    };
    enum class Sample { Ignored, Pending, Dropped };

    Control control() const { return control_; }
    bool accepting() const { return accepting_; }
    const LogCommand& pendingRecord() const { return pending_; }

    bool queue(LogAction action, uint32_t id, RecordingState state) {
        if (!id) return false;
        if (control_.id) return control_.id == id;
        const bool valid =
            (action == LogAction::Start && state == RecordingState::Stopped) ||
            (action == LogAction::Resume && state == RecordingState::Paused) ||
            (action == LogAction::Pause && (state == RecordingState::Recording || state == RecordingState::Starting)) ||
            (action == LogAction::Stop && state != RecordingState::Stopped);
        if (!valid) return false;
        control_ = {id, action};
        if (action == LogAction::Pause || action == LogAction::Stop) accepting_ = false;
        return true;
    }

    void completeControl(RecordingSnapshot& recording, bool ok, uint32_t current_sample, uint32_t now) {
        switch (control_.action) {
            case LogAction::Start:
                if (ok) recording = {};
                [[fallthrough]];
            case LogAction::Resume:
                if (ok) {
                    recording.state = RecordingState::Starting;
                    accepting_ = true;
                    adopted_ = false;
                    seen_seq_ = current_sample;
                }
                break;
            case LogAction::Pause:
            case LogAction::Stop:
                if (ok) recording.state = control_.action == LogAction::Stop
                    ? RecordingState::Stopped : RecordingState::Paused;
                else accepting_ = recording.state == RecordingState::Recording || recording.state == RecordingState::Starting;
                break;
        }
        elapsed_at_ = recording.now_ms = now;
        control_ = {};
    }

    Sample adopt(RecordingSnapshot& recording, const GpsSnapshot& gps, uint64_t session,
                 uint32_t now, uint32_t interval_ms) {
        if (gps.sample_seq == seen_seq_) return Sample::Ignored;
        seen_seq_ = gps.sample_seq;
        if (!accepting_ || !gps.fix.valid || gps.reception != GpsReception::Fix ||
            (adopted_ && now - adopted_at_ < interval_ms)) return Sample::Ignored;
        adopted_at_ = now;
        adopted_ = true;
        if (recording.pending) {
            ++recording.dropped;
            return Sample::Dropped;
        }
        pending_ = {};
        pending_.session_id = session;
        pending_.sample_seq = gps.sample_seq;
        pending_.fix = gps.fix;
        recording.pending = true;
        return Sample::Pending;
    }

    bool retryDue(uint32_t now) const { return static_cast<int32_t>(now - retry_at_) >= 0; }
    void retryAt(uint32_t at) { retry_at_ = at; }

    void accepted(RecordingSnapshot& recording, uint32_t now) {
        recording.pending = false;
        retryAt(now);
        if (recording.state == RecordingState::Starting) {
            recording.state = RecordingState::Recording;
            elapsed_at_ = now;
        }
    }

    bool updateElapsed(RecordingSnapshot& recording, uint32_t now) {
        const auto old_seconds = recording.elapsed_ms / 1000;
        recording.now_ms = now;
        if (recording.state == RecordingState::Recording) recording.elapsed_ms += now - elapsed_at_;
        elapsed_at_ = now;
        return old_seconds != recording.elapsed_ms / 1000;
    }

private:
    LogCommand pending_{};
    Control control_{};
    uint32_t seen_seq_ = 0;
    uint32_t adopted_at_ = 0;
    uint32_t retry_at_ = 0;
    uint32_t elapsed_at_ = 0;
    bool accepting_ = false;
    bool adopted_ = false;
};

} // namespace geoputer
