#pragma once
#include "../../utils/SystemClockMode.h"

namespace geoputer {
struct ModeClockView {
    bool required = false;
    bool waiting_gps = false;
    bool hint_valid = false;
    bool gps_choice = true;
    ManualClockInput hint{};
    int8_t offset_hours = 9;
    ClockAcquireState acquisition = ClockAcquireState::Idle;
};

enum class ModeClockCommand : uint8_t { None, SetLocal, AcquireGps, CancelGps };

struct ModeClockAction {
    ManualClockInput time{};
    int8_t offset_hours = 9;
    ModeClockCommand command = ModeClockCommand::None;
};
}
