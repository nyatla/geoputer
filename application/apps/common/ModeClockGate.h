#pragma once
#include "../../Settings.h"
#include "../../task/gps/GpsTask.h"
#include "ModeClockTypes.h"

namespace geoputer {
// The clock gate belongs to the selected boot-mode application. Its GPS task
// remains alive after the gate opens; shutdown is deliberately deferred.
class ModeClockGate {
public:
    bool begin();
    bool startReception();
    bool ready() const;
    bool setLocal(const ModeClockAction& action);
    const ModeClockView& view() const { return view_; }
    const Settings& settings() const { return settings_; }
private:
    Settings settings_ = defaultSettings();
    DatasetId dataset_{};
    ModeClockView view_{};
    GpsTask gps_{};
};
}
