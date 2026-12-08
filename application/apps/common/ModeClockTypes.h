#pragma once
#include "../../utils/SystemClockMode.h"
#include "../../StartupTypes.h"
#include "../../task/storage/StorageBaseTypes.h"

namespace geoputer {
struct ModeClockView {
    bool required : 1;
    bool waiting_gps : 1;
    bool hint_valid : 1;
    bool gps_choice : 1;
    bool tasks_ready : 1;
    StartupPhase phase = StartupPhase::Running;
    StartupGps gps = StartupGps::NotUsed;
    SettingsState nvs = SettingsState::Unavailable;

    ModeClockView() : required(false), waiting_gps(false), hint_valid(false), gps_choice(true), tasks_ready(false) {}
    ManualClockInput hint{};
    int8_t offset_hours = 9;
    ClockAcquireState acquisition = ClockAcquireState::Idle;
};

static_assert(sizeof(ModeClockView) == 12, "Keep the existing clock view size");

enum class ModeClockCommand : uint8_t { None, SetLocal, AcquireGps, CancelGps };

struct ModeClockAction {
    ManualClockInput time{};
    int8_t offset_hours = 9;
    ModeClockCommand command = ModeClockCommand::None;
};
}
