#include "apps/common/ModeClockGate.h"
#include "task/storage/SettingsStore.h"
#include "utils/SystemClock.h"
#include <cstdio>
#include <stdexcept>

namespace {
using namespace geoputer;
constexpr uint64_t GpsUtc = 1796000000123ULL;
bool store_save_ok = true;
int8_t saved_offset = 9;
int8_t local_offset = 9;
SystemClockMode clock_mode = SystemClockMode::Gps;
uint64_t clock_utc = 0;
unsigned hint_saves = 0;

void check(bool ok, const char* description) {
    if (!ok) throw std::runtime_error(description);
}
}

namespace geoputer {
void GpsTask::run() {}
bool SettingsStore::begin() { return ready_ = true; }
SettingsState SettingsStore::load(Settings& value, DatasetId&) {
    value.clock_mode = SystemClockMode::Manual;
    return SettingsState::Loaded;
}
bool SettingsStore::loadClockHint(ManualClockInput& value) {
    value = {2026,11,26,12,34};
    return true;
}
bool SettingsStore::save(const Settings& value, const DatasetId&) {
    if (!store_save_ok) return false;
    saved_offset = value.utc_offset_hours;
    return true;
}
bool SettingsStore::saveClockHint(const ManualClockInput&) { ++hint_saves; return true; }
void setLocalUtcOffsetHours(int8_t offset) { local_offset = offset; }
void setSystemClockMode(SystemClockMode mode) { clock_mode = mode; }
bool systemClockUtcNow(uint64_t& result) { result = clock_utc; return result != 0; }
bool setManualClockFromGps(uint64_t utc) { clock_utc = utc; return true; }
bool setManualClockLocal(const LocalDateTime&) { return false; }
bool setGpsModeClockLocalFallback(const LocalDateTime&) { return false; }
}

int main() {
    ModeClockGate gate;
    check(gate.begin() && gate.startReception() && !gate.gps_started_ &&
          gate.view().required && gate.view().hint_valid, "manual boot opens the gate with a candidate");
    const ModeClockAction acquire{{},-5,ModeClockCommand::AcquireGps};
    const ModeClockAction cancel{{},0,ModeClockCommand::CancelGps};
    host_tick = 100;
    gate.gps_clock_.publish({GpsUtc,90,1});
    check(gate.execute(acquire) && gate.gps_started_ && gate.view().acquisition==ClockAcquireState::Waiting,
          "manual one-shot starts GPS exactly when requested");
    check(!gate.poll() && !gate.ready(), "sample from before the request is ignored");
    host_tick += ClockAcquisitionTimeoutMs;
    gate.gps_clock_.publish({GpsUtc,host_tick,2});
    check(gate.poll() && gate.view().acquisition==ClockAcquireState::TimedOut && !gate.ready() &&
          local_offset==9 && hint_saves==0, "sample at deadline times out without changing time or settings");

    check(gate.execute(acquire) && gate.execute(cancel), "a retry can be cancelled");
    host_tick += 100;
    gate.gps_clock_.publish({GpsUtc,host_tick,3});
    check(!gate.poll() && !gate.ready() && gate.view().acquisition==ClockAcquireState::Idle,
          "a sample arriving after cancellation cannot set the clock");

    store_save_ok = false;
    check(gate.execute(acquire), "can retry after cancel");
    host_tick += 100;
    gate.gps_clock_.publish({GpsUtc,host_tick,4});
    check(gate.poll() && !gate.ready() && local_offset==9 &&
          gate.view().acquisition==ClockAcquireState::TimeZoneError, "save failure does not set the clock");
    store_save_ok = true;
    check(gate.execute(acquire), "can retry after a settings save failure");
    GpsSnapshot sample{};
    sample.reception = GpsReception::NoFix;
    sample.sample_seq = 5;
    sample.sample_at_ms = host_tick + 200;
    sample.fix.fields = GpsTime;
    sample.fix.utc_epoch_ms = GpsUtc;
    gate.gps_clock_.publish(GpsClockSample::from(sample));
    host_tick += 250;
    check(gate.poll() && gate.view().acquisition==ClockAcquireState::Applied &&
          gate.ready() && clock_utc==GpsUtc+50 && clock_mode==SystemClockMode::Manual &&
          saved_offset==-5 && local_offset==-5 && hint_saves==0 && gate.view().hint.minute==34,
          "fresh time without a fix preserves milliseconds and the manual input candidate");
    std::puts("PASS: one-shot GPS clock gate freshness, timeout, cancellation and UTC adoption");
}
