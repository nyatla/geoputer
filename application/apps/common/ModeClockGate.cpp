#include "ModeClockGate.h"
#include "../../task/storage/SettingsStore.h"
#include "../../utils/SystemClock.h"
#include "../../utils/SyncClientBase.h"

namespace geoputer {
bool ModeClockGate::begin() {
    SettingsStore store;
    if (store.begin()) {
        const auto result = store.load(settings_,dataset_);
        if (result == SettingsState::Invalid) settings_ = defaultSettings();
        view_.hint_valid = store.loadClockHint(view_.hint);
    }
    setLocalUtcOffsetHours(settings_.utc_offset_hours);
    setSystemClockMode(settings_.clock_mode);
    view_.offset_hours = settings_.utc_offset_hours;
    view_.waiting_gps = settings_.clock_mode == SystemClockMode::Gps;
    view_.required = !ready();
    return true;
}

bool ModeClockGate::startReception() {
    if (!view_.waiting_gps) return true;
    if (startGps()) return true;
    // Keep the clock gate usable when the receiver task cannot start.
    view_.waiting_gps = false;
    view_.gps_choice = false;
    return false;
}

bool ModeClockGate::startGps() {
    if (!gps_started_) {
        gps_.clockOnly(gps_clock_);
        gps_started_ = gps_.initialize() && gps_.start("ClockGPS",4096,2);
    }
    return gps_started_;
}

bool ModeClockGate::execute(const ModeClockAction& action) {
    if (!view_.required || ready()) return false;
    const bool waiting = view_.acquisition == ClockAcquireState::Waiting;
    switch (action.command) {
        case ModeClockCommand::SetLocal:
            return !waiting && setLocal(action);
        case ModeClockCommand::AcquireGps:
            if (waiting || settings_.clock_mode != SystemClockMode::Manual ||
                action.offset_hours < -12 || action.offset_hours > 14) return false;
            acquisition_offset_hours_ = action.offset_hours;
            previous_sequence_ = gps_clock_.read().sequence;
            acquisition_started_ms_ = taskTimeMs();
            view_.acquisition = startGps() ? ClockAcquireState::Waiting : ClockAcquireState::Unavailable;
            return true;
        case ModeClockCommand::CancelGps:
            if (!waiting) return false;
            view_.acquisition = ClockAcquireState::Idle;
            return true;
        case ModeClockCommand::None:
            return false;
    }
    return false;
}

bool ModeClockGate::poll() {
    if (view_.acquisition != ClockAcquireState::Waiting) return false;
    const auto sample = gps_clock_.read();
    const uint32_t now = taskTimeMs();
    if (sample.follows(acquisition_started_ms_,previous_sequence_) &&
        now - sample.at_ms <= ClockAcquisitionTimeoutMs) {
        if (acquisition_offset_hours_ != settings_.utc_offset_hours) {
            SettingsStore store;
            store.begin();
            if (!saveTimeZone(acquisition_offset_hours_,store)) {
                view_.acquisition = ClockAcquireState::TimeZoneError;
                return true;
            }
        }
        if (setManualClockFromGps(sample.utc_ms + (taskTimeMs() - sample.at_ms))) {
            view_.acquisition = ClockAcquireState::Applied;
            return true;
        }
    }
    if (now - acquisition_started_ms_ < ClockAcquisitionTimeoutMs) return false;
    view_.acquisition = ClockAcquireState::TimedOut;
    return true;
}

bool ModeClockGate::ready() const {
    uint64_t utc = 0;
    return systemClockUtcNow(utc);
}

bool ModeClockGate::setLocal(const ModeClockAction& action) {
    uint64_t utc = 0;
    const auto& input = action.time;
    const LocalDateTime local{input.year,input.month,input.day,input.hour,input.minute,0};
    if (!localMinuteUtc(local,action.offset_hours,utc)) return false;
    // Validate before persisting. The persisted time is only the next input hint.
    SettingsStore store;
    store.begin();
    if (!saveTimeZone(action.offset_hours,store)) return false;
    const bool applied = settings_.clock_mode == SystemClockMode::Manual
        ? setManualClockLocal(local) : setGpsModeClockLocalFallback(local);
    if (applied) {
        if (store.available()) store.saveClockHint(input);
        view_.hint = input;
        view_.hint_valid = true;
        view_.acquisition = ClockAcquireState::Idle;
    }
    return applied;
}

bool ModeClockGate::saveTimeZone(int8_t offset_hours, SettingsStore& store) {
    if (offset_hours == settings_.utc_offset_hours) return true;
    Settings changed = settings_;
    changed.utc_offset_hours = offset_hours;
    if (store.available() && !store.save(changed,dataset_)) return false;
    settings_ = changed;
    view_.offset_hours = offset_hours;
    setLocalUtcOffsetHours(offset_hours);
    return true;
}
}
