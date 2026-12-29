#include <array>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <Preferences.h>
#include "BootMode.h"
#include "apps/usb/UsbUiModel.h"
#include "task/ui/GpsUiModel.h"
#include "task/storage/usb/UsbBlockIo.h"
#include "task/storage/usb/tinyusb/MscBuffer.h"
using namespace geoputer;
namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
void persistence() {
    Preferences::records.clear(); Preferences::fail_open = Preferences::fail_read = Preferences::fail_write = false;
    BootMode mode = BootMode::UsbStorage;
    check(loadBootMode(mode) && mode == BootMode::GpsLogger, "absent boot flag defaults to normal mode");
    Preferences::records["geoputer/config"] = {42,17};
    check(saveBootMode(BootMode::UsbStorage) && loadBootMode(mode) && mode == BootMode::UsbStorage, "USB boot flag persists");
    check(Preferences::records["geoputer/config"] == std::vector<unsigned char>({42,17}), "mode writes leave the settings record intact");
    Preferences::fail_write = true;
    check(!saveBootMode(BootMode::GpsLogger) && loadBootMode(mode) && mode == BootMode::UsbStorage, "failed flag save retains USB mode");
    Preferences::fail_write = false;
    check(saveBootMode(BootMode::GpsLogger) && loadBootMode(mode) && mode == BootMode::GpsLogger, "exit flag survives reboot");
    Preferences::records["geoputer/boot_mode"][3] ^= 1;
    check(!loadBootMode(mode) && mode == BootMode::GpsLogger, "damaged flag falls back to normal mode");
    check(!saveBootMode(static_cast<BootMode>(9)), "unknown mode cannot be saved");
    Preferences::fail_open = true;
    check(!loadBootMode(mode) && mode == BootMode::GpsLogger && !saveBootMode(BootMode::UsbStorage), "NVS open failures never select USB accidentally");
    Preferences::fail_open = false;
    Preferences::fail_read = true;
    check(!loadBootMode(mode) && mode == BootMode::GpsLogger, "NVS read error defaults to normal mode");
    Preferences::fail_read = false;
}
void ui() {
    UiData data{}; data.settings = defaultSettings(); data.storage.settings_state = SettingsState::Loaded;
    auto openMode = [&](GpsUiModel& model) {
        model.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None});
        for (unsigned n=0;n<SettingsSystemRow;++n) model.keyPressed(UiKey::Down,n+2);
        model.keyPressed(UiKey::Enter,20);
    };
    auto selectRestart = [&](GpsUiModel& model) {
        while (model.snapshot().selected_setting < SystemRestartRow)
            model.keyPressed(UiKey::Down,25+model.snapshot().selected_setting);
    };
    GpsUiModel draft; openMode(draft);
    draft.keyPressed(UiKey::Right,22);
    check(draft.editDirty() && draft.systemSettingValue(SystemBootModeRow)==1,
          "mode changes remain local until confirmed");
    draft.keyPressed(UiKey::Escape,23);
    check(!draft.systemSettingValue(SystemBootModeRow) && !draft.editing(), "Escape discards the preview");
    selectRestart(draft);
    draft.keyPressed(UiKey::Enter,29);
    check(draft.dialog().kind()==DialogKind::RestartSystem && !draft.confirmChoice(),
          "restart alone is available with no changes and defaults to Cancel");
    draft.keyPressed(UiKey::Enter,30);
    draft.keyPressed(UiKey::Escape,31);
    check(draft.snapshot().page==SettingsPage::Root && draft.snapshot().selected_setting==SettingsSystemRow,
          "System back preserves the root selection");

    GpsUiModel model; openMode(model);
    model.keyPressed(UiKey::Right,22);
    model.keyPressed(UiKey::Down,23);
    auto action=model.snapshot().action;
    check(action.kind==ActionKind::SaveBootMode && action.system_value==static_cast<uint8_t>(BootMode::UsbStorage) &&
          model.snapshot().selected_setting==SystemGpsSourceRow && !model.confirming(),
          "leaving the mode row saves independently of restart");
    data.boot_mode=BootMode::UsbStorage;
    model.updateContent({DisplayMode::View,1,data,action.action_id,ActionResult::Applied});
    model.keyPressed(UiKey::Down,24);
    model.keyPressed(UiKey::Right,25);
    model.keyPressed(UiKey::Enter,26);
    action=model.snapshot().action;
    check(action.kind==ActionKind::SaveBlePhy && action.system_value==static_cast<uint8_t>(BlePhy::TwoM),
          "PHY is saved from System using Enter");
    model.updateContent({DisplayMode::View,1,data,action.action_id,ActionResult::Rejected});
    check(model.systemSettingValue(SystemBlePhyRow)==static_cast<uint8_t>(BlePhy::OneM), "rejected PHY save retains value");
    selectRestart(model);
    model.keyPressed(UiKey::Enter,29);
    check(model.dialog().kind()==DialogKind::RestartSystem, "restart after save opens a separate dialog");
    data.recording.state=RecordingState::Recording;
    model.updateContent({DisplayMode::View,1,data,0,ActionResult::None});
    check(!model.dialog().actionEnabled(), "recording disables an open restart confirmation");
    model.keyPressed(UiKey::Right,30); model.keyPressed(UiKey::Enter,31);
    check(model.snapshot().action.kind==ActionKind::None, "disabled dialog cannot request restart");
    for (auto state : {RecordingState::Recording,RecordingState::Paused,RecordingState::Starting}) {
        data.recording.state=state; GpsUiModel blocked; openMode(blocked); selectRestart(blocked);
        blocked.keyPressed(UiKey::Enter,30);
        check(!blocked.confirming(), "recording, paused and starting block Restart");
    }
    data.recording.state=RecordingState::Stopped;
    data.storage.log.closing=true; check(!systemRestartAllowed(data),"closing blocks restart"); data.storage.log.closing=false;
    data.storage.log.buffered=1; check(!systemRestartAllowed(data),"buffered points block restart"); data.storage.log.buffered=0;
    data.storage.log.open=true; check(!systemRestartAllowed(data),"retained session blocks restart"); data.storage.log.open=false;
    data.recording.pending=true; check(!systemRestartAllowed(data),"pending sample blocks restart"); data.recording.pending=false;
    data.storage.busy=true; check(!systemRestartAllowed(data),"storage job blocks restart"); data.storage.busy=false;
    data.editDatasets().loading=true; check(!systemRestartAllowed(data),"dataset read blocks restart"); data.editDatasets().loading=false;
    data.storage.settings_state=SettingsState::Unavailable;
    model.updateContent({DisplayMode::View,1,data,0,ActionResult::None});
    model.keyPressed(UiKey::Enter,32); model.keyPressed(UiKey::Right,33); model.keyPressed(UiKey::Enter,34);
    action=model.snapshot().action;
    check(action.kind==ActionKind::RestartSystem && action.confirmed,"restart uses saved settings without requiring NVS writes");
    data.restarting=true;
    model.updateContent({DisplayMode::View,1,data,action.action_id,ActionResult::Applied});
    model.keyPressed(UiKey::Escape,35); model.tick(100000);
    check(model.snapshot().page==SettingsPage::System && model.snapshot().action.kind==ActionKind::None,
          "accepted restart blocks navigation and sleep until reset");
    UsbUiModel usb; usb.update(UsbUiData{},0);
    UsbUiData clock_wait{};
    clock_wait.clock.required=true;
    clock_wait.clock.waiting_gps=true;
    clock_wait.clock.hint_valid=true;
    clock_wait.clock.hint={2026,11,26,12,34};
    UsbUiModel gated;gated.update(clock_wait,0);
    gated.key(UiKey::Enter);
    check(!gated.clockEntry().waiting() && gated.action().kind==UsbActionKind::None,
          "Enter opens USB time entry before USB export is available");
    gated.key(UiKey::Escape);
    check(gated.clockEntry().waiting(),"Escape returns USB to startup GPS wait");
    gated.key(UiKey::Enter);
    for(unsigned i=0;i<4;++i)gated.key(UiKey::Down);
    gated.key(UiKey::Enter);
    check(gated.action().kind==UsbActionKind::Clock && gated.action().clock.command==ModeClockCommand::SetLocal &&
          gated.action().clock.time.year==2026,
          "USB manual clock input is sent to the application");
    check(!usb.confirming() && usb.usbPage()==UsbPage::Menu, "USB boot shows menu independent of GIS");
    for (auto key : {UiKey::OpenGpsLogger,UiKey::OpenSettings,UiKey::OpenLogs,UiKey::Other,UiKey::DeleteLog}) usb.key(key);
    check(usb.action().kind == UsbActionKind::None, "normal shortcuts cannot leave the USB screen");
    usb.key(UiKey::Escape); usb.key(UiKey::Right); usb.key(UiKey::Enter);
    check(usb.action().kind == UsbActionKind::Exit, "exit requests flag save and reboot through Storage");
}
void exportUi() {
    UsbUiData data{};data.storage.usb.ready=true;data.storage.usb.connected=true;
    UsbUiModel ui;ui.update(data,0);
    UsbUiModel exit;exit.update(data,0);
    exit.key(UiKey::Escape);exit.key(UiKey::Right);
    check(exit.dialog().actionEnabled() && exit.dialog().selected(),"connected PC does not disable explicitly confirmed exit");
    exit.update(data,0,ActionResult::None);
    check(exit.dialog().selected(),"USB state updates do not clear the selected Exit choice");
    exit.key(UiKey::Enter);
    check(exit.action().kind==UsbActionKind::Exit,
          "exit can be requested without an OS eject notification");
    ui.key(UiKey::Enter);
    check(ui.confirming() && ui.dialog().kind()==DialogKind::DisconnectUsbForExport &&
          !ui.dialog().selected() && ui.action().kind==UsbActionKind::None,
          "connected export asks before disconnecting and defaults to Cancel");
    ui.key(UiKey::Enter);
    check(!ui.confirming() && ui.action().kind==UsbActionKind::None,
          "Cancel leaves USB published");
    ui.key(UiKey::Enter);ui.key(UiKey::Escape);
    check(!ui.confirming() && ui.action().kind==UsbActionKind::None,
          "Escape cancels disconnection without starting an export");
    ui.key(UiKey::Enter);ui.key(UiKey::Right);ui.key(UiKey::Enter);
    check(ui.action().kind==UsbActionKind::Begin,
          "Continue requests asynchronous USB disconnection and preparation");
    auto ack=[&](ExportPhase phase) {
        const auto id=ui.action().id;data.storage.export_job.phase=phase;
        ui.update(data,id,ActionResult::Applied);
    };
    ack(ExportPhase::Preparing);
    check(ui.usbPage()==UsbPage::Busy,"confirmed export enters preparation immediately");
    data.storage.usb.local=true;data.storage.files.revision=7;data.storage.files.count=4;data.storage.files.has_older=true;
    for(unsigned n=0;n<4;++n)std::strcpy(data.storage.files.names[n],"20261017_093012_0.gps.dat");
    ack(ExportPhase::Selecting);
    check(ui.usbPage()==UsbPage::Files,"prepared local storage exposes file selection");
    ui.key(UiKey::Down);ui.key(UiKey::Down);ui.key(UiKey::Enter);
    check(ui.usbPage()==UsbPage::Format && ui.usbFile()==2,"file selection is pinned before choosing format");
    ui.key(UiKey::Left);ui.key(UiKey::Down);ui.key(UiKey::Enter);
    check(ui.action().kind==UsbActionKind::Start && ui.action().format==ExportFormat::Kml &&
          ui.action().index==2,"format request preserves selected file and list revision");
    ack(ExportPhase::Running);ui.key(UiKey::Escape);ui.key(UiKey::Enter);
    check(ui.usbPage()==UsbPage::Progress && ui.action().kind==UsbActionKind::None,"conversion blocks premature publish and exit");
    data.storage.usb.local=false;ack(ExportPhase::Complete);
    data.storage.usb.connected=true;ui.update(data,0,ActionResult::None);
    check(ui.usbPage()==UsbPage::Menu && data.storage.export_job.phase==ExportPhase::Complete,
          "successful export returns to USB menu while retaining its result");
    ui.key(UiKey::Enter);
    check(ui.confirming() && ui.dialog().kind()==DialogKind::DisconnectUsbForExport,
          "another export can start directly from the success menu");
    data.storage.usb.ejected=true;ui.update(data,0,ActionResult::None);
    UsbUiModel completed;completed.update(data,0);
    completed.key(UiKey::Escape);completed.key(UiKey::Right);completed.key(UiKey::Enter);
    check(completed.action().kind==UsbActionKind::Exit,
          "logger return remains available from the success menu");
    UsbUiData disconnected{};disconnected.storage.usb.ready=true;
    UsbUiModel direct;direct.update(disconnected,0);direct.key(UiKey::Enter);
    check(!direct.confirming() && direct.action().kind==UsbActionKind::Begin,
          "disconnected export starts without the disconnection confirmation");
}
void blocks() {
    std::array<uint8_t,1536> disk{}, expected{}; unsigned reads=0,writes=0;
    for (unsigned n=0;n<disk.size();++n) disk[n]=static_cast<uint8_t>(n*31u);
    auto read=[&](uint8_t* p,uint32_t sector,uint32_t count){++reads;if(!count || sector>=3 || count>3-sector)return false;std::memcpy(p,disk.data()+sector*512,count*512);return true;};
    auto write=[&](const uint8_t* p,uint32_t sector,uint32_t count){++writes;if(!count || sector>=3 || count>3-sector)return false;std::memcpy(disk.data()+sector*512,p,count*512);return true;};
    std::array<uint8_t,1200> data{};
    check(transferUsbBlocks(3,0,500,data.data(),800,false,read,write)==800 &&
          !std::memcmp(data.data(),disk.data()+500,800), "cross-sector unaligned reads preserve byte order");
    expected=disk; std::fill(data.begin(),data.end(),0x5a);std::fill(expected.begin()+500,expected.begin()+1300,0x5a);
    check(transferUsbBlocks(3,0,500,data.data(),800,true,read,write)==800 && disk==expected,
          "partial writes preserve neighboring sector bytes");
    reads=writes=0;
    check(transferUsbBlocks(3,2,500,data.data(),20,true,read,write)==-1 && !reads && !writes,
          "entire invalid write range is rejected before touching SD");
    check(transferUsbBlocks(3,UINT32_MAX,UINT32_MAX,data.data(),512,false,read,write)==-1 && !reads,
          "address arithmetic cannot wrap into the start of the card");
    check(transferUsbBlocks(3,3,0,nullptr,0,false,read,write)==0, "empty I/O at the end is bounded");
    check(transferUsbBlocks(3,0,0,data.data(),512,true,read,write)==512 && !reads && writes==1,
          "full-sector writes require no read-modify-write");
    auto failRead=[](uint8_t*,uint32_t,uint32_t){return false;}; auto failWrite=[](const uint8_t*,uint32_t,uint32_t){return false;};
    check(transferUsbBlocks(3,0,0,data.data(),512,false,failRead,write)==-1, "read failures propagate");
    check(transferUsbBlocks(3,0,0,data.data(),512,true,read,failWrite)==-1, "write failures propagate");
    uint32_t random=91;
    for (unsigned n=0;n<1000;++n) {
        random=random*1664525u+1013904223u; const unsigned start=random%1536;
        random=random*1664525u+1013904223u; const unsigned count=random%std::min<unsigned>(1200,1536-start)+1;
        const bool writing=n%2;
        expected=disk;
        if (writing) { for(unsigned i=0;i<count;++i)data[i]=static_cast<uint8_t>(n+i);std::copy_n(data.begin(),count,expected.begin()+start); }
        check(transferUsbBlocks(3,start/512,start%512,data.data(),count,writing,read,write)==static_cast<int32_t>(count), "random block transfer completes");
        check(writing?disk==expected:!std::memcmp(data.data(),expected.data()+start,count), "block transfers match the reference byte array");
    }
    constexpr unsigned bulkSectors=GEOPUTER_MSC_BUFFER_BYTES/512;
    static_assert(bulkSectors==24);
    std::array<uint8_t,GEOPUTER_MSC_BUFFER_BYTES> bulkDisk{},bulkData{};
    unsigned bulkReads=0,bulkWrites=0;
    auto bulkRead=[&](uint8_t* p,uint32_t sector,uint32_t count){
        ++bulkReads;check(sector==0 && count==bulkSectors,"aligned read uses one 24-sector operation");
        std::memcpy(p,bulkDisk.data(),bulkDisk.size());return true;
    };
    auto bulkWrite=[&](const uint8_t* p,uint32_t sector,uint32_t count){
        ++bulkWrites;check(sector==0 && count==bulkSectors,"aligned write uses one 24-sector operation");
        std::memcpy(bulkDisk.data(),p,bulkDisk.size());return true;
    };
    for(unsigned n=0;n<bulkData.size();++n)bulkData[n]=static_cast<uint8_t>(n*17u);
    check(transferUsbBlocks(bulkSectors,0,0,bulkData.data(),bulkData.size(),true,bulkRead,bulkWrite)==GEOPUTER_MSC_BUFFER_BYTES &&
          bulkDisk==bulkData && bulkReads==0 && bulkWrites==1,"12 KiB write uses the MSC buffer directly");
    bulkData.fill(0);
    check(transferUsbBlocks(bulkSectors,0,0,bulkData.data(),bulkData.size(),false,bulkRead,bulkWrite)==GEOPUTER_MSC_BUFFER_BYTES &&
          bulkDisk==bulkData && bulkReads==1 && bulkWrites==1,"12 KiB read uses the MSC buffer directly");
}
}
void testUsbMode() { persistence(); ui(); exportUi(); blocks(); }
