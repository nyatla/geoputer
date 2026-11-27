#include "ModeClockGate.h"
#include "../../task/storage/SettingsStore.h"
#include "../../utils/SystemClock.h"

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
    gps_.clockOnly();
    if (gps_.initialize() && gps_.start("ClockGPS",4096,2)) return true;
    // Keep the clock gate usable when the receiver task cannot start.
    view_.waiting_gps = false;
    return false;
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
    const bool have_store = store.begin();
    if (action.offset_hours != settings_.utc_offset_hours) {
        Settings changed = settings_;
        changed.utc_offset_hours = action.offset_hours;
        if (have_store && !store.save(changed,dataset_)) return false;
        settings_ = changed;
    }
    setLocalUtcOffsetHours(action.offset_hours);
    const bool applied = settings_.clock_mode == SystemClockMode::Manual
        ? setManualClockLocal(local) : setGpsModeClockLocalFallback(local);
    if (applied) {
        if (have_store) store.saveClockHint(input);
        view_.hint = input;
        view_.hint_valid = true;
        view_.offset_hours = action.offset_hours;
    }
    return applied;
}
}
