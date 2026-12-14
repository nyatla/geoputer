#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace geoputer {

// Formatting snapshot of the shared system clock; this object does not run a clock.
class DisplayClock {
public:
    bool known() const { return known_; }
    bool showSyncWarning() const { return known_ && !gps_synchronized_; }
    uint64_t utc() const { return utc_epoch_ms_; }
    void setOffsetHours(int8_t hours) { utc_offset_hours_ = hours; }

    void setUtc(bool known, uint64_t utc_epoch_ms, bool gps_synchronized = true) {
        known_ = known && utc_epoch_ms != UINT64_MAX;
        gps_synchronized_ = gps_synchronized;
        utc_epoch_ms_ = known_ ? utc_epoch_ms : 0;
    }

    uint32_t secondsLocal() const {
        if (!known_) return UINT32_MAX;
        int32_t seconds = static_cast<int32_t>((utc_epoch_ms_ / 1000u) % 86400u) + int32_t(utc_offset_hours_) * 3600;
        if (seconds < 0) seconds += 86400;
        if (seconds >= 86400) seconds -= 86400;
        return static_cast<uint32_t>(seconds);
    }

    void format(char* out, size_t size) const {
        if (!known_) { std::snprintf(out, size, "--:--:--"); return; }
        const auto seconds = secondsLocal();
        std::snprintf(out, size, "%02u:%02u:%02u", static_cast<unsigned>(seconds / 3600u % 24u),
                      static_cast<unsigned>(seconds / 60u % 60u), static_cast<unsigned>(seconds % 60u));
    }

private:
    uint64_t utc_epoch_ms_ = 0;
    bool known_ = false;
    bool gps_synchronized_ = false;
    int8_t utc_offset_hours_ = 9;
};

}  // namespace geoputer
