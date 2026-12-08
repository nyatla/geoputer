#include "SystemClock.h"
#include "SystemClockState.h"
#include "SystemClockSnapshot.h"
#include "ElapsedTime.h"
#include "ShortLock.h"
#include <atomic>
#ifdef ARDUINO_ARCH_ESP32
#include <esp_attr.h>
#include <esp_system.h>
#include <esp_private/esp_clk.h>
#include <soc/rtc.h>
#endif

namespace geoputer {
namespace {
SystemClockState state;
ShortLock clock_lock;
std::atomic<int8_t> local_offset_hours{9};
std::atomic<SystemClockMode> clock_mode{SystemClockMode::Gps};
#ifdef ARDUINO_ARCH_ESP32
RTC_NOINIT_ATTR volatile SystemClockSnapshot retained_clock;

SystemClockSnapshot readRetainedClock() {
    return {retained_clock.utc_epoch_ms, retained_clock.rtc_ticks,
            retained_clock.checksum, retained_clock.magic};
}

void saveRetainedClock(uint64_t utc_epoch_ms, uint64_t rtc_ticks) {
    retained_clock.magic = 0;
    retained_clock.utc_epoch_ms = utc_epoch_ms;
    retained_clock.rtc_ticks = rtc_ticks;
    retained_clock.checksum = SystemClockSnapshot::checksumFor(utc_epoch_ms, rtc_ticks);
    retained_clock.magic = SystemClockSnapshot::Magic;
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

void initializeSystemClock() {
#ifdef ARDUINO_ARCH_ESP32
    SystemClockState restored;
    uint64_t restored_utc = 0;
    uint64_t restored_ticks = 0;
    if (rtcKeptRunning(esp_reset_reason())) {
        const uint64_t ticks = rtc_time_get();
        const SystemClockSnapshot snapshot = readRetainedClock();
        if (snapshot.validAt(ticks)) {
            const uint64_t elapsed_us = rtc_time_slowclk_to_us(
                ticks - snapshot.rtc_ticks, esp_clk_slowclk_cal_get());
            const uint64_t elapsed_ms = elapsed_us / 1000;
            if (elapsed_ms < UINT64_MAX - snapshot.utc_epoch_ms) {
                restored_utc = snapshot.utc_epoch_ms + elapsed_ms;
                restored_ticks = ticks;
                restored.synchronize(restored_utc, monotonicMicros(), ClockSource::Rtc);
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

namespace {
bool applyUtc(uint64_t utc_epoch_ms, SystemClockMode expected_mode, ClockSource source) {
    const uint64_t at = monotonicMicros();
    SystemClockState updated;
    if (!updated.synchronize(utc_epoch_ms, at, source)) return false;
    ShortLock::Guard guard(clock_lock);
    if (clock_mode.load(std::memory_order_relaxed) != expected_mode) return false;
    state = updated;
#ifdef ARDUINO_ARCH_ESP32
    saveRetainedClock(utc_epoch_ms, rtc_time_get());
#endif
    return true;
}
}

bool synchronizeGpsClock(uint64_t utc_epoch_ms) {
    return applyUtc(utc_epoch_ms,SystemClockMode::Gps,ClockSource::Gps);
}

void setSystemClockMode(SystemClockMode mode) {
    ShortLock::Guard guard(clock_lock);
    clock_mode.store(mode, std::memory_order_release);
}

SystemClockMode systemClockMode() { return clock_mode.load(std::memory_order_acquire); }

bool setManualClockLocal(const LocalDateTime& local) {
    uint64_t utc = 0;
    if (!localMinuteUtc(local, localUtcOffsetHours(), utc)) return false;
    return applyUtc(utc,SystemClockMode::Manual,ClockSource::Manual);
}

bool setGpsModeClockLocalFallback(const LocalDateTime& local) {
    uint64_t utc = 0;
    if (!localMinuteUtc(local, localUtcOffsetHours(), utc)) return false;
    return applyUtc(utc,SystemClockMode::Gps,ClockSource::Manual);
}

bool setManualClockFromGps(uint64_t utc_epoch_ms) {
    return applyUtc(utc_epoch_ms,SystemClockMode::Manual,ClockSource::Gps);
}

ClockSource systemClockSource() {
    ShortLock::Guard guard(clock_lock);
    return state.source();
}

bool systemClockUtcNow(uint64_t& utc_epoch_ms) {
    SystemClockState current;
    { ShortLock::Guard guard(clock_lock); current = state; }
    // A concurrent GPS update may publish an anchor newer than an earlier timer read.
    return current.now(monotonicMicros(), utc_epoch_ms);
}

void setLocalUtcOffsetHours(int8_t hours) {
    if (hours >= -12 && hours <= 14) local_offset_hours.store(hours, std::memory_order_relaxed);
}
int8_t localUtcOffsetHours() { return local_offset_hours.load(std::memory_order_relaxed); }

}
