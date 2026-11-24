#pragma once

#include <cstdint>
#include <limits>

namespace geoputer {

// GPS UTC is anchored to a monotonic timer. Reception loss does not erase the
// clock. The boot path may restore this state from an RTC snapshot.
class GpsClockState {
public:
    bool known() const { return known_; }

    bool synchronize(uint64_t utc_epoch_ms, uint64_t monotonic_us) {
        if (utc_epoch_ms == UINT64_MAX) return false;
        utc_anchor_ms_ = utc_epoch_ms;
        monotonic_anchor_us_ = monotonic_us;
        known_ = true;
        return true;
    }

    bool now(uint64_t monotonic_us, uint64_t& utc_epoch_ms) const {
        if (!known_ || monotonic_us < monotonic_anchor_us_) return false;
        const uint64_t elapsed_ms = (monotonic_us - monotonic_anchor_us_) / 1000;
        if (elapsed_ms > std::numeric_limits<uint64_t>::max() - utc_anchor_ms_) return false;
        utc_epoch_ms = utc_anchor_ms_ + elapsed_ms;
        return true;
    }

private:
    uint64_t utc_anchor_ms_ = 0;
    uint64_t monotonic_anchor_us_ = 0;
    bool known_ = false;
};

} // namespace geoputer
