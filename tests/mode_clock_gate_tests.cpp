#include <HardwareSerial.h>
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
unsigned settings_saves = 0;
bool kept_dataset = false;

void check(bool ok, const char* description) {
    if (!ok) throw std::runtime_error(description);
}
}

namespace geoputer {
void GpsTask::run() {}
bool SettingsStore::begin() { return ready_ = true; }
SettingsState SettingsStore::load(Settings& value, DatasetId& id) {
    value.clock_mode = SystemClockMode::Manual;
    value.dataset = 1;
    id.assign("jp-n03-y2026-1");
    std::strcpy(value.wordbook_language,"en");
    return SettingsState::Loaded;
}
bool SettingsStore::loadClockHint(ManualClockInput& value) {
    value = {2026,11,26,12,34};
    return true;
}
bool SettingsStore::save(const Settings& value, const DatasetId& id) {
    ++settings_saves;
    if (!store_save_ok) return false;
    saved_offset = value.utc_offset_hours;
    kept_dataset = value.dataset && id.view()=="jp-n03-y2026-1" && std::strcmp(value.wordbook_language,"en")==0;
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
    ModeClockGate gate(Serial1);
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

    const auto previous_saves = settings_saves;
    check(gate.saveSetting(SettingId::Brightness,defaultSettings().brightness) &&
          settings_saves==previous_saves,"unchanged value does not write NVS");
    store_save_ok = false;
    check(!gate.saveSetting(SettingId::UtcOffset,3) && local_offset==-5 &&
          gate.settings().utc_offset_hours==-5,"failed save leaves the live setting alone");
    store_save_ok = true;
    check(gate.saveSetting(SettingId::UtcOffset,3) && local_offset==-9 && kept_dataset,
          "successful save applies the offset and preserves the selected dataset and Wordbook");
    check(!gate.execute(acquire) && gate.executeRuntime(acquire) && gate.executeRuntime(cancel),
          "a resolved boot clock only accepts further one-shot requests through runtime settings");
    const auto before_recording = clock_utc;
    const auto before_acquire_saves = settings_saves;
    check(gate.executeRuntime(acquire) && gate.cancelAcquisition() && !gate.cancelAcquisition(),
          "starting a log can cancel a pending runtime acquisition once");
    host_tick += 100;
    gate.gps_clock_.publish({GpsUtc + 60000,host_tick,6});
    check(!gate.poll() && gate.view().acquisition==ClockAcquireState::Idle &&
          clock_utc==before_recording && settings_saves==before_acquire_saves,
          "GPS time delivered after the logger cancels must not change system time or timezone");
    check(gate.saveSetting(SettingId::ClockMode,0) && clock_mode==SystemClockMode::Gps &&
          !gate.executeRuntime(acquire),"automatic synchronization disables manual clock operations");
    std::puts("PASS: clock gate acquisition, runtime settings and dataset preservation");
}
