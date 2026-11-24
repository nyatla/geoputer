#include "GpsClock.h"
#include "GpsClockState.h"
#include "GpsClockSnapshot.h"
#include "ElapsedTime.h"
#include "ShortLock.h"
#ifdef ARDUINO_ARCH_ESP32
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_private/esp_clk.h>
#include <soc/rtc.h>
#endif

namespace geoputer {
namespace {
GpsClockState state;
ShortLock clock_lock;
#ifdef ARDUINO_ARCH_ESP32
RTC_NOINIT_ATTR volatile GpsClockSnapshot retained_clock;

GpsClockSnapshot readRetainedClock() {
    return {retained_clock.utc_epoch_ms, retained_clock.rtc_ticks,
            retained_clock.checksum, retained_clock.magic};
}

void saveRetainedClock(uint64_t utc_epoch_ms, uint64_t rtc_ticks) {
    retained_clock.magic = 0;
    retained_clock.utc_epoch_ms = utc_epoch_ms;
    retained_clock.rtc_ticks = rtc_ticks;
    retained_clock.checksum = GpsClockSnapshot::checksumFor(utc_epoch_ms, rtc_ticks);
    retained_clock.magic = GpsClockSnapshot::Magic;
}

bool rtcKeptRunning(esp_reset_reason_t reason) {
    switch (reason) {
    case ESP_RST_SW:
    case ESP_RST_EXT:
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
    case ESP_RST_DEEPSLEEP:
    case ESP_RST_SDIO:
        return true;
    default: // POWERON, BROWNOUT, UNKNOWN: RTC supply is not trustworthy.
        return false;
    }
}
#endif
}

void initializeGpsClock() {
#ifdef ARDUINO_ARCH_ESP32
    GpsClockState restored;
    uint64_t restored_utc = 0;
    uint64_t restored_ticks = 0;
    if (rtcKeptRunning(esp_reset_reason())) {
        const uint64_t ticks = rtc_time_get();
        const GpsClockSnapshot snapshot = readRetainedClock();
        if (snapshot.validAt(ticks)) {
            const uint64_t elapsed_us = rtc_time_slowclk_to_us(
                ticks - snapshot.rtc_ticks, esp_clk_slowclk_cal_get());
            const uint64_t elapsed_ms = elapsed_us / 1000;
            if (elapsed_ms < UINT64_MAX - snapshot.utc_epoch_ms) {
                restored_utc = snapshot.utc_epoch_ms + elapsed_ms;
                restored_ticks = ticks;
                restored.synchronize(restored_utc, monotonicMicros());
            }
        }
    }
    // A power-on/brownout boot must also invalidate the old no-init contents
    // before a later software reboot can consider them.
    retained_clock.magic = 0;
    if (restored.known()) saveRetainedClock(restored_utc, restored_ticks);
    ShortLock::Guard guard(clock_lock);
    state = restored;
#endif
}

bool synchronizeGpsClock(uint64_t utc_epoch_ms) {
    const uint64_t at = monotonicMicros();
    GpsClockState updated;
    if (!updated.synchronize(utc_epoch_ms, at)) return false;
    ShortLock::Guard guard(clock_lock);
    state = updated;
#ifdef ARDUINO_ARCH_ESP32
    saveRetainedClock(utc_epoch_ms, rtc_time_get());
#endif
    return true;
}

bool gpsClockUtcNow(uint64_t& utc_epoch_ms) {
    const uint64_t at = monotonicMicros();
    GpsClockState current;
    { ShortLock::Guard guard(clock_lock); current = state; }
    return current.now(at, utc_epoch_ms);
}

}
