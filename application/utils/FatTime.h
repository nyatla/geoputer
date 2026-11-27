#pragma once
#include "../task/gps/GpsTime.h"

namespace geoputer {
// FAT has no timezone field. The value is the local wall time at the operation.
inline constexpr uint32_t FatUnknownTime = (1u << 21) | (1u << 16); // 1980-01-01 00:00:00
inline uint32_t fatLocalTime(uint64_t utc_ms, int8_t offset_hours) {
    LocalDateTime time{};
    if (!localDateTime(utc_ms, offset_hours, time) || time.year < 1980 || time.year > 2107)
        return FatUnknownTime;
    return ((time.year - 1980u) << 25) | (time.month << 21) | (time.day << 16) |
           (time.hour << 11) | (time.minute << 5) | (time.second / 2);
}
} // namespace geoputer
