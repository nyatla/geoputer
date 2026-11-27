#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "../../utils/CivilTime.h"

namespace geoputer {
inline bool nmeaEpochMs(const char* date, uint32_t utc_ms, uint64_t& out) {
    if (std::strlen(date) != 6 || utc_ms >= 86400000) return false;
    for (unsigned i = 0; i < 6; ++i) if (date[i] < '0' || date[i] > '9') return false;
    const unsigned day = (date[0]-'0')*10 + date[1]-'0';
    const unsigned month = (date[2]-'0')*10 + date[3]-'0';
    const unsigned yy = (date[4]-'0')*10 + date[5]-'0';
    const unsigned year = yy >= 80 ? 1900 + yy : 2000 + yy;
    if (!day || day > monthDays(year, month)) return false;
    uint64_t days = day - 1;
    for (unsigned y = 1970; y < year; ++y) days += leapYear(y) ? 366 : 365;
    for (unsigned m = 1; m < month; ++m) days += monthDays(year, m);
    out = days * 86400000ull + utc_ms;
    return true;
}
inline bool formatLocalFilenameTime(uint64_t utc_ms, int8_t offset_hours, char* out, size_t size) {
    LocalDateTime local{};
    if (!localDateTime(utc_ms, offset_hours, local) || size < 16) return false;
    std::snprintf(out, size, "%04u%02u%02u_%02u%02u%02u", local.year, local.month, local.day,
                  local.hour, local.minute, local.second);
    return true;
}
}  // namespace geoputer
