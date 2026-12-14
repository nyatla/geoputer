#include "utils/SystemClock.h"
#include <chrono>
#include <cstdio>

namespace {
constexpr uint64_t InitialUtc = 1700000000000;
constexpr uint64_t CorrectedUtc = InitialUtc + 1;
int64_t monotonic_us = 1000;
bool correct_on_read = false;
bool corrected = false;
}

std::chrono::steady_clock::time_point std::chrono::steady_clock::now() noexcept {
    const auto sampled = monotonic_us;
    if (correct_on_read) {
        // Publish a newer anchor while the original timer read is in flight.
        correct_on_read = false;
        monotonic_us += 1000;
        corrected = geoputer::synchronizeGpsClock(CorrectedUtc);
    }
    return time_point(duration_cast<duration>(microseconds(sampled)));
}

int main() {
    using namespace geoputer;
    uint64_t utc = 0;
    if (!synchronizeGpsClock(InitialUtc)) return 1;
    correct_on_read = true;
    if (!systemClockUtcNow(utc) || !corrected || utc != InitialUtc) return 2;
    if (!systemClockUtcNow(utc) || utc != CorrectedUtc) return 3;
    setSystemClockMode(SystemClockMode::Manual);
    const LocalDateTime local{2026, 12, 13, 9, 30, 0};
    if (!setManualClockLocal(local)) return 4;
    auto reading = readSystemClock();
    if (!reading.known() || reading.gps_synchronized || reading.source != ClockSource::Manual) return 5;
    if (synchronizeGpsClock(CorrectedUtc) || readSystemClock().gps_synchronized) return 6;
    if (!setManualClockFromGps(CorrectedUtc)) return 7;
    reading = readSystemClock();
    if (!reading.gps_synchronized || reading.source != ClockSource::Gps ||
        systemClockMode() != SystemClockMode::Manual) return 8;
    setSystemClockMode(SystemClockMode::Gps);
    if (!setGpsModeClockLocalFallback(local)) return 9;
    correct_on_read = true;
    reading = readSystemClock();
    if (reading.source != ClockSource::Manual || reading.gps_synchronized || !readSystemClock().gps_synchronized) return 10;
    std::puts("PASS: UTC and provenance stay consistent across GPS correction and manual clock adoption");
}
