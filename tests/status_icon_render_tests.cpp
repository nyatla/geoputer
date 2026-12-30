#include "task/ui/DatasetDetailLayout.h"
#include "task/storage/dataset/DatasetReadMemory.h"
#include "task/ui/GpsUiRenderer.h"
#include "task/ui/GpsHeaderLayout.h"
#include "task/ui/AlarmBellIcon.h"
#include "task/ui/SdCardIcon.h"
#include "task/ui/ScreenPainter.h"
#include "apps/common/PanelRenderer.h"
#include "apps/ble/BleUi.h"
#include "task/ui/GpsControls.h"
#include "task/ui/PlacePresentation.h"
#include "task/ui/EscapeIcon.h"
#include "task/ui/EnterIcon.h"
#include "LogReplay.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
using namespace geoputer;
namespace {
void check(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}
constexpr int X=sd_icon::X,Y=sd_icon::Y,W=sd_icon::Width,H=sd_icon::Height;
static_assert(usb_icon::X-(gps_header::AlarmX+alarm_icon::Width)==1,"bell to USB gap");
static_assert(X-(usb_icon::X+usb_icon::Width)==1,"USB to SD gap");
static_assert(180-(X+W)==2,"SD to battery has a two-pixel gap");
using Mask=std::array<bool,W*H>;

void checkHeaderDivider(const M5GFX& display) {
    const auto divider=display.pixels[16*240];
    check(divider==TFT_DARKGREY || divider==TFT_WHITE,"header divider is at y=16");
    for(int x=0;x<240;++x)
        check(display.pixels[16*240+x]==divider,"header divider spans the display");
}

void checkSdWarning(const M5GFX& display,bool unavailable) {
    checkHeaderDivider(display);
    for(int y=0;y<H;++y)for(int x=0;x<W;++x) {
        const bool mark=(x==5 || x==6) && ((y>=4 && y<=7) || y==9 || y==10);
        const auto pixel=display.pixels[(Y+y)*240+X+x];
        check((pixel==TFT_YELLOW)==(unavailable && mark),"unavailable SD uses the yellow exclamation mark");
        if(unavailable)check(pixel!=TFT_BLUE,"SD warning takes priority over access");
    }
    if(unavailable)
        check(display.pixels[Y*240+X+3]==TFT_DARKGREY &&
              display.pixels[(Y+H-1)*240+X+W-1]==TFT_DARKGREY,
              "warning retains the SD silhouette");
}

void sdAvailability(int depth) {
    M5GFX display;
    GpsUiRenderer gps(display);
    PanelRenderer panel(display);
    alignas(4) uint8_t gps_buffer[240*135*2+4]{},panel_buffer[240*135*2+4]{};
    check(gps.begin(depth,gps_buffer,sizeof(gps_buffer)) &&
          panel.begin(panel_buffer,sizeof(panel_buffer),depth),"SD test renderers start");
    UiData gps_data{};
    gps_data.settings=defaultSettings();
    gps_data.storage.sd={1,1,true};
    GpsUiModel model;
    check(model.setScreen({ScreenId::LivePlace,DisplayMode::View,1,gps_data,0,ActionResult::None})==
          OperationStatus::Ok,"GPS live screen opens with unknown card state");
    for(auto state:{CardState::Unknown,CardState::Mounted,CardState::NoCard,CardState::Unmounted,
                    CardState::Unsupported,CardState::Failed,CardState::NeedsSetup,CardState::Mounted}) {
        gps_data.storage.card_state=state;
        check(model.updateContent({DisplayMode::View,1,gps_data,0,ActionResult::None})==
              OperationStatus::Ok,"GPS live screen accepts the card state");
        gps.draw(model);
        checkSdWarning(display,state!=CardState::Unknown && state!=CardState::Mounted);
    }

    const auto verifyPlug=[&](auto& renderer){
        const auto idle=display.pixels;
        renderer.updateUsbActivity(true,true);
        check(display.pixels[4*240+157]==TFT_YELLOW,"USB contacts are visible");
        renderer.updateUsbActivity(false,true);
        check(display.pixels==idle,"USB indicator leaves neighboring fields intact");
    };
    verifyPlug(gps);
    BleUiModel ble;
    ble.data_.clock.phase=StartupPhase::Running;
    panel.draw(ble);
    verifyPlug(panel);
    UsbUiData usb_data{};
    UsbUiModel usb;
    panel.draw(usb);
    checkSdWarning(display,false);
    usb_data.storage.revision=1;
    usb_data.storage.sd={1,1,true};
    usb.update(usb_data,0);
    panel.draw(usb);
    checkSdWarning(display,true);
    usb_data.storage.usb.ready=true;
    usb_data.storage.usb.ejected=true;
    usb.update(usb_data,0);
    panel.draw(usb);
    checkSdWarning(display,false);
    const auto idle=display.pixels;
    const auto writes=display.writes;
    const auto borrowed=std::vector<uint8_t>(panel_buffer,panel_buffer+sizeof(panel_buffer));
    for(int n=0;n<100;++n)panel.updateUsbActivity(true,false);
    check(display.writes==writes+1 && display.pixels[4*240+157]==TFT_YELLOW,
          "continuous traffic lights the USB plug once");
    check(std::equal(borrowed.begin(),borrowed.end(),panel_buffer),"borrowed screenshot is immutable");
    panel.updateUsbActivity(true,true);
    check(display.writes==writes+1 && panel.frame_.readPixel(157,4)==TFT_YELLOW,
          "returned sprite catches up without another LCD transaction");
    panel.draw(usb);
    check(display.pixels[4*240+157]==TFT_YELLOW,"USB icon survives full redraw");
    panel.updateUsbActivity(false,true);
    check(display.writes==writes+2 && display.pixels==idle,"idle restores only the icon area");
    usb_data.storage.usb.io_error=true;
    usb.update(usb_data,0);
    panel.draw(usb);
    checkSdWarning(display,true);

    WifiUiData wifi_data{};
    WifiUiModel wifi;
    wifi::QrCode qr;
    for(auto state:{CardState::Unknown,CardState::Mounted,CardState::NoCard,CardState::Unsupported}) {
        wifi_data.storage.card_state=state;
        wifi_data.storage.sd={1,1,true};
        wifi.update(wifi_data,0);
        for(auto page:{WifiPage::ConnectionQr,WifiPage::WebQr,WifiPage::Text}) {
            wifi.page_=page;
            panel.draw(wifi,qr);
            verifyPlug(panel);
            checkSdWarning(display,state!=CardState::Unknown && state!=CardState::Mounted);
        }
    }
}

template<class Model>
void panelScreenPower(Model& model) {
    const auto hasOffKey=[&] {
        const auto guide=model.shortcutGuide();
        for(unsigned i=0;i<guide.size();++i)
            if(guide[i].key==UiKey::ScreenOff && guide[i].tone==ShortcutTone::Normal)return true;
        return false;
    };
    model.data_.clock.phase=StartupPhase::Hardware;
    check(!hasOffKey() && !model.handleScreenPower(0,true,true),"Boot stays visible");
    model.data_.clock.phase=StartupPhase::Clock;
    model.data_.clock.required=true;
    check(!model.handleScreenPower(1,true,true),"Required clock entry stays visible");
    model.data_.clock.phase=StartupPhase::Running;
    model.data_.clock.required=false;
    model.dialog_.open(DialogKind::ExitBleMode);

    check(hasOffKey(),"A runtime confirmation shows the S shortcut");
    const auto revision=model.revision();
    model.takeRedraw();
    check(model.handleScreenPower(2,true,true) && model.screenOff(),"S blanks the running panel");
    check(model.handleScreenPower(3,true,false) && model.screenOff(),"Holding S leaves the panel blank");
    check(model.handleScreenPower(4,false,false) && model.screenOff(),"Releasing S allows a fresh wake press");
    check(model.handleScreenPower(5,true,false) && !model.screenOff() && model.takeRedraw(),"Any fresh press wakes and redraws");
    check(model.handleScreenPower(6,true,true),"Keys paired with a held wake key are swallowed");
    check(model.handleScreenPower(7,false,false),"Wake release ends the blocked input sequence");
    check(!model.handleScreenPower(8,true,false),"The following press reaches the panel");
    check(revision==model.revision() && !model.pending() && model.confirming(),
          "Screen power preserves the confirmation and creates no App action");
}

template<class Model, class Connection>
void panelAutoOff(Model& model, Connection setConnected) {
    constexpr uint32_t Start=UINT32_MAX-2000, Wait=5000;
    model.data_.settings.idle_seconds=5;
    model.data_.clock.phase=StartupPhase::Hardware;
    const auto tick=[&](uint32_t now, bool held=false) { model.handleScreenPower(now,held,false,model.keepScreenOn()); };
    tick(0);
    tick(Wait);
    check(!model.screenOff(),"Hardware checks remain visible");
    model.data_.clock.phase=StartupPhase::Running;
    setConnected(false);
    tick(Start);
    setConnected(true);
    tick(Start+Wait-1);
    check(!model.screenOff(),"The inactivity interval survives a connection and tick wraparound");
    tick(Start+Wait);
    check(model.screenOff() && model.backlight(model.brightness())==0,"The timeout fully blanks a connected panel");
    setConnected(false);
    tick(Start+Wait+1);
    setConnected(true);
    tick(Start+Wait+2);
    check(model.screenOff(),"Connection changes keep a blank panel off");
    tick(Start+Wait+3,true);
    check(!model.screenOff() && model.takeRedraw() && model.backlight(model.brightness())==model.brightness(),
          "The first key restores normal display brightness and requests a redraw");
    tick(Start+Wait+4);
    model.data_.settings.idle_seconds=0;
    tick(Start+Wait+5);
    tick(Start+2*Wait+5);
    check(!model.screenOff(),"Never disables automatic screen off");
}

void panelAutoOffScenarios() {
    UsbUiModel usb;
    panelAutoOff(usb,[&](bool connected){ usb.data_.storage.usb.connected=connected; });
    WifiUiModel wifi;
    wifi.data_.storage.wifi.phase=WifiPhase::Ready;
    panelAutoOff(wifi,[&](bool connected){ wifi.data_.storage.wifi.clients=connected ? 1 : 0; });
    BleUiModel ble;
    panelAutoOff(ble,[&](bool connected){
        ble.data_.ble.phase=connected ? ble::BleStack::Phase::Pairing : ble::BleStack::Phase::Advertising;
    });

    BleUiModel pairing;
    pairing.data_.clock.phase=StartupPhase::Running;
    pairing.data_.settings.idle_seconds=5;
    pairing.handleScreenPower(0,false,false);
    pairing.handleScreenPower(5000,false,false);
    check(pairing.screenOff(),"BLE may blank while waiting for a connection");
    pairing.data_.ble.phase=ble::BleStack::Phase::Pairing;
    pairing.data_.ble.pairing_seconds=30;
    pairing.data_.ble.connected=true;
    pairing.data_.ble.passkey=12345;
    pairing.handleScreenPower(6000,false,false,pairing.keepScreenOn());
    check(!pairing.screenOff() && pairing.takeRedraw(),"A PIN wakes the screen and is redrawn");
    pairing.handleScreenPower(12000,false,false,pairing.keepScreenOn());
    pairing.handleScreenPower(12001,true,true,pairing.keepScreenOn());
    check(!pairing.screenOff(),"The PIN inhibits both automatic and manual screen off");
    pairing.data_.ble.phase=ble::BleStack::Phase::Connected;
    pairing.data_.ble.pairing_seconds=0;
    pairing.data_.ble.passkey=ble::NoPasskey;
    pairing.handleScreenPower(12002,false,false,pairing.keepScreenOn());
    pairing.handleScreenPower(17001,false,false,pairing.keepScreenOn());
    check(!pairing.screenOff(),"A fresh idle interval starts when the PIN is cleared");
    pairing.handleScreenPower(17002,false,false,pairing.keepScreenOn());
    check(pairing.screenOff(),"A connected BLE panel times out after the PIN is cleared");
}

void bleLayout(int depth) {
    M5GFX display;
    PanelRenderer panel(display);
    alignas(4) uint8_t backing[240*135*2+4]{};
    check(panel.begin(backing,sizeof(backing),depth),"BLE renderer starts");
    BleUiModel ble;
    ble.data_.clock.phase=StartupPhase::Running;
    ble.data_.ble.phase=ble::BleStack::Phase::Pairing;
    ble.data_.ble.gps=GpsReception::Fix;
    ble.setBattery(72,false,true);
    panel.draw(ble);
    checkHeaderDivider(display);
    for (int x=0;x<240;++x)
        check(display.pixels[118*240+x]==TFT_DARKGREY,"BLE has the common footer divider");
    check(display.pixels[5*240+182]==TFT_GREEN,"BLE has the common battery display");
    check(display.pixels[Y*240+X+3]==TFT_DARKGREY,"BLE shows the common idle SD icon");

    const auto containsColor=[&](int from_x,int to_x,int from_y,int to_y,uint16_t color) {
        for(int y=from_y;y<to_y;++y)for(int x=from_x;x<to_x;++x)
            if(display.pixels[y*240+x]==color)return true;
        return false;
    };
    check(containsColor(16,224,28,44,TFT_YELLOW),"BLE authentication status is in the first row");
    check(containsColor(40,130,105,118,TFT_GREEN),"GPS fix is in the bottom activity strip");
    check(containsColor(4,4+escape_icon::Width,121,135,TFT_WHITE),"BLE shows the common ESC keycap");
    check(containsColor(4+escape_icon::Width,240,121,135,TFT_WHITE),"BLE footer offers the settings shortcut");

    BleUiData data = ble.data();
    data.choices[0] = static_cast<uint8_t>(UiLanguage::Japanese);
    ble.update(data,0,ActionResult::None);
    ble.key(UiKey::OpenSettings);
    check(ble.page()==BleUiModel::Page::Settings && ble.settingsPage()==SettingsPage::Root && ble.row()==0,
          "0 opens the shared Settings root");
    ble.key(UiKey::Down);
    ble.key(UiKey::Down);
    check(ble.row()==BluetoothRootRow && ble.rowEnabled(ble.row()),"Bluetooth is available in the BLE settings");
    ble.key(UiKey::Down);
    check(!ble.rowEnabled(ble.row()),"BLE leaves the Alerts row visible and disabled");
    ble.key(UiKey::Enter);
    check(ble.page()==BleUiModel::Page::Settings && ble.settingsPage()==SettingsPage::Root,
          "Disabled rows cannot enter a page");
    while (ble.row() > 0) ble.key(UiKey::Up);
    ble.key(UiKey::Enter);
    check(ble.settingsPage()==SettingsPage::Operation,"Operation opens at the same location as in GPS");
    data.ble.connected = true;
    data.ble.pairing_seconds = 30;
    data.ble.passkey = 12345;
    for (const auto language : {UiLanguage::Japanese, UiLanguage::English}) {
        data.settings.language = language;
        ble.update(data,0,ActionResult::None);
        panel.draw(ble);
        check(display.pixels[24*240+8] == TFT_WHITE && display.pixels[110*240+231] == TFT_WHITE,
              "Pairing popup has the shared top and bottom rules");
        for (int x=48; x<192; x+=24)
            check(containsColor(x,x+24,53,101,TFT_YELLOW),"All six large PIN digits are visible, including the leading zero");
        check(containsColor(4,4+escape_icon::Width,121,135,TFT_WHITE),"PIN footer offers ESC");
        ble.key(UiKey::Escape);
        check(ble.showingPasskey() && ble.settingsPage()==SettingsPage::Operation &&
              ble.pending() && ble.action().kind==BleActionKind::CancelPairing,
              "ESC requests pairing cancellation without changing the covered screen");
        ble.update(data,ble.action().id,ActionResult::Applied);
        check(!ble.handleScreenPower(0,true,true,ble.keepScreenOn()) && !ble.screenOff(),"S leaves the pairing PIN visible");
    }
    data.settings.language = UiLanguage::Japanese;
    data.ble.phase = ble::BleStack::Phase::Advertising;
    data.ble.connected = false;
    data.ble.pairing_seconds = 0;
    data.ble.passkey = ble::NoPasskey;
    ble.update(data,0,ActionResult::None);
    panel.draw(ble);
    check(!ble.showingPasskey() && ble.settingsPage()==SettingsPage::Operation && ble.row()==0,
          "Disconnect removes the PIN and restores the previous settings row");
    ble.key(UiKey::Right);
    check(ble.editing(0) && !ble.pending(),"A changed choice stays local while editing");
    panel.draw(ble);
    check(containsColor(124,236,27,43,TFT_YELLOW),"A changed setting is shown in yellow");
    ble.key(UiKey::Escape);
    check(ble.page()==BleUiModel::Page::Settings && !ble.editing(0) && !ble.pending(),
          "ESC discards a changed choice");
    ble.key(UiKey::Right);
    ble.key(UiKey::Down);
    check(ble.action().kind==BleActionKind::SaveSetting && ble.action().setting_row==0 &&
          ble.action().choice==static_cast<uint8_t>(UiLanguage::English),"Moving down submits the pending choice");
    ble.update(data,ble.action().id,ActionResult::Rejected);
    check(ble.resultError() && ble.row()==0 && !ble.pending(),"A failed save retains the previous selection and value");
    ble.key(UiKey::Other);
    ble.key(UiKey::Right);
    ble.key(UiKey::Down);
    data.settings.language = UiLanguage::English;
    data.choices[0] = static_cast<uint8_t>(UiLanguage::English);
    ble.update(data,ble.action().id,ActionResult::Applied);
    check(ble.row()==1 && !ble.resultError() && ble.choice(0)==data.choices[0],"Successful save moves with no notice");
    for (unsigned row=1; row<BleClockRow; ++row) ble.key(UiKey::Down);
    ble.key(UiKey::Enter);
    check(ble.page()==BleUiModel::Page::Settings,"Manual clock is disabled in automatic mode");
    data.choices[BleClockRow-1] = static_cast<uint8_t>(SystemClockMode::Manual);
    for (const auto state : {RecordingState::Starting, RecordingState::Recording, RecordingState::Paused,
                            RecordingState::Stopped}) {
        data.recording.state = state;
        data.recording.can_restart = false;
        data.recording.stopping = state == RecordingState::Stopped;
        ble.update(data,0,ActionResult::None);
        ble.key(UiKey::Enter);
        check(!ble.rowEnabled(BleClockRow) && ble.page()==BleUiModel::Page::Settings && !ble.pending(),
              "BLE clock stays disabled until the recording file is closed");
    }
    data.recording = {};
    ble.update(data,0,ActionResult::None);
    ble.key(UiKey::Enter);
    check(ble.page()==BleUiModel::Page::Clock,"Manual clock is available in manual mode");
    ble.key(UiKey::Right);
    data.recording.state = RecordingState::Starting;
    data.recording.can_restart = false;
    ble.update(data,0,ActionResult::None);
    check(ble.page()==BleUiModel::Page::Settings && !ble.pending() && !ble.rowEnabled(BleClockRow),
          "Remote start discards an unsaved clock edit");
    data.recording = {};
    ble.update(data,0,ActionResult::None);
    ble.key(UiKey::Enter);
    ble.key(UiKey::Right);
    ble.key(UiKey::Escape);
    check(ble.action().clock.command==ModeClockCommand::SetLocal &&
          ble.action().clock.offset_hours==data.clock.offset_hours+1,"Leaving manual clock submits the changed time");
    data.clock.offset_hours = ble.action().clock.offset_hours;
    ble.update(data,ble.action().id,ActionResult::Applied);
    check(ble.page()==BleUiModel::Page::Settings && !ble.resultError(),"Manual clock save returns without a notice");
    ble.key(UiKey::Enter);
    for (unsigned row=0; row<ClockEditor::GpsRow; ++row) ble.key(UiKey::Down);
    ble.key(UiKey::Enter);
    check(ble.action().clock.command==ModeClockCommand::AcquireGps,"Runtime clock requests GPS acquisition");
    data.clock.acquisition = ClockAcquireState::Waiting;
    ble.update(data,ble.action().id,ActionResult::Applied);
    data.recording.state = RecordingState::Starting;
    data.recording.can_restart = false;
    data.clock.acquisition = ClockAcquireState::Idle;
    ble.update(data,0,ActionResult::None);
    check(ble.page()==BleUiModel::Page::Settings && !ble.pending() && !ble.resultError(),
          "Remote start closes the clock page even during GPS acquisition");
    data.recording = {};
    ble.update(data,0,ActionResult::None);
    ble.key(UiKey::Enter);
    for (unsigned row=0; row<ClockEditor::GpsRow; ++row) ble.key(UiKey::Down);
    ble.key(UiKey::Enter);
    data.clock.acquisition = ClockAcquireState::Waiting;
    ble.update(data,ble.action().id,ActionResult::Applied);
    data.clock.acquisition = ClockAcquireState::Applied;
    ble.update(data,0,ActionResult::None);
    check(ble.page()==BleUiModel::Page::Settings && ble.resultTone()==ResultTone::Information,
          "GPS clock completion returns to settings with an information notice");
    ble.key(UiKey::Other);
    ble.key(UiKey::Escape);
    ble.key(UiKey::Down);
    ble.key(UiKey::Enter);
    check(ble.settingsPage()==SettingsPage::System,"BLE uses the System submenu");
    for (unsigned row=0; row<SystemRestartRow; ++row) ble.key(UiKey::Down);
    ble.key(UiKey::Enter);
    check(ble.dialog().kind()==DialogKind::RestartSystem && !ble.dialog().selected(),
          "Restart confirmation is available without a mode change and defaults to Cancel");
    ble.key(UiKey::Enter);
    check(!ble.confirming() && !ble.pending(),"Cancelling restart stays in BLE");
    data.recording.can_restart=false;
    data.recording.state=RecordingState::Recording;
    data.recording.session=31;
    data.recording.actions=(1u << unsigned(LogAction::Stop)) | (1u << unsigned(LogAction::Pause));
    ble.update(data,0,ActionResult::None);
    ble.key(UiKey::Enter);
    check(!ble.confirming(),"Recording disables applying a new boot mode");
    ble.key(UiKey::GpsControl);
    check(ble.dialog().kind()==DialogKind::GpsControl && ble.dialog().choice()==1,"G opens the shared log dialog with Pause selected");
    panel.draw(ble);
    ble.key(UiKey::Enter);
    check(ble.action().kind==BleActionKind::Logging && ble.action().log_action==LogAction::Pause &&
          ble.action().log_session==31,"Local log control carries the session");
    data.recording={};
    ble.update(data,ble.action().id,ActionResult::Applied);
    ble.key(UiKey::Enter);
    ble.key(UiKey::Right);
    ble.key(UiKey::Enter);
    check(ble.action().kind==BleActionKind::Restart,
          "Confirmed restart uses already-saved startup settings");
    ble.update(data,ble.action().id,ActionResult::Applied);
    ble.key(UiKey::Escape);
    ble.key(UiKey::Escape);

    ble.data_.ble.phase=ble::BleStack::Phase::Pairing;
    ble.data_.ble.connected=true;
    ble.data_.ble.pairing_seconds=30;
    ble.data_.ble.passkey=123456;
    panel.draw(ble);
    check(ble.showingPasskey() && containsColor(48,192,53,101,TFT_YELLOW),"PIN appears on the BLE status screen");
    ble.data_.ble.phase=ble::BleStack::Phase::Connected;
    ble.data_.ble.pairing_seconds=0;
    ble.data_.ble.subscribed=true;
    ble.data_.ble.passkey=ble::NoPasskey;
    panel.draw(ble);
    check(containsColor(208,232,48,64,TFT_GREEN),"LNS notification status is shown");
    check(!containsColor(48,192,53,101,TFT_YELLOW),"Passkey is cleared after pairing");
    ble.dialog_.open(DialogKind::ExitBleMode);
    panel.draw(ble);
    check(containsColor(4+escape_icon::Width,240,121,135,TFT_WHITE),
          "BLE exit confirmation replaces the footer with dialog keys");
}

void wifiWebQrGuidance(bool japanese, int depth) {
    WifiUiData data{};
    data.settings.language=japanese?UiLanguage::Japanese:UiLanguage::English;
    data.storage.wifi.phase=WifiPhase::Ready;
    data.storage.wifi.clients=1;
    std::strcpy(data.storage.wifi.url,"http://192.168.100.100/");
    WifiUiModel model;
    model.update(data,0);
    check(model.wifiPage()==WifiPage::WebQr,"connected Wi-Fi shows the web QR");

    M5GFX display,reference;
    PanelRenderer panel(display);
    PixelFont font(reference);
    UiCanvas expected(&reference);
    alignas(4) uint8_t screen[240*135*2+4]{},guide[240*135*2+4]{};
    check(panel.begin(screen,sizeof(screen),depth) && font.begin() &&
          expected.begin(depth,guide,sizeof(guide)),"Wi-Fi guidance renderers start");
    panel.draw(model,wifi::QrCode{});
    expected.fillSprite(TFT_BLACK);
    ScreenPainter painter(expected,font);
    const auto role=japanese?TextRole::UiLarge:TextRole::Ascii8x16;
    const auto* manual=japanese?"またはURL入力":"Or enter URL";
    check(PixelFont::width(manual,role)<=130,"manual URL label fits beside the QR");
    painter.drawText(110,39,japanese?"QRで開く":"Scan to open",role);
    painter.drawText(110,57,manual,role);
    painter.text(110,75,"http://",TFT_LIGHTGREY);
    painter.drawText(110,84,"192.168.100.100",TextRole::Ascii8x16);
    if(japanese)painter.largeText(110,102,"接続済み",TFT_GREEN);
    else painter.text(110,109,"CONNECTED",TFT_GREEN);
    expected.pushSprite(0,0);
    for(int y=39;y<118;++y)for(int x=110;x<240;++x)
        check(display.pixels[y*240+x]==reference.pixels[y*240+x],"both Wi-Fi access instructions fit beside the QR");
}

void startupLayout(int depth) {
    M5GFX display;
    GpsUiRenderer renderer(display);
    alignas(4) uint8_t buffer[240*135*2+4]{};
    check(renderer.begin(depth,buffer,sizeof(buffer)),"startup renderer starts");
    const auto textIs = [&](int left,int top,const char* value,uint16_t ink) {
        for (unsigned n=0;value[n];++n) for (int y=0;y<8;++y) for (int x=0;x<8;++x) {
            const bool on=font8x8_c64[(value[n]-32)*8+x]&(1u<<y);
            check(display.pixels[(top+y)*240+left+n*8+x]==(on?ink:TFT_BLACK),"startup text pixels");
        }
    };
    UiData data{};
    data.settings=defaultSettings();
    data.boot.clock_waiting=true;
    data.boot.set(BootItem::GPS,BootCheckState::Passed,"UART OK");
    GpsUiModel model;
    check(model.setScreen({ScreenId::Boot,DisplayMode::View,1,data,0,ActionResult::None})==
          OperationStatus::Ok,"startup opens");
    StartupDisplay startup;
    startup.board="CARDPUTER ADV";
    startup.keyboard_ready=true;
    renderer.draw(model,startup);
    textIs(4,4,"CARDPUTER ADV",TFT_CYAN);
    textIs(156,4,"GPS LOGGER",TFT_LIGHTGREY);
    textIs(108,70,"WAIT FOR GPS",TFT_CYAN);
    auto* file=model.beginStartupFile();
    check(file,"startup uses the existing UI page slot");
    std::strcpy(file->map,"abcdefghijklmnopqrstuvwx1234.glc");
    std::strcpy(file->language,"ja");
    data.boot.file_ready=true;
    data.boot.clock_waiting=false;
    data.boot.card(CardState::Mounted);
    data.boot.dataset(PlaceState::Ready);
    startup.utc=1704067200000ull;
    startup.source=ClockSource::Rtc;
    startup.offset_hours=9;
    check(model.updateContent({DisplayMode::View,1,data,0,ActionResult::None})==
          OperationStatus::Ok,"published startup reaches the renderer");
    renderer.draw(model,startup);
    textIs(4,4,"CARDPUTER ADV",TFT_CYAN);
    textIs(156,4,"GPS LOGGER",TFT_LIGHTGREY);
    textIs(4,100,".glc",TFT_WHITE);
}

void clockEntryLayout(bool japanese, int depth) {
    UiData gps_data{};
    gps_data.settings=defaultSettings();
    gps_data.settings.language=japanese?UiLanguage::Japanese:UiLanguage::English;
    gps_data.settings.clock_mode=SystemClockMode::Manual;
    gps_data.storage.clock_hint_valid=true;
    gps_data.storage.clock_hint={2024,1,31,12,34};
    GpsUiModel gps;
    check(gps.setScreen({ScreenId::Settings,DisplayMode::View,1,gps_data,0,ActionResult::None,true})==
          OperationStatus::Ok,"GPS opens the manual clock form");
    UsbUiData usb_data{};
    usb_data.settings.language=gps_data.settings.language;
    usb_data.clock.required=true;
    usb_data.clock.hint_valid=true;
    usb_data.clock.hint=gps_data.storage.clock_hint;
    usb_data.clock.offset_hours=gps_data.settings.utc_offset_hours;
    UsbUiModel usb;usb.update(usb_data,0);
    WifiUiData wifi_data{};
    wifi_data.settings.language=gps_data.settings.language;
    wifi_data.clock=usb_data.clock;
    WifiUiModel wifi;wifi.update(wifi_data,0);

    M5GFX display;
    GpsUiRenderer gps_renderer(display);
    PanelRenderer panel(display);
    alignas(4) uint8_t gps_buffer[240*135*2+4]{},panel_buffer[240*135*2+4]{};
    check(gps_renderer.begin(depth,gps_buffer,sizeof(gps_buffer)) &&
          panel.begin(panel_buffer,sizeof(panel_buffer),depth),"clock renderers start");
    wifi::QrCode qr;
    auto compare=[&] {
        gps_renderer.draw(gps);
        const auto pixels=display.pixels;
        auto same_fields=[&] {
            for(int y=16;y<108;++y)for(int x=0;x<240;++x)
                check(display.pixels[y*240+x]==pixels[y*240+x],"clock rows and edited field use the same pixels");
        };
        panel.draw(usb);same_fields();
        const auto usb_pixels=display.pixels;
        panel.draw(wifi,qr);same_fields();
        check(display.pixels==usb_pixels,"USB and Wi-Fi clock screens render identically");
    };
    compare();
    for(const auto key:{UiKey::Enter,UiKey::Enter,UiKey::Right,UiKey::Down,UiKey::Enter,UiKey::Left}) {
        gps.keyPressed(key,100);usb.key(key);wifi.key(key);
        compare();
    }
    check(gps.clockInput().month==2 && gps.clockInput().day==29 &&
          usb.clockEntry().editor().time.day==29 && wifi.clockEntry().editor().time.day==29,
          "all clock editors clamp a day that disappears when the month changes");
}

void checkHeaderName(const M5GFX& display,const GpsUiModel& model) {
    const auto* label=model.screenNameText();const int length=std::strlen(label);
    for(int n=0;n<length;++n)check(label[n]>=32 && label[n]<=126,"screen names stay ASCII in every UI language");
    for(int y=0;y<16;++y)for(int x=0;x<gps_header::IconsLeft;++x) {
        bool ink=false;const int column=x-gps_header::StatusX;
        if(y>=4 && y<12 && column>=0 && column<length*8)
            ink=font8x8_c64[(label[column/8]-32)*8+column%8]&(1u<<(y-4));
        check(display.pixels[y*240+x]==(ink?TFT_CYAN:TFT_BLACK),"header overlay contains only left-aligned ASCII text, without a frame or old status/clock pixels");
    }
}
Mask render(ScreenId screen,int page,bool active,bool japanese,int depth,bool dialog=false,bool output=false,int percent=100,bool charging=false,bool charge_known=true,bool loading=false,unsigned replay_speed=config::LogReplayDefaultSpeed,bool reverse=false,bool playing=false,bool alert=false,bool sounding=false,bool notice=false) {
    UiData data{};data.settings=defaultSettings();data.settings.language=japanese?UiLanguage::Japanese:UiLanguage::English;
    data.storage.sd={1,1,active};data.storage.card_state=CardState::Mounted;
    data.storage.settings_state=SettingsState::Loaded;data.storage.settings=data.settings;
    data.recording.state=RecordingState::Paused;
    data.gps.reception=GpsReception::Fix;data.gps.fix={35.68,140.02,0,true};
    if(screen==ScreenId::Settings)data.editDatasets().loading=loading;
    if(isLogBrowser(screen)||screen==ScreenId::UsbStorage) {
        auto& view=data.editBrowse();view.summary.records=3527;view.index=321;view.point=data.gps.fix;
        view.point_loaded=true;view.map_mode=page==-1;view.loading=loading;
        view.replay_speed=replay_speed;view.replay_reverse=reverse;view.playing=playing;
        std::strcpy(view.name,"20261026_120000_0.gps.dat");
        if (screen == ScreenId::LogStatistics) {
            view.statistics_total = 10;
            view.statistics.processed = 4;
        }
    }
    if(screen==ScreenId::Logs) {
        auto& list=data.editBrowse();list.count=2;list.total_files=61;
        list.list_records[0]=3527;list.list_records[1]=99;
        std::strcpy(list.names[0],"20261026_120000_0.gps.dat");std::strcpy(list.names[1],"20261025_120000_0.gps.dat");
    }
    if(alert){data.settings.dataset=1;data.dataset.state=PlaceState::Ready;data.storage.card_state=CardState::Mounted;data.settings.alert.enabled=true;}
    GpsUiModel model;if(screen!=ScreenId::UsbStorage)check(model.setScreen({screen,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"test screen");
    model.setClockUtc(true, 1000); // The production UI receives this from SystemClock before drawing.
    if(screen==ScreenId::Settings)model.screen_resources_.settings.page=static_cast<SettingsPage>(page);
    model.setBattery(percent,charging,charge_known);model.setAudioActive(sounding);model.tick(notice?200:1200);
    if(dialog) {model.keyPressed(UiKey::GpsControl,1201);check(model.confirming(),"dialog must open");}
    M5GFX display;GpsUiRenderer renderer(display);
    alignas(4) uint8_t backing[240*135*2+4]{};
    check(renderer.begin(depth,backing,sizeof(backing)),"renderer begin");
    UsbUiModel usb;
    if(screen==ScreenId::UsbStorage){
        UsbUiData content{};content.settings.language=data.settings.language;content.storage.sd=data.storage.sd;
        content.storage.usb.ready=content.storage.usb.connected=true;content.storage.files.loading=loading;
        usb.update(content,0);usb.page_=static_cast<UsbPage>(page);usb.setBattery(percent,charging,charge_known);usb.tick(200);
        PanelRenderer panel(display);check(panel.begin(backing,sizeof(backing),depth),"USB renderer begin");panel.draw(usb);
    }else renderer.draw(model);
    checkHeaderDivider(display);
    if((hasRuntimeHeader(screen) || hasPlaybackHeader(screen,data)) && !notice) {
        std::array<uint16_t,gps_header::IconsLeft*16> expected{};
        auto label=[&](unsigned x,const char* value,uint16_t color) {
            for(unsigned n=0;value[n];++n)for(unsigned y=0;y<8;++y)for(unsigned col=0;col<8;++col) {
                const bool ink=font8x8_c64[(value[n]-32)*8+col]&(1u<<y);
                if(ink)expected[(4+y)*gps_header::IconsLeft+x+n*8+col]=dialog?TFT_DARKGREY:color;
            }
        };
        if(hasPlaybackHeader(screen,data)) {
            label(4,playing?"PLAY":"PAUSE",playing?TFT_GREEN:TFT_YELLOW);
            label(60,reverse?"<":">",TFT_WHITE);label(76,replay::speedLabel(data.browse()),TFT_WHITE);
        } else {label(4,"PAUSE",TFT_YELLOW);label(gps_header::ClockX,"09:00:01",TFT_WHITE);}
        for(unsigned y=0;y<16;++y)for(unsigned x=0;x<unsigned(gps_header::IconsLeft);++x)
            check(display.pixels[y*240+x]==expected[y*gps_header::IconsLeft+x],"root header shows status/time; log-map header only shows playback/direction/rate, without timestamps");
    }
    if(screen!=ScreenId::UsbStorage)for(unsigned y=0;y<alarm_icon::Height;++y)for(unsigned x=0;x<alarm_icon::Width;++x){
        const bool ink=alert&&(alarm_icon::Rows[y]&(1u<<(alarm_icon::Width-1-x)));
        check(display.pixels[(gps_header::AlarmY+y)*240+gps_header::AlarmX+x]==(ink?(sounding?TFT_YELLOW:TFT_WHITE):TFT_BLACK),"ROM bell is white when armed, yellow for actual alerts, absent when off, without overlapping adjacent fields");
    }
    if(model.screenNameVisible())checkHeaderName(display,model);
    const auto shortcuts=screen==ScreenId::UsbStorage?usb.shortcutGuide():model.shortcutGuide();
    for(unsigned i=0;i<shortcuts.size();++i)if(shortcuts[i].key==UiKey::Escape)
        check(shortcuts[i].tone!=ShortcutTone::Accent,"ESC is white when available, grey when disabled; never cyan");
    static constexpr uint8_t arrows[4][8]={
        {0x10,0x38,0x54,0x92,0x10,0x10,0x10,0}, // up
        {0x10,0x10,0x10,0x92,0x54,0x38,0x10,0}, // down
        {0x10,0x20,0x40,0xfe,0x40,0x20,0x10,0}, // left
        {0x10,0x08,0x04,0xfe,0x04,0x08,0x10,0}, // right
    };
    for(unsigned y=121;y<135;++y)for(unsigned x=0;x<240;++x) {
        uint16_t expected=TFT_BLACK;
        unsigned left=4;
        for(unsigned i=0;i<shortcuts.size();++i) {
            const auto hint=shortcuts[i];const auto width=shortcutWidth(hint.key);
            if(x<left || x>=left+width) {left+=width;continue;}
            const auto col=x-left;
            const auto c=shortcutCharacter(hint.key);bool ink=false;
            if(hint.key==UiKey::Escape)ink=y>=122 && y<134 && (escape_icon::Rows[y-122]&(0x800000u>>col));
            else if(hint.key==UiKey::Enter)ink=y>=122 && y<134 && (enter_icon::Rows[y-122]&((1u<<(enter_icon::Width-1))>>col));
            else if(c)ink=y>=124 && y<132 && (font8x8_c64[(c-32)*8+col]&(1u<<(y-124)));
            else {
                const int index=hint.key==UiKey::Up?0:hint.key==UiKey::Down?1:hint.key==UiKey::Left?2:3;
                ink=y>=124 && y<132 && (arrows[index][y-124]&(0x80u>>col));
            }
            if(ink)expected=hint.tone==ShortcutTone::Disabled?TFT_DARKGREY:hint.tone==ShortcutTone::Accent?TFT_CYAN:TFT_WHITE;
            break;
        }
        check(display.pixels[y*240+x]==expected,"common footer: ESC bitmap, groups, key colors and blank remainder");
    }
    Mask mask{};
    const uint16_t expected=active?TFT_WHITE:TFT_DARKGREY;
    for(int y=0;y<16;++y)for(int x=X-2;x<X+W+2;++x) {
        const auto pixel=display.pixels[y*240+x];
        const bool inside=x>=X&&x<X+W&&y>=Y&&y<Y+H;
        check(pixel==TFT_BLACK||(inside&&(pixel==expected || (active&&pixel==TFT_BLUE))),"reserved SD area contains foreign header text or a dimmed icon");
        if(inside)mask[(y-Y)*W+x-X]=pixel==expected;
    }
    const auto frame_color=charging&&charge_known?TFT_CYAN:TFT_WHITE;
    check(display.pixels[3*240+180]==frame_color && display.pixels[6*240+198]==frame_color,"common battery frame/charging color");
    const auto fill=percent>=0&&percent<=10?TFT_RED:percent>=0&&percent<=20?TFT_YELLOW:TFT_GREEN;
    const int bars=percent>0?(percent+24)/25:0;
    for(int n=0;n<4;++n)check(display.pixels[5*240+182+n*4]==(n<bars?fill:TFT_BLACK),"common battery bars");
    char value[16];if(percent<0)std::strcpy(value,"--%");else std::snprintf(value,sizeof(value),"%d%%",percent);
    const int left=236-8*std::strlen(value);
    const auto text_color=percent>=0&&percent<=20?fill:TFT_WHITE;
    for(unsigned n=0;value[n];++n)for(int y=0;y<8;++y)for(int x=0;x<8;++x) {
        const bool ink=font8x8_c64[(value[n]-32)*8+x]&(1u<<y);
        check(display.pixels[(4+y)*240+left+n*8+x]==(ink?text_color:TFT_BLACK),"right-aligned common battery percentage");
    }
    if(loading && screen==ScreenId::LogPoint && page!=-1)
        for(int y=75;y<83;++y)for(int x=124;x<232;++x)check(display.pixels[y*240+x]==TFT_BLACK,"READING must be replaced by SD access");
    if (loading && screen == ScreenId::LogStatistics) {
        check(display.pixels[63*240+4] == TFT_DARKGREY, "statistics progress frame");
        check(display.pixels[64*240+5] == TFT_CYAN && display.pixels[64*240+96] == TFT_CYAN &&
              display.pixels[64*240+97] == TFT_BLACK, "statistics progress fills 40 percent of the bar");
    }
    if(loading && screen==ScreenId::UsbStorage && page==static_cast<int>(UsbPage::Files))
        for(int y=56;y<64;++y)for(int x=12;x<112;++x)check(display.pixels[y*240+x]==TFT_BLACK,"LOADING must be replaced by SD access");
    if(loading && screen==ScreenId::Settings && page==static_cast<int>(SettingsPage::DatasetList))
        for(int y=27;y<43;++y)for(int x=4;x<180;++x)check(display.pixels[y*240+x]==TFT_BLACK,"dataset loading must be replaced by SD access");
    check(!mask[0] && mask[3] && mask[11] && mask[11*W],"SD silhouette corner and body");
    check(mask[5*W+2] && mask[5*W+4] && mask[6*W+6] && mask[6*W+8],"small SD lettering");
    check(!mask[3*W+3] && !mask[3*W+5] && !mask[3*W+7],"three SD contacts");
    auto ascii=[&](int left,int top,const char* value,uint16_t color) {
        for(unsigned n=0;value[n];++n)for(int y=0;y<8;++y)for(int x=0;x<8;++x) {
            const bool ink=font8x8_c64[(value[n]-32)*8+x]&(1u<<y);
            check(display.pixels[(top+y)*240+left+n*8+x]==(ink?color:TFT_BLACK),"small ASCII text pixels");
        }
    };
    if(screen==ScreenId::Menu)ascii(4,4,"MENU",TFT_LIGHTGREY);
    if(screen==ScreenId::UsbStorage)ascii(4,4,page==static_cast<int>(UsbPage::Menu)?"USB":"EXPORT",TFT_WHITE);
    if(screen==ScreenId::Logs && !loading && !dialog) {
        ascii(20,27,"20261026_120000_0",TFT_CYAN);
        ascii(4,106,"1/11",TFT_LIGHTGREY);ascii(172,106,"3527 PTS",TFT_LIGHTGREY);
        if(!sounding){model.keyPressed(UiKey::Down,201);renderer.draw(model);
        ascii(188,106,"99 PTS",TFT_LIGHTGREY);}
    }
    if(output) {
        std::printf("P6\n240 135\n255\n");
        for(auto p:display.pixels) {
            const unsigned red=(p>>11)&31,green=(p>>5)&63,blue=p&31;
            std::putchar((red<<3)|(red>>2));std::putchar((green<<2)|(green>>4));std::putchar((blue<<3)|(blue>>2));
        }
    }
    return mask;
}
}
// A completed label must remain pixel-identical across the next point's
// Waiting/Searching states. The normal off-screen canvas is the only renderer
// buffer; snapshots below exist solely in this host regression test.
void replayLabelContinuity(bool map_mode,bool japanese,int depth) {
    UiData data{};data.settings=defaultSettings();data.settings.dataset=1;
    data.settings.language=japanese?UiLanguage::Japanese:UiLanguage::English;
    data.storage.card_state=CardState::Mounted;data.dataset.state=PlaceState::Ready;
    data.place_state=PlaceState::Ready;
    std::strcpy(data.place[0],"OLD REGION");std::strcpy(data.place[1],"OLD DISTRICT");
    auto& view=data.editBrowse();view.summary.records=2;view.point_loaded=true;view.map_mode=map_mode;
    view.playing=map_mode;view.point={35.68,140.02,0,true};
    GpsUiModel model;check(model.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"place continuity initial screen");
    M5GFX display;GpsUiRenderer renderer(display);alignas(4) uint8_t backing[240*135*2+4]{};
    check(renderer.begin(depth,backing,sizeof(backing)),"place continuity renderer begin");renderer.draw(model);
    constexpr unsigned First=84*240,End=116*240;
    std::array<uint16_t,End-First> old{};
    std::copy(display.pixels.begin()+First,display.pixels.begin()+End,old.begin());
    check(std::any_of(old.begin(),old.end(),[](uint16_t color){return color!=TFT_BLACK;}),"continuity fixture actually draws the old label");
    view.index=view.target=1;view.point.latitude+=.01;
    for(auto state:{PlaceState::Waiting,PlaceState::Searching}) {
        data.place_state=state;++data.revision;
        check(model.updateContent({DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"place continuity updates current point");
        renderer.draw(model);
        check(std::equal(old.begin(),old.end(),display.pixels.begin()+First),"place rows must not blink or disappear while the next point is searched");
    }
    PlaceResult result{};result.state=PlaceState::Ready;result.request.fix=view.point;
    std::strcpy(result.lines[0],"NEW REGION");std::strcpy(result.lines[1],"NEW DISTRICT");
    completePlacePresentation(data,result);++data.revision;
    check(model.updateContent({DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"place continuity accepts completed labels");
    renderer.draw(model);
    check(!std::equal(old.begin(),old.end(),display.pixels.begin()+First),"completed lookup replaces the label instead of freezing the old name");
}

void headerOverlayContinuity(ScreenId screen,bool japanese,int depth) {
    UiData data{};data.settings=defaultSettings();data.settings.language=japanese?UiLanguage::Japanese:UiLanguage::English;
    data.storage.card_state=CardState::Mounted;data.recording.state=RecordingState::Paused;
    GpsUiModel model;check(model.setScreen({screen,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"overlay fixture screen");
    model.setBattery(72,false,true);model.tick(200);
    M5GFX display;GpsUiRenderer renderer(display);alignas(4) uint8_t backing[240*135*2+4]{};
    check(renderer.begin(depth,backing,sizeof(backing)),"overlay fixture begin");renderer.draw(model);
    const auto during=display.pixels;check(model.screenNameVisible(),"top overlay initially visible");
    checkHeaderName(display,model);
    model.tick(1200);check(!model.screenNameVisible()&&model.takeRedraw(),"overlay expires and requests redraw");renderer.draw(model);
    check(std::equal(during.begin()+16*240,during.end(),display.pixels.begin()+16*240),"overlay never covers or changes body/footer pixels");
    for(int y=0;y<16;++y)for(int x=gps_header::IconsLeft;x<240;++x)
        check(during[y*240+x]==display.pixels[y*240+x],"bell, SD and battery remain visible through the overlay");
}

void resultDialog(bool japanese, int depth) {
    const auto language=japanese?UiLanguage::Japanese:UiLanguage::English;
    M5GFX display;
    GpsUiRenderer gps_renderer(display);
    PanelRenderer panel(display);
    alignas(4) uint8_t gps_buffer[240*135*2+4]{},panel_buffer[240*135*2+4]{};
    check(gps_renderer.begin(depth,gps_buffer,sizeof(gps_buffer)) &&
          panel.begin(panel_buffer,sizeof(panel_buffer),depth),"result dialog renderers start");
    auto checkDialog=[&](ResultTone tone=ResultTone::Error){
        const auto& pixels=display.pixels;
        check(pixels[22*240+8]==TFT_WHITE && pixels[112*240+8]==TFT_WHITE,
              "result dialog has horizontal white rules");
        if (tone==ResultTone::Error) {
            check(pixels[29*240+119]==TFT_YELLOW && pixels[39*240+119]==TFT_BLACK &&
                  pixels[45*240+110]==TFT_YELLOW,"error result has a yellow triangle with black exclamation");
        } else {
            check(pixels[29*240+111]==TFT_CYAN && pixels[32*240+119]==TFT_CYAN &&
                  pixels[34*240+119]==TFT_BLACK && pixels[36*240+119]==TFT_CYAN,
                  "information result has a cyan i");
        }
        constexpr char prompt[]="HIT ANY KEY TO CONTINUE";
        for (unsigned y=0;y<8;++y) for (unsigned x=0;x<(sizeof(prompt)-1)*8;++x) {
            const auto glyph=(prompt[x/8]-32)*8+x%8;
            check(pixels[(95+y)*240+28+x]==((font8x8_c64[glyph]&(1u<<y))?TFT_LIGHTGREY:TFT_BLACK),
                  "result dialog uses the centered 8x8 ASCII dismissal prompt");
        }
        for (int y=121;y<135;++y) for (int x=0;x<240;++x)
            check(pixels[y*240+x]==TFT_BLACK,"result dialog hides the footer keys");
    };
    auto checkBodyErrorCleared=[&]{
        for(int y=22;y<118;++y)for(int x=0;x<240;++x)
            check(display.pixels[y*240+x]!=TFT_RED,"dismissed log error is not repeated in the body");
    };

    UiData data{};data.settings=defaultSettings();data.settings.language=language;
    data.result_notice="OPERATION FAILED";data.result_notice_revision=1;
    GpsUiModel gps;
    check(gps.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,
          "GPS publishes an error");
    gps_renderer.draw(gps);checkDialog();

    gps.keyPressed(UiKey::Other,1);
    data.result_notice="SETTINGS SAVED";data.result_tone=ResultTone::Information;++data.result_notice_revision;
    check(gps.updateContent({DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok &&
          gps.resultTone()==ResultTone::Information,"GPS publishes an information result");
    gps_renderer.draw(gps);checkDialog(ResultTone::Information);
    gps.keyPressed(UiKey::Escape,2);
    check(!gps.resultNotice() && gps.snapshot().action.kind==ActionKind::None,
          "dismissing information leaves the source page open");

    uint32_t generation=1;
    for(auto screen:{ScreenId::Logs,ScreenId::LogProperties,ScreenId::LogPoint,
                     ScreenId::LogStatistics,ScreenId::LogExport}) {
        auto& log=data.editBrowse();
        log.error=LogReadError::Io;
        log.export_job.phase=ExportPhase::Failed;
        log.export_job.error=ExportError::Read;
        data.result_notice=logReadErrorName(log.error);
        data.result_tone=ResultTone::Error;
        ++data.result_notice_revision;
        check(gps.setScreen({screen,DisplayMode::View,++generation,data,0,ActionResult::None})==
              OperationStatus::Ok,"GPS shows the log error on its source screen");
        gps_renderer.draw(gps);checkDialog();
        gps.keyPressed(UiKey::Enter,3);
        check(!gps.resultNotice() && gps.snapshot().action.kind==ActionKind::None,
              "closing a log error does not issue a new operation");
        gps_renderer.draw(gps);checkBodyErrorCleared();
    }

    UsbUiModel usb;UsbUiData usb_data{};usb_data.settings.language=language;
    usb_data.storage.export_job.phase=ExportPhase::Failed;usb_data.storage.export_job.error=ExportError::Close;
    usb.update(usb_data,0);
    panel.draw(usb);checkDialog();
    usb.key(UiKey::Enter);
    check(!usb.resultError() && !usb.pending(),"USB dismissal does not issue a publish command");
    panel.draw(usb);checkBodyErrorCleared();
    usb.key(UiKey::Enter);
    check(usb.action().kind==UsbActionKind::Publish,"USB can still republish after the dialog closes");

    UsbUiModel usb_list;
    usb_data.storage.export_job.phase=ExportPhase::Selecting;
    usb_data.storage.files.error=LogReadError::Io;
    usb_data.storage.files.revision=1;
    usb_list.update(usb_data,0);
    panel.draw(usb_list);checkDialog();
    usb_list.key(UiKey::Enter);
    check(!usb_list.resultError() && !usb_list.pending(),"USB list error dismisses without opening a log");
    panel.draw(usb_list);checkBodyErrorCleared();

    WifiUiModel wifi;WifiUiData wifi_data{};wifi_data.settings.language=language;
    wifi_data.storage.wifi.restart_error_revision=1;wifi.update(wifi_data,0);
    panel.draw(wifi,wifi::QrCode{});checkDialog();
    wifi.key(UiKey::Escape);
    check(!wifi.resultError() && !wifi.confirming(),"Wi-Fi dismissal does not open the exit dialog");
    ++wifi_data.storage.wifi.restart_error_revision;wifi.update(wifi_data,0);
    check(wifi.resultError(),"a second Wi-Fi restart failure opens a fresh result dialog");
}

void datasetApplyAfterError(int depth) {
    UiData data{};
    data.settings = defaultSettings();
    data.settings.language = UiLanguage::English;
    data.storage.card_state = CardState::Mounted;
    data.storage.settings_state = SettingsState::Loaded;
    auto& dataset = data.editDatasets();
    dataset.detail = true;
    dataset.id.assign("jp-tokyo");
    std::strcpy(dataset.info.language, "en");
    dataset.info.language_count=1;
    std::strcpy(dataset.info.wordbook_types[0],"en");
    GpsUiModel model;
    check(model.setScreen({ScreenId::Settings, DisplayMode::View, 1, data, 0, ActionResult::None}) == OperationStatus::Ok,
          "dataset retry fixture screen");
    model.screen_resources_.settings.page = SettingsPage::DatasetChoice;
    model.selection_=DatasetApply;
    M5GFX display;
    GpsUiRenderer renderer(display);
    alignas(4) uint8_t backing[240*135*2+4]{};
    check(renderer.begin(depth, backing, sizeof(backing)), "dataset retry fixture renderer");
    DatasetRequest failure{};failure.action=DatasetAction::Apply;failure.id=dataset.id;failure.screen_generation=1;
    check(model.datasetReadError({failure,DatasetError::IndexFailed})==OperationStatus::Ok && model.resultNotice(),
          "cache generation failure is reported through the result dialog");
    model.keyPressed(UiKey::Enter,1);
    check(!model.resultNotice() && model.snapshot().action.kind==ActionKind::None,
          "closing the error does not retry the application");
    const auto hasPixel=[&](unsigned first,unsigned end,uint16_t ink) {
        const auto& pixels=display.pixels;
        return std::find(pixels.begin()+first*240,pixels.begin()+end*240,ink)!=pixels.begin()+end*240;
    };
    renderer.draw(model);
    constexpr auto apply_y=SettingsLayout::FirstRowY+DatasetApply*SettingsLayout::RowStep;
    check(!hasPixel(27,107,TFT_RED) && !hasPixel(27,107,TFT_YELLOW) && hasPixel(apply_y,apply_y+16,TFT_CYAN),
          "the Apply row remains visible without a repeat of the error or a retry caption");
    model.keyPressed(UiKey::Enter,2);
    const auto action=model.snapshot().action;
    check(action.kind==ActionKind::Dataset && action.dataset_action==DatasetAction::Apply,"Enter still applies");
    data.recording.state=RecordingState::Recording;
    ++data.revision;
    check(model.updateContent({DisplayMode::View,1,data,action.action_id,ActionResult::Rejected})==OperationStatus::Ok,
          "the logger can block a later attempt");
    renderer.draw(model);
    check(hasPixel(apply_y,apply_y+16,TFT_DARKGREY) && !hasPixel(108,116,TFT_LIGHTGREY),
          "a blocked Apply row is grey without a separate reason caption");
}

void mapFailureLayout(bool log, bool japanese, int depth) {
    UiData data{};data.settings=defaultSettings();data.settings.dataset=1;
    data.settings.language=japanese?UiLanguage::Japanese:UiLanguage::English;
    data.storage.card_state=CardState::Mounted;data.dataset.state=PlaceState::Ready;
    data.place_state=PlaceState::NotFound;
    data.gps.fix={35.68,140.02,0,true};
    data.gps.reception=GpsReception::Fix;
    if (log) {
        auto& browse=data.editBrowse();
        browse.map_mode=true;browse.point=data.gps.fix;browse.point_loaded=true;browse.summary.records=1;
    }
    GpsUiModel model;
    check(model.setScreen({log?ScreenId::LogPoint:ScreenId::Map,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,
          "map error fixture opens the selected screen");

    map::FrameInfo frame{};
    frame.request.token=1;frame.request.screen_generation=1;frame.request.dataset_generation=data.dataset.generation;
    frame.request.session=log?map::SessionId::Log:map::SessionId::Live;
    frame.request.latitude=data.gps.fix.latitude;frame.request.longitude=data.gps.fix.longitude;
    frame.width=map::MaxWidth;frame.height=map::MaxHeight;frame.meters_per_pixel=10;
    check(model.beginMapFrame(frame.request,frame.request.buffer)==OperationStatus::Ok,"map frame borrows a buffer");
    std::memset(frame.request.buffer.data,0xaa,map::BoundaryBytes);
    check(model.commitMapFrame(frame)==OperationStatus::Ok,"map frame stays available when rendering an error");

    M5GFX display,reference;
    GpsUiRenderer renderer(display);UiCanvas expected(&reference);PixelFont font(reference);
    alignas(4) uint8_t frame_buffer[240*135*2+4]{},expected_buffer[240*135*2+4]{};
    check(renderer.begin(depth,frame_buffer,sizeof(frame_buffer)) &&
          expected.begin(depth,expected_buffer,sizeof(expected_buffer)) && font.begin(),"map failure renderers start");

    renderer.draw(model);
    check(display.pixels[40*240+80]==TFT_WHITE,"a valid map remains visible for region code zero");
    auto checkMessage=[&](const char* first, const char* second=nullptr) {
        ++data.revision;
        check(model.updateContent({DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,
              "map failure is delivered to the UI");
        renderer.draw(model);
        const auto role=japanese?TextRole::UiLarge:TextRole::Ascii8x16;
        expected.fillSprite(TFT_BLACK);
        font.draw(expected,(240-PixelFont::width(first,role))/2,second?50:60,first,role,TFT_WHITE);
        if(second)font.draw(expected,(240-PixelFont::width(second,role))/2,70,second,role,TFT_WHITE);
        expected.pushSprite(0,0);
        check(std::equal(display.pixels.begin()+18*240,display.pixels.begin()+119*240,reference.pixels.begin()+18*240),
              "map body contains only the centered localized message in the correct font");
    };
    data.map.error=map::Error::ReadError;
    checkMessage(japanese?"地図を読み込めません":"MAP READ ERROR");
    check(model.mapFrame().image().bytes(),"a read error hides the retained frame in the renderer");
    data.map.error=map::Error::None;
    if(log) {
        data.editBrowse().error=LogReadError::Corrupt;
        checkMessage(japanese?"ログの記録データが破損してい":"RECORD CRC / DATA ERROR",japanese?"ます":nullptr);
        data.editBrowse().error=LogReadError::None;
    }
    data.dataset.state=PlaceState::Unselected;
    checkMessage(japanese?"データセット":"DATASET",japanese?"未選択":"UNSELECTED");
}

void clockSyncWarning(int depth) {
    M5GFX display;
    GpsUiRenderer renderer(display);
    alignas(4) uint8_t backing[240*135*2+4]{};
    check(renderer.begin(depth,backing,sizeof(backing)), "clock warning renderer starts");
    UiData data{};
    data.settings = defaultSettings();
    GpsUiModel model;
    check(model.setScreen({ScreenId::LivePlace,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,
          "live clock warning fixture");
    model.tick(1200);
    model.setClockUtc(true,1000,true);
    renderer.draw(model);
    const auto verified = display.pixels;
    model.takeRedraw();
    model.setClockUtc(true,1000,false);
    check(model.takeRedraw(), "a provenance change within one second requests redraw");
    renderer.draw(model);
    bool warning_visible = false;
    for (unsigned y=0; y<16; ++y) for (unsigned x=0; x<240; ++x) {
        const auto pixel = y*240+x;
        if (x>=gps_header::ClockWarningX && x<gps_header::ClockWarningX+8)
            warning_visible |= display.pixels[pixel]==TFT_YELLOW;
        else check(display.pixels[pixel]==verified[pixel], "warning leaves the header time and icons in place");
    }
    check(warning_visible, "the unverified clock has a yellow warning beside it");
    model.setClockUtc(true,1000,true);
    renderer.draw(model);
    for (unsigned i=0;i<16*240;++i)
        check(display.pixels[i]==verified[i], "GPS synchronization removes the warning");
}

void datasetHeaderPositions(bool japanese, int depth) {
    UiData data{};
    data.settings=defaultSettings();
    data.settings.language=japanese?UiLanguage::Japanese:UiLanguage::English;
    data.storage.card_state=CardState::Mounted;
    data.settings.dataset=1;
    std::strcpy(data.settings.wordbook_language,"en-latn-na");
    auto& dataset=data.editDatasets();
    dataset.count=2;
    dataset.page=7;
    dataset.has_newer=true;
    dataset.rows[0].id.assign("jp-est-y2020-12");
    dataset.rows[1].id.assign("jp-tokyo");
    data.storage.selected_dataset=dataset.rows[0].id;

    M5GFX display;
    GpsUiRenderer renderer(display);
    alignas(4) uint8_t backing[240*135*2+4]{};
    check(renderer.begin(depth,backing,sizeof(backing)),"dataset position fixture renderer");
    const auto checkPosition=[&](const char* caption) {
        const unsigned x0=gps_header::TitleRight-PixelFont::width(caption,TextRole::UI);
        for (unsigned cell=0;caption[cell];++cell) for (unsigned y=0;y<8;++y) for (unsigned x=0;x<8;++x) {
            const bool ink=(font8x8_c64[(caption[cell]-32)*8+x] & (1u<<y))!=0;
            const auto offset=(SettingsLayout::HeaderTextY+y)*240+x0+cell*8+x;
            check((display.pixels[offset]!=TFT_BLACK)==ink,"dataset position is right-aligned in the header");
        }
    };
    GpsUiModel list;
    check(list.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,
          "dataset list fixture");
    list.screen_resources_.settings.page=SettingsPage::DatasetList;
    renderer.draw(list);
    for (int y=27;y<43;++y)for (int x=4;x<236;++x)
        check(display.pixels[y*240+x]==TFT_BLACK,"unloaded list does not report an empty result");
    list.screen_resources_.settings.dataset.list_loaded=true;
    renderer.draw(list);
    checkPosition("PAGE 8+");
    M5GFX reference;
    UiCanvas canvas(&reference);PixelFont font(reference);
    alignas(4) uint8_t expected[240*135*2+4]{};
    check(canvas.begin(depth,expected,sizeof(expected)) && font.begin(),"dataset dictionary reference");
    canvas.fillSprite(TFT_BLACK);
    font.draw(canvas,148,27,"en-latn-…",TextRole::UI,TFT_CYAN);
    canvas.pushSprite(0,0);
    for(unsigned y=27;y<35;++y)for(unsigned x=148;x<228;++x)
        check(display.pixels[y*240+x]==reference.pixels[y*240+x],"applied dictionary fits its nine ASCII cells with ellipsis");
    for(unsigned y=41;y<49;++y)for(unsigned x=148;x<228;++x)
        check(display.pixels[y*240+x]==TFT_BLACK,"inactive dataset does not display a dictionary");
    check(display.pixels[30*240+228]==TFT_GREEN,"the applied dictionary leaves room for its green check");

    DatasetRequest empty{};
    empty.action=DatasetAction::Open;
    empty.token=1;
    empty.screen_generation=1;
    check(list.beginDatasetRead(empty,empty.buffer)==OperationStatus::Ok,"empty dataset file read");
    datasetResultMemory(empty)->revision=empty.token;
    check(list.commitDatasetRead({empty,DatasetError::None})==OperationStatus::Ok,"empty dataset result published");
    renderer.draw(list);
    bool empty_message=false;
    for (int y=27;y<43;++y)for (int x=4;x<236;++x)
        empty_message|=display.pixels[y*240+x]==TFT_YELLOW;
    check(empty_message,"a completed empty result displays the empty message");

    dataset={};
    dataset.detail=true;
    dataset.id.assign("jp-tokyo");
    std::strcpy(dataset.info.title,"Tokyo");
    GpsUiModel detail;
    check(detail.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,
          "data info fixture");
    detail.screen_resources_.settings.page=SettingsPage::DatasetDetail;
    const DatasetDetailLayout layout(dataset,japanese);
    const auto renderPosition=[&](unsigned first) {
        char caption[24];
        std::snprintf(caption,sizeof(caption),"%u/%u",first+1,layout.count());
        renderer.draw(detail);
        checkPosition(caption);
        for(unsigned y=SettingsLayout::FirstRowY;y<118;++y)
            for(unsigned x=4;x<20;++x)
                check(display.pixels[y*240+x]!=TFT_CYAN,"the text view has no selection marker at the left edge");
    };
    renderPosition(0);
    detail.keyPressed(UiKey::Right,200);
    renderPosition(SettingsLayout::VisibleRows);
    for (unsigned i=0;i<layout.count();++i)detail.keyPressed(UiKey::Right,201);
    renderPosition(layout.lastFirstRow());

    const auto guide=detail.shortcutGuide();
    unsigned end=4;
    for (unsigned i=0;i<guide.size();++i) {
        check(guide[i].key!=UiKey::Enter,"the data info footer does not advertise a selection action");
        end+=shortcutWidth(guide[i].key);
    }
    for (unsigned y=121;y<135;++y)for (unsigned x=end;x<240;++x)
        check(display.pixels[y*240+x]==TFT_BLACK,"dataset footer contains only the advertised key symbols");
}

int main(int argc,char** argv) {
    try {
        if(argc==2 && std::strcmp(argv[1],"--usb-activity")==0) {
            for(int depth:{4,16}) sdAvailability(depth);
            std::puts("PASS: USB activity, SD status and borrowed frames in all modes at 4 and 16 bits");
            return 0;
        }
        if(argc==3) {
            const bool active=std::atoi(argv[2])!=0;const char* screen=argv[1];
            const bool notice=std::strstr(screen,"notice-")!=nullptr,alert=notice||std::strstr(screen,"alert-")!=nullptr;
            const auto selected=std::strstr(screen,"usb")?ScreenId::UsbStorage:std::strstr(screen,"settings")?ScreenId::Settings:
                std::strstr(screen,"gps")?ScreenId::GpsLogger:std::strstr(screen,"logs")?ScreenId::Logs:std::strstr(screen,"map")?ScreenId::Map:ScreenId::LivePlace;
            render(selected,0,active,std::strstr(screen,"-ja")!=nullptr,4,false,true,72,false,true,false,
                config::LogReplayDefaultSpeed,false,false,alert,false,notice);
            return 0;
        }
        const auto reference=render(ScreenId::LivePlace,0,false,false,4);
        for(bool ja:{false,true})for(int depth:{4,16})clockEntryLayout(ja,depth);
        std::puts("PASS: shared GPS/USB/Wi-Fi manual clock fields in both languages and color depths");
        for(bool ja:{false,true})for(int depth:{4,16})wifiWebQrGuidance(ja,depth);
        std::puts("PASS: Wi-Fi QR instructions and a full IPv4 address fit in both languages and color depths");
        for(int depth:{4,16}) { sdAvailability(depth); startupLayout(depth); }
        for(int depth:{4,16})bleLayout(depth);
        std::puts("PASS: BLE header, status rows, passkey and context-specific footer in both color depths");
        UsbUiModel usb;
        WifiUiModel wifi;
        BleUiModel ble;
        panelScreenPower(usb);
        panelScreenPower(wifi);
        panelScreenPower(ble);
        std::puts("PASS: manual screen-off and wake-only key handling for USB, Wi-Fi and BLE");
        panelAutoOffScenarios();
        std::puts("PASS: panel auto-off during connections, PIN wake and local recovery");
        std::puts("PASS: common header divider and SD availability in all modes and color depths");
        unsigned cases=0;
        for(bool ja:{false,true})for(int depth:{4,16})for(bool active:{false,true}) {
            for(auto screen:{ScreenId::LivePlace,ScreenId::Map,ScreenId::GpsLogger,ScreenId::Logs,ScreenId::LogPoint,ScreenId::LogProperties,ScreenId::LogStatistics,ScreenId::Menu}) {
                check(render(screen,0,active,ja,depth)==reference,"screen changes the card shape");++cases;
            }
            check(render(ScreenId::LogPoint,-1,active,ja,depth)==reference,"log map changes the card shape");++cases;
            for(unsigned page=0;page<=static_cast<unsigned>(SettingsPage::Clock);++page) {
                check(render(ScreenId::Settings,page,active,ja,depth)==reference,"settings page changes the card shape");++cases;
            }
            for(unsigned page=0;page<=static_cast<unsigned>(UsbPage::Busy);++page) {
                check(render(ScreenId::UsbStorage,page,active,ja,depth)==reference,"USB page changes the card shape");++cases;
            }
            check(render(ScreenId::LivePlace,0,active,ja,depth,true)==reference,"dialog changes brightness of access icon");++cases;
        }
        for(bool ja:{false,true})for(int depth:{4,16})for(bool playing:{false,true})
            for(bool reverse:{false,true})for(unsigned rate=0;rate<replay::SpeedCount;++rate) {
                check(render(ScreenId::LogPoint,-1,true,ja,depth,false,false,72,false,true,false,rate,reverse,playing)==reference,"replay controls change SD icon");++cases;
            }
        for(int percent:{-1,0,10,20,72,100})for(bool charging:{false,true})
            for(auto screen:{ScreenId::LivePlace,ScreenId::GpsLogger,ScreenId::Settings,ScreenId::UsbStorage}) {
                check(render(screen,0,true,false,4,false,false,percent,charging)==reference,"battery state changes the SD shape");++cases;
            }
        for(auto screen:{ScreenId::LivePlace,ScreenId::GpsLogger,ScreenId::Settings,ScreenId::UsbStorage}) {
            check(render(screen,0,false,false,4,false,false,72,true,false)==reference,"unknown charging state changes SD shape");++cases;
        }
        for(auto screen:{ScreenId::LogPoint,ScreenId::LogStatistics,ScreenId::UsbStorage,ScreenId::Settings}) {
            const int page=screen==ScreenId::UsbStorage?static_cast<int>(UsbPage::Files):screen==ScreenId::Settings?static_cast<int>(SettingsPage::DatasetList):0;
            check(render(screen,page,true,false,4,false,false,72,false,true,true)==reference,"loading changes common status");++cases;
        }
        for(auto screen:{ScreenId::LivePlace,ScreenId::Map,ScreenId::GpsLogger,ScreenId::Logs,ScreenId::LogProperties,ScreenId::LogStatistics,ScreenId::Settings})
            for(bool ja:{false,true})for(int depth:{4,16})for(bool sounding:{false,true}){
                check(render(screen,0,true,ja,depth,false,false,72,false,true,false,config::LogReplayDefaultSpeed,false,false,true,sounding)==reference,"armed/ringing bell preserves SD icon");++cases;
            }
        for(auto screen:{ScreenId::LivePlace,ScreenId::Map,ScreenId::GpsLogger,ScreenId::Logs})
            for(bool ja:{false,true})for(int depth:{4,16})headerOverlayContinuity(screen,ja,depth);
        std::puts("PASS: 16 header-only overlay cases; body/footer and status icons remain pixel-identical across expiry");
        for(bool map_mode:{false,true})for(bool ja:{false,true})for(int depth:{4,16})replayLabelContinuity(map_mode,ja,depth);
        std::puts("PASS: 8 log label continuity cases; Ready/Waiting/Searching pixel identity and completed replacement, text/map, both languages and color depths");
        for (int depth : {4,16}) clockSyncWarning(depth);
        std::puts("PASS: unverified clock warning appears and clears in both color depths");
        for (bool ja : {false,true})for (int depth : {4,16})datasetHeaderPositions(ja,depth);
        std::puts("PASS: dataset row and page positions are in the header and footer contains only keys");
        for (bool ja : {false,true})for (int depth : {4,16})resultDialog(ja,depth);
        std::puts("PASS: error and information dialog pixels and isolated dismissal");
        for (bool log : {false,true})for (bool ja : {false,true})for (int depth : {4,16})mapFailureLayout(log,ja,depth);
        std::puts("PASS: live/log maps center localized errors and retain normal drawing for region zero");
        for (int depth : {4,16}) datasetApplyAfterError(depth);
        std::puts("PASS: dataset error appears once and Apply remains available when allowed");
        std::printf("PASS: %u renderer cases; common shortcut footer and SD/battery header on all screens/pages, battery thresholds/charging/unknown, loading, dialogs, languages and 4/16-bit pixels\n",cases);
    } catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
