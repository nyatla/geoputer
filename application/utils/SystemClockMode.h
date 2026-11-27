#pragma once
#include <cstdint>
namespace geoputer {
enum class SystemClockMode : uint8_t { Gps, Manual };
// Local wall-clock minute entered by the user. Seconds are always zero.
struct ManualClockInput { uint16_t year; uint8_t month, day, hour, minute; };
}
