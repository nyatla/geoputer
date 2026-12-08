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
    explicit ModeClockGate(HardwareSerial& gps_uart) : gps_(gps_uart) {}
    bool begin();
    bool startReception();
    bool startLiveReception(GpsSnapshotSlot& slot);
    bool ready() const;
    bool execute(const ModeClockAction& action);
    bool executeRuntime(const ModeClockAction& action);
    bool cancelAcquisition();
    bool saveSetting(SettingId setting, uint8_t choice);
    bool poll();
    const ModeClockView& view() const { return view_; }
    const Settings& settings() const { return settings_; }
    const DatasetId& dataset() const { return dataset_; }
private:
    bool startGps();
    bool executeAction(const ModeClockAction& action, bool runtime);
    bool setLocal(const ModeClockAction& action, bool runtime);
    bool saveTimeZone(int8_t offset_hours, SettingsStore& store, bool require_save);

    Settings settings_ = defaultSettings();
    DatasetId dataset_{};
    ModeClockView view_{};
    GpsClockSlot gps_clock_{};
    GpsTask gps_;
    uint32_t acquisition_started_ms_ = 0, previous_sequence_ = 0;
    int8_t acquisition_offset_hours_ = 9;
    bool gps_started_ = false;
    bool runtime_acquisition_ = false;
};
}
