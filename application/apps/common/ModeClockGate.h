#pragma once
#include "../../Settings.h"
#include "../../task/gps/GpsTask.h"
#include "ModeClockTypes.h"

namespace geoputer {
class SettingsStore;
// The clock gate belongs to the selected boot-mode application. Its GPS task
// remains alive after the gate opens; shutdown is deliberately deferred.
class ModeClockGate {
public:
    bool begin();
    bool startReception();
    bool ready() const;
    bool execute(const ModeClockAction& action);
    bool poll();
    const ModeClockView& view() const { return view_; }
    const Settings& settings() const { return settings_; }
private:
    bool startGps();
    bool setLocal(const ModeClockAction& action);
    bool saveTimeZone(int8_t offset_hours, SettingsStore& store);

    Settings settings_ = defaultSettings();
    DatasetId dataset_{};
    ModeClockView view_{};
    GpsClockSlot gps_clock_{};
    GpsTask gps_{};
    uint32_t acquisition_started_ms_ = 0, previous_sequence_ = 0;
    int8_t acquisition_offset_hours_ = 9;
    bool gps_started_ = false;
};
}
