#pragma once
#include <cstdint>

namespace geoputer {
inline bool leapYear(unsigned year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }
inline unsigned monthDays(unsigned year, unsigned month) {
    constexpr unsigned days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return month >= 1 && month <= 12 ? days[month - 1] + (month == 2 && leapYear(year)) : 0;
}
struct LocalDateTime { unsigned year, month, day, hour, minute, second; };
inline bool localMinuteUtc(const LocalDateTime& local, int8_t offset_hours, uint64_t& utc_ms) {
    if (local.year < 1980 || local.year > 2107 || local.month < 1 ||
        local.day < 1 || local.day > monthDays(local.year, local.month) ||
        local.hour > 23 || local.minute > 59 || offset_hours < -12 || offset_hours > 14) return false;
    uint64_t days = local.day - 1;
    for (unsigned y = 1970; y < local.year; ++y) days += leapYear(y) ? 366 : 365;
    for (unsigned m = 1; m < local.month; ++m) days += monthDays(local.year, m);
    const int64_t local_ms = static_cast<int64_t>((days * 86400ull + local.hour * 3600u + local.minute * 60u) * 1000ull);
    const int64_t utc = local_ms - int64_t(offset_hours) * 3600000;
    if (utc < 0) return false;
    utc_ms = static_cast<uint64_t>(utc);
    return true;
}
inline bool localDateTime(uint64_t utc_ms, int8_t offset_hours, LocalDateTime& out) {
    if (utc_ms == UINT64_MAX || offset_hours < -12 || offset_hours > 14 ||
        utc_ms / 86400000ull >= 2932897) return false;
    const int64_t local = static_cast<int64_t>(utc_ms / 1000) + int64_t(offset_hours) * 3600;
    if (local < 0) return false;
    uint64_t days = static_cast<uint64_t>(local) / 86400;
    unsigned year = 1970, month = 1;
    while (year <= 9999 && days >= (leapYear(year) ? 366u : 365u)) { days -= leapYear(year) ? 366 : 365; ++year; }
    if (year > 9999) return false;
    while (days >= monthDays(year, month)) { days -= monthDays(year, month); ++month; }
    const unsigned seconds = static_cast<unsigned>(local % 86400);
    out = {year, month, static_cast<unsigned>(days + 1), seconds / 3600, seconds / 60 % 60, seconds % 60};
    return true;
}
}
