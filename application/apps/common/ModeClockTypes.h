#pragma once
#include "../../utils/SystemClockMode.h"

namespace geoputer {
struct ModeClockView {
    bool required = false;
    bool waiting_gps = false;
    bool hint_valid = false;
    ManualClockInput hint{};
    int8_t offset_hours = 9;
};

struct ModeClockAction {
    ManualClockInput time{};
    int8_t offset_hours = 9;
};
}
