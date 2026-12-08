#include "ModeClockGate.h"
#include "../../task/storage/SettingsStore.h"
#include "../../utils/SystemClock.h"
#include "../../utils/SyncClientBase.h"

namespace geoputer {
bool ModeClockGate::begin() {
    view_.phase = StartupPhase::Clock;
    SettingsStore store;
    if (store.begin()) {
        view_.nvs = store.load(settings_,dataset_);
        if (view_.nvs == SettingsState::Invalid) settings_ = defaultSettings();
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

bool ModeClockGate::startLiveReception(GpsSnapshotSlot& slot) {
    if (gps_started_) return false;
    gps_.snapshotTo(slot);
    if (startGps()) return true;
    view_.waiting_gps = false;
    view_.gps_choice = false;
    return false;
}

bool ModeClockGate::startGps() {
    if (!gps_started_) {
        gps_.clockOnly(gps_clock_);
        gps_started_ = gps_.initialize() && gps_.start("ClockGPS",4096,2);
    }
    view_.gps = gps_started_ ? gps_.startupReception() : StartupGps::Error;
    return gps_started_;
}

bool ModeClockGate::execute(const ModeClockAction& action) {
    if (!view_.required || ready()) return false;
    return executeAction(action, false);
}

bool ModeClockGate::executeRuntime(const ModeClockAction& action) {
    if (!ready() || settings_.clock_mode != SystemClockMode::Manual) return false;
    return executeAction(action, true);
}

bool ModeClockGate::cancelAcquisition() {
    if (view_.acquisition != ClockAcquireState::Waiting) return false;
    view_.acquisition = ClockAcquireState::Idle;
    return true;
}

bool ModeClockGate::saveSetting(SettingId setting, uint8_t choice) {
    Settings next = settings_;
    const auto index = static_cast<unsigned>(setting);
    if (choice >= settingChoices(index)) return false;
    if (settingValue(settings_, index) == choice) return true;
    if (!setSettingValue(next, index, choice)) return false;
    SettingsStore store;
    if (!store.begin() || !store.save(next, dataset_)) return false;
    settings_ = next;
    if (setting == SettingId::UtcOffset) {
        view_.offset_hours = settings_.utc_offset_hours;
        setLocalUtcOffsetHours(settings_.utc_offset_hours);
    } else if (setting == SettingId::ClockMode) {
        view_.waiting_gps = settings_.clock_mode == SystemClockMode::Gps;
        setSystemClockMode(settings_.clock_mode);
    }
    return true;
}

bool ModeClockGate::executeAction(const ModeClockAction& action, bool runtime) {
    const bool waiting = view_.acquisition == ClockAcquireState::Waiting;
    switch (action.command) {
        case ModeClockCommand::SetLocal:
            return !waiting && setLocal(action, runtime);
        case ModeClockCommand::AcquireGps:
            if (waiting || settings_.clock_mode != SystemClockMode::Manual ||
                action.offset_hours < -12 || action.offset_hours > 14) return false;
            acquisition_offset_hours_ = action.offset_hours;
            runtime_acquisition_ = runtime;
            previous_sequence_ = gps_clock_.read().sequence;
            acquisition_started_ms_ = taskTimeMs();
            view_.acquisition = startGps() ? ClockAcquireState::Waiting : ClockAcquireState::Unavailable;
            return true;
        case ModeClockCommand::CancelGps:
            return cancelAcquisition();
        case ModeClockCommand::None:
            return false;
    }
    return false;
}

bool ModeClockGate::poll() {
    const auto reception = gps_started_ ? gps_.startupReception() : view_.gps;
    const bool changed = reception != view_.gps;
    view_.gps = reception;
    if (view_.acquisition != ClockAcquireState::Waiting) return changed;
    const auto sample = gps_clock_.read();
    const uint32_t now = taskTimeMs();
    if (sample.follows(acquisition_started_ms_,previous_sequence_) &&
        now - sample.at_ms <= ClockAcquisitionTimeoutMs) {
        if (acquisition_offset_hours_ != settings_.utc_offset_hours) {
            SettingsStore store;
            store.begin();
            if (!saveTimeZone(acquisition_offset_hours_,store,runtime_acquisition_)) {
                view_.acquisition = ClockAcquireState::TimeZoneError;
                return true;
            }
        }
        if (setManualClockFromGps(sample.utc_ms + (taskTimeMs() - sample.at_ms))) {
            view_.acquisition = ClockAcquireState::Applied;
            return true;
        }
    }
    if (now - acquisition_started_ms_ < ClockAcquisitionTimeoutMs) return changed;
    view_.acquisition = ClockAcquireState::TimedOut;
    return true;
}

bool ModeClockGate::ready() const {
    uint64_t utc = 0;
    return systemClockUtcNow(utc);
}

bool ModeClockGate::setLocal(const ModeClockAction& action, bool runtime) {
    uint64_t utc = 0;
    const auto& input = action.time;
    const LocalDateTime local{input.year,input.month,input.day,input.hour,input.minute,0};
    if (!localMinuteUtc(local,action.offset_hours,utc)) return false;
    // Validate before persisting. The persisted time is only the next input hint.
    SettingsStore store;
    store.begin();
    if (!saveTimeZone(action.offset_hours,store,runtime)) return false;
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

bool ModeClockGate::saveTimeZone(int8_t offset_hours, SettingsStore& store, bool require_save) {
    if (offset_hours == settings_.utc_offset_hours) return true;
    Settings changed = settings_;
    changed.utc_offset_hours = offset_hours;
    if (store.available() ? !store.save(changed,dataset_) : require_save) return false;
    settings_ = changed;
    view_.offset_hours = offset_hours;
    setLocalUtcOffsetHours(offset_hours);
    return true;
}
}
