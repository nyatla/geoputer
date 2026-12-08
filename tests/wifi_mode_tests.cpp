#include "task/ui/GpsUiModel.h"
#include "BootMode.h"
#include "apps/wifi/WifiUiModel.h"
#include "apps/ble/LocationPacket.h"
#include <algorithm>
#include <Preferences.h>
#include <stdexcept>
using namespace geoputer;
namespace {void check(bool b,const char* why){if(!b)throw std::runtime_error(why);}}
void testWifiMode() {
    UiData data{};data.settings=defaultSettings();data.storage.settings_state=SettingsState::Loaded;
    data.recording.state=RecordingState::Stopped;
    GpsUiModel ui;check(ui.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"Wi-Fi settings setup");
    ui.keyPressed(UiKey::Down,1);ui.keyPressed(UiKey::Enter,2); // System
    ui.keyPressed(UiKey::Right,3);ui.keyPressed(UiKey::Right,4);
    check(ui.editValue()==2 && ui.editDirty(),"third system mode is Wi-Fi");
    ui.keyPressed(UiKey::Down,5);check(ui.systemUsbMode()==2 && !ui.editing(),"move commits the Wi-Fi candidate");
    ui.keyPressed(UiKey::Down,6);ui.keyPressed(UiKey::Enter,7);
    check(ui.dialog().kind()==DialogKind::EnterWifiMode && !ui.dialog().selected(),"Wi-Fi restart confirmation defaults to cancel");
    ui.keyPressed(UiKey::Right,8);ui.keyPressed(UiKey::Enter,9);
    check(ui.snapshot().action.storage_operation==StorageOperation::EnterWifiMode && ui.snapshot().action.confirmed,"Wi-Fi mode operation is explicit");
    GpsUiModel ble;check(ble.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"BLE mode settings setup");
    ble.keyPressed(UiKey::Down,1);ble.keyPressed(UiKey::Enter,2);
    for(unsigned n=3;n<=5;++n)ble.keyPressed(UiKey::Right,n);
    check(ble.editValue()==3,"fourth system mode is BLE");
    ble.keyPressed(UiKey::Down,6);ble.keyPressed(UiKey::Down,7);ble.keyPressed(UiKey::Enter,8);
    check(ble.dialog().kind()==DialogKind::EnterBleMode&&!ble.dialog().selected(),"BLE restart confirmation defaults to cancel");
    ble.keyPressed(UiKey::Right,9);ble.keyPressed(UiKey::Enter,10);
    check(ble.snapshot().action.storage_operation==StorageOperation::EnterBleMode&&ble.snapshot().action.confirmed,"BLE mode operation is explicit");
    GpsSnapshot gps{};
    gps.reception=GpsReception::Fix;
    gps.fix.valid=true;
    gps.fix.latitude=1.0;
    gps.fix.longitude=-1.0;
    constexpr uint8_t expected_lns[]{0x84,0,0x80,0x96,0x98,0,0x80,0x69,0x67,0xff};
    auto packet=geoputer::ble::encodeLocation(gps);
    check(packet.size==sizeof(expected_lns)&&std::equal(packet.bytes,packet.bytes+packet.size,expected_lns),"LNS packs flags and signed little-endian coordinates");
    gps.reception=GpsReception::NoFix;
    packet=geoputer::ble::encodeLocation(gps);
    check(packet.size==2&&packet.bytes[0]==0&&packet.bytes[1]==0,"LNS suppresses cached coordinates after fix loss");

    WifiUiModel wifi;wifi.update(WifiUiData{},0);
    WifiUiData clock_wait{};
    clock_wait.clock.required=true;
    clock_wait.clock.waiting_gps=true;
    clock_wait.clock.hint_valid=true;
    clock_wait.clock.hint={2026,11,26,12,34};
    WifiUiModel gated;gated.update(clock_wait,0);
    check(gated.clockEntry().waiting(),"Wi-Fi waits for GPS clock before serving files");
    gated.key(UiKey::Recalculate);
    check(gated.action().kind==WifiActionKind::None,"Wi-Fi actions are blocked by the clock gate");
    gated.tick(0);gated.tick(ClockAcquisitionTimeoutMs-1);
    check(gated.clockEntry().waiting(),"Wi-Fi stays on startup during the GPS wait");
    gated.tick(ClockAcquisitionTimeoutMs);
    check(!gated.clockEntry().waiting(),"Wi-Fi opens manual clock input at the deadline");
    gated.key(UiKey::Enter);  // Time zone -> year
    gated.key(UiKey::Enter);  // Year -> month
    gated.key(UiKey::Right);
    gated.key(UiKey::Enter);  // Month -> day
    gated.key(UiKey::Right);
    gated.key(UiKey::Enter);  // Date -> hour
    gated.key(UiKey::Right);
    gated.key(UiKey::Enter);  // Hour -> minute
    gated.key(UiKey::Left);
    gated.key(UiKey::Enter);  // Time -> Wait for GPS
    check(gated.action().kind==WifiActionKind::None,"stepping through fields does not apply the time");
    gated.key(UiKey::Down);  // Wait for GPS -> Set now
    gated.key(UiKey::Enter);
    const auto& time=gated.action().clock.time;
    check(gated.action().kind==WifiActionKind::Clock && gated.action().clock.command==ModeClockCommand::SetLocal &&
          time.year==2026 && time.month==12 && time.day==27 && time.hour==13 && time.minute==33,
          "Wi-Fi edits the date and time by field before confirming");
    gated.update(clock_wait,gated.action().id,ActionResult::Rejected);
    check(gated.clockEntry().invalid(),"rejected clock input remains on the gate with an error");
    for(auto key:{UiKey::OpenMap,UiKey::OpenLivePlace,UiKey::GpsControl,UiKey::ScreenOff,UiKey::Tab})wifi.key(key);
    check(wifi.action().kind==WifiActionKind::None,"Wi-Fi cannot activate GPS or sleep shortcuts");
    wifi.tick(999999);check(wifi.action().kind==WifiActionKind::None,"Wi-Fi does not autosleep");
    wifi.key(UiKey::Back);check(wifi.dialog().kind()==DialogKind::ExitWifiMode,"Del opens Wi-Fi exit confirmation");
    wifi.key(UiKey::Escape);check(!wifi.confirming(),"Esc cancels Wi-Fi exit");
    wifi.key(UiKey::Escape);wifi.key(UiKey::Right);wifi.key(UiKey::Enter);
    check(wifi.action().kind==WifiActionKind::Exit,"Wi-Fi exit action");
    WifiUiData ready{};ready.storage.revision=1;
    std::strcpy(ready.storage.wifi.url,"http://192.168.4.1/");ready.storage.wifi.phase=WifiPhase::Ready;
    WifiUiModel setup;setup.update(ready,0);
    check(setup.wifiPage()==WifiPage::ConnectionQr,"connection QR is initial page");
    check(setup.brightness()==20,"QR starts one step below the standard 40 percent");
    setup.takeRedraw();
    setup.key(UiKey::ZoomOut);
    check(setup.brightness()==20 && !setup.takeRedraw(),"QR brightness stays at the minimum");
    const auto revision=setup.revision();
    setup.key(UiKey::ZoomIn);
    check(setup.brightness()==40 && setup.takeRedraw() && setup.revision()==revision,
          "brightness changes redraw locally without notifying the application");
    for(unsigned i=0;i<6;++i)setup.key(UiKey::ZoomIn);
    check(setup.brightness()==100,"QR brightness stays at the maximum");
    setup.key(UiKey::ZoomOut);
    setup.key(UiKey::Right);check(setup.wifiPage()==WifiPage::WebQr,"right selects URL QR");
    check(setup.brightness()==80,"both QR pages share a brightness");
    setup.key(UiKey::Right);check(setup.wifiPage()==WifiPage::Text,"right selects credentials text");
    setup.key(UiKey::ZoomIn);
    check(setup.brightness()==40,"credentials use the configured brightness");
    setup.key(UiKey::Right);check(setup.wifiPage()==WifiPage::ConnectionQr,"pages wrap");
    check(setup.brightness()==80,"text page cannot change QR brightness");
    setup.key(UiKey::Left);check(setup.wifiPage()==WifiPage::Text,"left wraps to text");
    setup.key(UiKey::Recalculate);check(setup.dialog().kind()==DialogKind::RegenerateWifi && !setup.dialog().selected(),"password renewal requires cancel-first confirmation");
    setup.key(UiKey::Escape);check(!setup.confirming() && setup.action().kind==WifiActionKind::None,"cancel never renews password");
    setup.key(UiKey::Recalculate);setup.key(UiKey::Right);setup.key(UiKey::Enter);
    check(setup.action().kind==WifiActionKind::Regenerate,"confirmed R renews credentials");
    WifiUiModel connected;connected.update(ready,0);
    connected.key(UiKey::ZoomIn);
    ready.storage.wifi.clients=1;ready.storage.revision=2;
    connected.update(ready,0);
    check(connected.wifiPage()==WifiPage::WebQr,"first station connection selects URL QR");
    check(connected.brightness()==40,"client updates preserve adjusted QR brightness");
    connected.key(UiKey::Right);ready.storage.revision=3;
    connected.update(ready,0);check(connected.wifiPage()==WifiPage::Text,"status updates preserve manual page choice");
    ready.storage.revision=4;ready.storage.wifi.phase=WifiPhase::Stopping;
    connected.update(ready,0);
    connected.key(UiKey::Recalculate);connected.key(UiKey::Escape);
    check(connected.action().kind==WifiActionKind::None,"restart phase rejects duplicate controls");
    WifiUiModel brighter;ready.clock.required=true;ready.settings.brightness=80;ready.storage.wifi.clients=0;
    brighter.update(ready,0);
    check(brighter.brightness()==80,"startup uses the configured brightness");
    ready.clock.required=false;
    brighter.update(ready,0);
    check(brighter.brightness()==60,"QR starts one step below a custom setting");
    const auto previous=Preferences::records;
    for(auto expected:{BootMode::GpsLogger,BootMode::UsbStorage,BootMode::WifiManagement,BootMode::BleRemote}){check(saveBootMode(expected),"mode save");BootMode actual;check(loadBootMode(actual)&&actual==expected,"boot mode round trip");}
    check(!saveBootMode(static_cast<BootMode>(4)),"invalid boot mode rejected");
    Preferences::records=previous;
    check(!power::policy(power::Level::Normal,BootMode::WifiManagement).audio_available,"Wi-Fi does not start codec");
}
