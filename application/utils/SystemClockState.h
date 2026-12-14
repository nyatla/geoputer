#pragma once

#include <cstdint>
#include <limits>
#include "../StartupTypes.h"

namespace geoputer {

// UTC from GPS or manual entry is anchored to a monotonic timer. Reception
// loss does not erase the clock. Boot may restore an RTC snapshot.
class SystemClockState {
public:
    bool known() const { return source_ != ClockSource::Unknown; }

    ClockSource source() const { return source_; }
    bool gpsSynchronized() const { return gps_synchronized_; }

    bool synchronize(uint64_t utc_epoch_ms, uint64_t monotonic_us, ClockSource source = ClockSource::Gps) {
        return anchor(utc_epoch_ms, monotonic_us, source, source == ClockSource::Gps);
    }

    bool restore(uint64_t utc_epoch_ms, uint64_t monotonic_us, bool gps_synchronized) {
        return anchor(utc_epoch_ms, monotonic_us, ClockSource::Rtc, gps_synchronized);
    }

    bool now(uint64_t monotonic_us, uint64_t& utc_epoch_ms) const {
        if (!known() || monotonic_us < monotonic_anchor_us_) return false;
        const uint64_t elapsed_ms = (monotonic_us - monotonic_anchor_us_) / 1000;
        if (elapsed_ms > std::numeric_limits<uint64_t>::max() - utc_anchor_ms_) return false;
        utc_epoch_ms = utc_anchor_ms_ + elapsed_ms;
        return true;
    }

private:
    bool anchor(uint64_t utc_epoch_ms, uint64_t monotonic_us, ClockSource source, bool gps_synchronized) {
        if (utc_epoch_ms == UINT64_MAX) return false;
        utc_anchor_ms_ = utc_epoch_ms;
        monotonic_anchor_us_ = monotonic_us;
        source_ = source;
        gps_synchronized_ = gps_synchronized;
        return true;
    }

    uint64_t utc_anchor_ms_ = 0;
    uint64_t monotonic_anchor_us_ = 0;
    ClockSource source_ = ClockSource::Unknown;
    bool gps_synchronized_ = false;
};

} // namespace geoputer
