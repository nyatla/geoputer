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

    static constexpr uint32_t LegacyMagic = 0x4750434Cu;     // GPCL, no source
    static constexpr uint32_t GpsMagic = 0x47504347u;        // GPCG, GPS source
    static constexpr uint32_t UnverifiedMagic = 0x47504355u; // GPCU, manual or unknown source

    static SystemClockSnapshot make(uint64_t utc, uint64_t ticks, bool gps_synchronized) {
        const auto marker = gps_synchronized ? GpsMagic : UnverifiedMagic;
        return {utc, ticks, checksumFor(utc, ticks, marker), marker};
    }

    static uint32_t checksumFor(uint64_t utc, uint64_t ticks, uint32_t marker) {
        uint32_t value = 2166136261u;
        for (unsigned i = 0; i < 8; ++i) {
            value = (value ^ static_cast<uint8_t>(utc >> (8u * i))) * 16777619u;
            value = (value ^ static_cast<uint8_t>(ticks >> (8u * i))) * 16777619u;
        }
        // Keep legacy snapshots readable while protecting the origin marker in new ones.
        return marker == LegacyMagic ? value : value ^ marker;
    }

    bool gpsSynchronized() const { return magic == GpsMagic; }

    bool validAt(uint64_t current_ticks) const {
        return (magic == LegacyMagic || magic == GpsMagic || magic == UnverifiedMagic) &&
               utc_epoch_ms != UINT64_MAX && rtc_ticks <= current_ticks &&
               checksum == checksumFor(utc_epoch_ms, rtc_ticks, magic);
    }
};

static_assert(sizeof(SystemClockSnapshot) == 24, "RTC clock snapshot layout must stay compatible");

} // namespace geoputer
