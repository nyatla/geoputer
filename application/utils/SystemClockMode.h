#pragma once
#include <cstdint>
namespace geoputer {
enum class SystemClockMode : uint8_t { Gps, Manual };
enum class ClockAcquireState : uint8_t { Idle, Waiting, Applied, TimedOut, Unavailable, TimeZoneError };
inline constexpr uint32_t ClockAcquisitionTimeoutMs = 10000;
// Local wall-clock minute entered by the user. Seconds are always zero.
struct ManualClockInput { uint16_t year; uint8_t month, day, hour, minute; };
}
