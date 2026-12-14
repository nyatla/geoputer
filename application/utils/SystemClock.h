#pragma once
#include <cstdint>
#include "CivilTime.h"
#include "SystemClockMode.h"
#include "../StartupTypes.h"

namespace geoputer {
// Clock state is shared by all modes. The synchronization mode is persisted
// separately in Settings; the current time itself is not persisted in NVS.
void initializeSystemClock();
void setSystemClockMode(SystemClockMode mode);
SystemClockMode systemClockMode();
// GPS updates are ignored in manual mode. Manual time is always a local minute,
// converted to UTC at confirmation; seconds are set to zero.
bool synchronizeGpsClock(uint64_t utc_epoch_ms);
bool setManualClockLocal(const LocalDateTime& local);
// Boot fallback while GPS synchronization remains enabled.
bool setGpsModeClockLocalFallback(const LocalDateTime& local);
// Explicit one-shot GPS adoption from the manual clock screen; keeps Manual mode.
bool setManualClockFromGps(uint64_t utc_epoch_ms);
struct SystemClockReading {
    uint64_t utc_epoch_ms = 0;
    ClockSource source = ClockSource::Unknown;
    bool gps_synchronized = false;
    bool known() const { return source != ClockSource::Unknown; }
};
SystemClockReading readSystemClock();
bool systemClockUtcNow(uint64_t& utc_epoch_ms);
// Fixed local offset used only at presentation and FAT metadata boundaries.
void setLocalUtcOffsetHours(int8_t hours);
int8_t localUtcOffsetHours();
}
