#pragma once

#include <cstdint>

namespace geoputer {

enum class StartupPhase : uint8_t { Running, Hardware, Clock, Checks, Complete };
enum class StartupGps : uint8_t { NotUsed, Starting, UartReady, Receiving, NoData, Error };
enum class ClockSource : uint8_t { Unknown, Rtc, Gps, Manual };

struct StartupDisplay {
    uint64_t utc = UINT64_MAX;
    const char* board = "GEOPUTER";
    ClockSource source = ClockSource::Unknown;
    int8_t offset_hours = 0;
    bool keyboard_ready = false;
};

} // namespace geoputer
