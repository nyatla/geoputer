#pragma once

#include <cstdint>

namespace geoputer {

// Stored in RTC no-init memory. The RTC counter is kept as raw ticks so a
// recalibration during startup cannot change the elapsed-time origin.
struct SystemClockSnapshot {
    uint64_t utc_epoch_ms;
    uint64_t rtc_ticks;
    uint32_t checksum;
    uint32_t magic;

    static constexpr uint32_t Magic = 0x4750434Cu; // GPCL

    static uint32_t checksumFor(uint64_t utc, uint64_t ticks) {
        uint32_t value = 2166136261u;
        for (unsigned i = 0; i < 8; ++i) {
            value = (value ^ static_cast<uint8_t>(utc >> (8u * i))) * 16777619u;
            value = (value ^ static_cast<uint8_t>(ticks >> (8u * i))) * 16777619u;
        }
        return value;
    }

    bool validAt(uint64_t current_ticks) const {
        return magic == Magic && utc_epoch_ms != UINT64_MAX &&
               rtc_ticks <= current_ticks &&
               checksum == checksumFor(utc_epoch_ms, rtc_ticks);
    }
};

} // namespace geoputer
