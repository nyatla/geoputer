#include <cstring>
#include <stdexcept>
#include "task/ui/GpsUiModel.h"
#include "utils/SystemClockState.h"
#include "utils/SystemClockSnapshot.h"
#include "utils/FatTime.h"

using namespace geoputer;
namespace {
void check(bool value, const char* detail) { if (!value) throw std::runtime_error(detail); }
void text(const DisplayClock& clock, const char* expected) {
    char value[9];
    clock.format(value, sizeof(value));
    check(std::strcmp(value, expected) == 0, "clock displays expected JST time");
}
}

void testClock() {
    check(fatLocalTime(UINT64_MAX,9)==FatUnknownTime,"unknown FAT time has a stable sentinel");
    check(fatLocalTime(0,9)==FatUnknownTime,"pre-1980 FAT time has a stable sentinel");
    uint64_t fat_utc=0;
    check(nmeaEpochMs("010180", 0, fat_utc),"FAT boundary date parses");
    check(fatLocalTime(fat_utc,0)==FatUnknownTime,"FAT minimum is 1980-01-01");
    check(fatLocalTime(fat_utc+3000,9)==(((1u)<<21)|((1u)<<16)|(9u<<11)|(3u/2)),
          "FAT stores local wall time with two-second precision");
    SystemClockState system;
    uint64_t utc = 0;
    check(!system.known() && !system.now(0, utc), "boot clock remains unknown before GPS time");
    constexpr uint64_t utc_start = 1789309921000ull;
    check(system.synchronize(utc_start, 1000000) && system.now(3500000, utc) && utc == utc_start + 2500,
          "valid GPS UTC advances by the monotonic elapsed time");
    check(!system.synchronize(UINT64_MAX, 4000000) && system.now(4500000, utc) && utc == utc_start + 3500,
          "invalid GPS sample cannot discard an established clock");
    check(system.synchronize(utc_start + 10000, 5000000) && system.now(6000000, utc) && utc == utc_start + 11000,
          "later GPS time corrects the clock");
    auto retained = SystemClockSnapshot::make(utc_start, 1200, true);
    check(retained.validAt(1400) && retained.gpsSynchronized(),
          "RTC retains GPS provenance with a forward-running counter");
    check(system.restore(utc_start, 3000000, retained.gpsSynchronized()) &&
          system.source() == ClockSource::Rtc && system.gpsSynchronized(), "GPS time remains verified across RTC restore");
    check(!retained.validAt(1199), "reset RTC counter rejects the old snapshot");
    retained.utc_epoch_ms++;
    check(!retained.validAt(1400), "damaged RTC snapshot is rejected");
    retained.utc_epoch_ms--;
    retained.magic = 0;
    check(!retained.validAt(1400), "incomplete RTC snapshot is rejected");
    const auto manual_snapshot = SystemClockSnapshot::make(utc_start, 1200, false);
    check(manual_snapshot.validAt(1400) && !manual_snapshot.gpsSynchronized() &&
          system.restore(utc_start, 3000000, manual_snapshot.gpsSynchronized()) && !system.gpsSynchronized(),
          "restoring a manually entered RTC clock keeps it unverified");
    auto damaged_origin = manual_snapshot;
    damaged_origin.magic = SystemClockSnapshot::GpsMagic;
    check(!damaged_origin.validAt(1400), "provenance is covered by the RTC checksum");
    constexpr auto old_marker = SystemClockSnapshot::LegacyMagic;
    const SystemClockSnapshot legacy{utc_start, 1200, SystemClockSnapshot::checksumFor(utc_start, 1200, old_marker), old_marker};
    check(legacy.validAt(1400) && !legacy.gpsSynchronized(), "legacy RTC time is usable with unknown provenance");

    LocalDateTime manual{2026,11,26,10,45,52};
    uint64_t manual_utc=0;
    check(localMinuteUtc(manual,9,manual_utc),"manual local time converts to UTC");
    LocalDateTime roundtrip{};
    check(localDateTime(manual_utc,9,roundtrip) && roundtrip.year==2026 &&
          roundtrip.month==11 && roundtrip.day==26 && roundtrip.hour==10 &&
          roundtrip.minute==45 && roundtrip.second==0,"manual input always starts at second zero");
    manual={2025,2,29,12,0,0};
    check(!localMinuteUtc(manual,9,manual_utc),"invalid manual calendar date is rejected");

    DisplayClock clock;
    text(clock, "--:--:--");
    clock.setUtc(false, 0);
    text(clock, "--:--:--");
    clock.setUtc(true, 0);
    text(clock, "09:00:00");
    clock.setUtc(true, 1000); text(clock, "09:00:01");
    clock.setUtc(true, 1000, false);
    check(clock.showSyncWarning(), "a valid unverified clock displays a warning");
    text(clock, "09:00:01");
    clock.setUtc(true, 1000, true);
    check(!clock.showSyncWarning(), "GPS adoption clears the warning");
    clock.setUtc(false, 0, false);
    check(!clock.showSyncWarning(), "an unset clock displays only the time placeholder");
    clock.setUtc(true, 50000); text(clock, "09:00:50");
    clock.setOffsetHours(-5);text(clock,"19:00:50");
    clock.setOffsetHours(14);text(clock,"14:00:50");
    clock.setOffsetHours(9);

    DisplayClock midnight;
    midnight.setUtc(true, 15u * 3600000u - 500u);
    text(midnight, "23:59:59");
    midnight.setUtc(true, 15u * 3600000u); text(midnight, "00:00:00");

    GpsUiModel ui;
    ui.tick(1000);
    UiData screen_data{};
    SetUiScreen command{};
    command.data = screen_data;
    command.screen = ScreenId::LivePlace;
    command.mode = DisplayMode::View;
    command.generation = 1;
    screen_data.settings = defaultSettings();
    screen_data.gps.fix.utc_ms = 12345;
    ui.setScreen(command);
    check(!ui.clock().known(), "UI does not infer clock state from GPS content");
    ui.setClockUtc(true, 10000);
    text(ui.clock(), "09:00:10");
    screen_data.settings.utc_offset_hours=-5;
    screen_data.revision=1;
    ui.updateContent({DisplayMode::View,1,screen_data,0,ActionResult::None});
    text(ui.clock(),"19:00:10");
    screen_data.settings.utc_offset_hours=9;
    screen_data.revision=2;
    ui.updateContent({DisplayMode::View,1,screen_data,0,ActionResult::None});
    ui.takeRedraw();
    ui.tick(1999);
    check(!ui.takeRedraw(), "clock does not redraw between second boundaries");
    ui.setClockUtc(true, 10999);
    check(!ui.takeRedraw(), "subsecond clock change does not redraw");
    ui.tick(2000);
    ui.setClockUtc(true, 11000);
    check(ui.takeRedraw() && !ui.notificationPending(), "clock redraw does not generate user-action notifications");
    text(ui.clock(), "09:00:11");
    UiData update_data = screen_data;
    update_data.gps.fix = {};
    UpdateUiContent update{DisplayMode::View, 1, update_data, 0, ActionResult::None};
    ui.updateContent(update);
    ui.setClockUtc(true, 12000); text(ui.clock(), "09:00:12");

    command.screen = ScreenId::Settings;
    command.generation = 2;
    ui.setScreen(command);
    ui.takeRedraw();
    ui.setClockUtc(true, 13000);ui.tick(4000);
    check(!ui.takeRedraw(), "Settings has no screen-name overlay or clock redraw");
    ui.setClockUtc(true, 13500);ui.tick(4500);
    check(!ui.takeRedraw(), "hidden clock does not trigger Settings redraws");
    command.screen = ScreenId::LivePlace;
    command.mode = DisplayMode::Background;
    command.generation = 3;
    ui.setScreen(command);
    ui.takeRedraw();
    ui.setClockUtc(true, 14000);ui.tick(5000);
    check(!ui.takeRedraw(), "sleeping screen does not redraw every clock second");
    command.mode = DisplayMode::View;
    command.generation = 4;
    ui.setScreen(command);
    text(ui.clock(), "09:00:14");
    ui.setClockUtc(false, 0);text(ui.clock(), "--:--:--");
    GpsUiModel log_ui;
    UiData log_data{};
    SetUiScreen log_screen{};log_screen.screen=ScreenId::LogPoint;log_screen.mode=DisplayMode::View;log_screen.generation=1;
    log_data.settings=defaultSettings();log_data.gps.fix={35,140,10000,true};
    log_data.editBrowse().map_mode=true;
    log_screen.data = log_data;
    log_ui.setScreen(log_screen);log_ui.takeRedraw();log_ui.setClockUtc(true, 1000);log_ui.tick(1000);
    check(!log_ui.takeRedraw(),"log map hides wall clock and does not redraw on second boundaries");

    GpsUiModel manual_ui;
    UiData prompt_data{};
    SetUiScreen prompt{};prompt.data=prompt_data;prompt.screen=ScreenId::Settings;prompt.mode=DisplayMode::View;
    prompt.generation=1;prompt_data.settings=defaultSettings();
    prompt_data.settings.clock_mode=SystemClockMode::Manual;
    prompt_data.boot.complete=true;
    prompt.clock_required=true;
    prompt_data.storage.clock_hint_valid=true;
    prompt_data.storage.clock_hint={2024,5,6,7,8};
    check(manual_ui.setScreen(prompt)==OperationStatus::Ok &&
          manual_ui.snapshot().page==SettingsPage::Clock && manual_ui.clockPrompt() &&
          manual_ui.clockInput().year==2024 && manual_ui.clockInput().minute==8 &&
          manual_ui.clockOffsetHours()==9,
          "manual boot opens the last confirmed input as a candidate without setting the clock");
    manual_ui.keyPressed(UiKey::GpsControl,89);
    check(manual_ui.dialog().kind()==DialogKind::None &&
          manual_ui.snapshot().action.kind==ActionKind::None,
          "G cannot open GPS controls during clock input");
    for(unsigned i=0;i<manual_ui.shortcutGuide().size();++i)
        check(manual_ui.shortcutGuide()[i].key!=UiKey::GpsControl,
              "clock input does not advertise G");
    manual_ui.keyPressed(UiKey::Escape,89);
    manual_ui.keyPressed(UiKey::OpenSettings,89);
    check(manual_ui.snapshot().page==SettingsPage::Clock &&
          manual_ui.snapshot().action.kind==ActionKind::None,
          "mandatory manual input cannot open settings before the clock is established");
    manual_ui.keyPressed(UiKey::Right,90);
    check(manual_ui.clockOffsetHours()==10 && prompt_data.settings.utc_offset_hours==9,
          "clock page edits a local time-zone candidate without changing saved settings");
    for(unsigned i=0;i<4;++i)manual_ui.keyPressed(UiKey::Down,100+i);
    manual_ui.keyPressed(UiKey::Enter,110);
    const auto entered=manual_ui.snapshot().action;
    check(entered.kind==ActionKind::SetClock &&
          entered.clock_offset_hours==10 &&
          entered.clock_input.hour==7 && entered.clock_input.minute==8,
          "clock confirmation returns local date, minute and time zone to App");
    check(manual_ui.setScreen({ScreenId::Boot,DisplayMode::View,2,prompt_data,
          entered.action_id,ActionResult::Applied})==OperationStatus::Ok,
          "successful manual entry lets App return to the boot sequence");

    GpsUiModel gps_entry;
    auto regular_clock=prompt;
    regular_clock.clock_required=false;
    check(gps_entry.setScreen(regular_clock)==OperationStatus::Ok,"GPS time acquisition starts from the clock page");
    gps_entry.keyPressed(UiKey::Enter,115);
    for(unsigned i=0;i<OperationRowCount-1;++i)gps_entry.keyPressed(UiKey::Down,116+i);
    gps_entry.keyPressed(UiKey::Enter,125);
    check(gps_entry.snapshot().page==SettingsPage::Clock,
          "normal settings opens the clock page outside the startup gate");
    gps_entry.keyPressed(UiKey::Escape,126);
    check(gps_entry.snapshot().page==SettingsPage::Operation &&
          gps_entry.snapshot().action.kind==ActionKind::None,"leaving unchanged does not reset the running clock");
    gps_entry.keyPressed(UiKey::Enter,127);
    gps_entry.keyPressed(UiKey::Right,128);
    gps_entry.keyPressed(UiKey::Down,129);
    gps_entry.keyPressed(UiKey::Right,130);
    gps_entry.keyPressed(UiKey::Back,131);
    const auto manual_change=gps_entry.snapshot().action;
    check(manual_change.kind==ActionKind::SetClock && manual_change.clock_input.year==2025 &&
          manual_change.clock_offset_hours==10 && gps_entry.snapshot().page==SettingsPage::Clock,
          "leaving with changes submits the date and zone and waits for App");
    prompt_data.settings.utc_offset_hours=10;++prompt_data.revision;
    gps_entry.updateContent({DisplayMode::View,1,prompt_data,manual_change.action_id,ActionResult::Applied});
    gps_entry.keyPressed(UiKey::Escape,132);
    check(gps_entry.snapshot().page==SettingsPage::Root && !gps_entry.resultNotice(),
          "a zone saved by the clock editor does not produce a second Operation notice");
    gps_entry.keyPressed(UiKey::Enter,133);
    for(unsigned i=0;i<OperationRowCount-1;++i)gps_entry.keyPressed(UiKey::Down,134+i);
    gps_entry.keyPressed(UiKey::Enter,142);
    for(unsigned i=0;i<5;++i)gps_entry.keyPressed(UiKey::Down,143+i);
    check(gps_entry.snapshot().selected_setting==ClockEditor::GpsRow,
          "regular clock editing ends at the GPS action");
    gps_entry.keyPressed(UiKey::Enter,130);
    const auto acquire=gps_entry.snapshot().action;
    check(acquire.kind==ActionKind::AcquireGpsClock,
          "GPS clock row asks App for a one-shot acquisition");
    prompt_data.clock_acquire=ClockAcquireState::Waiting;++prompt_data.revision;
    gps_entry.updateContent({DisplayMode::View,1,prompt_data,acquire.action_id,ActionResult::Applied});
    check(gps_entry.snapshot().page==SettingsPage::Clock,"acquisition waits on the clock page");
    prompt_data.clock_acquire=ClockAcquireState::Applied;++prompt_data.revision;
    gps_entry.updateContent({DisplayMode::View,1,prompt_data,0,ActionResult::None});
    check(gps_entry.snapshot().page==SettingsPage::Operation,
          "successful one-shot GPS time closes regular clock input");

    GpsUiModel boot_wait;
    prompt_data.settings.clock_mode=SystemClockMode::Gps;
    prompt_data.clock_acquire=ClockAcquireState::Idle;
    prompt_data.boot.complete=false;
    prompt_data.boot.clock_waiting=true;
    check(boot_wait.setScreen({ScreenId::Boot,DisplayMode::View,1,prompt_data,0,ActionResult::None})==OperationStatus::Ok,
          "automatic GPS time waits on the Boot screen");
    boot_wait.keyPressed(UiKey::Enter,200);
    const auto fallback=boot_wait.snapshot().action;
    check(fallback.kind==ActionKind::BootClock && fallback.target==ScreenId::Settings &&
          boot_wait.setScreen({ScreenId::Settings,DisplayMode::View,2,prompt_data,fallback.action_id,ActionResult::Applied,true})==OperationStatus::Ok &&
          boot_wait.snapshot().page==SettingsPage::Clock && boot_wait.clockPrompt(),
          "Enter requests time entry without unlocking Settings");
    for(unsigned i=0;i<4;++i)boot_wait.keyPressed(UiKey::Down,210+i);
    boot_wait.keyPressed(UiKey::Enter,220);
    check(boot_wait.snapshot().action.kind==ActionKind::SetClock &&
          boot_wait.snapshot().action.clock_gps_fallback,
          "fallback setting keeps GPS synchronization selected");
    GpsUiModel waiting_back;
    check(waiting_back.setScreen(prompt)==OperationStatus::Ok &&
          waiting_back.snapshot().page==SettingsPage::Clock,"GPS fallback form initializes");
    waiting_back.keyPressed(UiKey::OpenSettings,232);
    check(waiting_back.snapshot().page==SettingsPage::Clock,
          "fallback does not open settings before the clock is established");
    for(unsigned i=0;i<waiting_back.shortcutGuide().size();++i)
        check(waiting_back.shortcutGuide()[i].key!=UiKey::OpenSettings,
              "GPS waiting does not advertise the settings shortcut");
    waiting_back.keyPressed(UiKey::GpsControl,232);
    check(waiting_back.dialog().kind()==DialogKind::None,
          "G cannot stop GPS from boot-gated settings");
    waiting_back.keyPressed(UiKey::OpenLivePlace,233);
    check(waiting_back.snapshot().action.kind==ActionKind::None,
          "numeric shortcuts do not leave boot settings before time is known");
    waiting_back.keyPressed(UiKey::Escape,234);
    check(waiting_back.snapshot().action.kind==ActionKind::BootClock &&
          waiting_back.snapshot().action.target==ScreenId::Boot,
          "fallback Escape requests another GPS wait on Boot");

}
