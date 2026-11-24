#pragma once
#include <cstdint>

namespace geoputer {
// Call once during setup, before the GPS task can synchronize the clock.
void initializeGpsClock();
// GPS task is the only writer. Readers can be connected in later steps.
bool synchronizeGpsClock(uint64_t utc_epoch_ms);
bool gpsClockUtcNow(uint64_t& utc_epoch_ms);
}
