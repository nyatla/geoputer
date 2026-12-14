#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <unistd.h>
#include "BootStatus.h"
#include "task/storage/StorageDirectories.h"
#include "task/ui/GpsUiModel.h"

using namespace geoputer;
namespace {
void check(bool ok, const char* detail) { if (!ok) throw std::runtime_error(detail); }
BootStatus ready() {
    BootStatus result{};
    result.set(BootItem::Display, BootCheckState::Passed, "240X135");
    result.set(BootItem::Tasks, BootCheckState::Passed, "4T/5Q");
    result.set(BootItem::GPS, BootCheckState::Passed, "UART OK");
    result.settings(SettingsState::Loaded);
    result.card(CardState::Mounted);
    result.dataset(PlaceState::Ready);
    return result;
}
}

void testBoot() {
    char card[]="/tmp/geoputer-setup-XXXXXX";
    check(mkdtemp(card)!=nullptr,"temporary SD root");
    char root[160];std::snprintf(root,sizeof(root),"%s/geoputer",card);
    char foreign[160];std::snprintf(foreign,sizeof(foreign),"%s/launcher.bin",card);
    auto* file=std::fopen(foreign,"wb");check(file!=nullptr,"foreign SD file");
    check(std::fputs("launcher",file)>=0 && !std::fclose(file),"foreign file write");
    check(storage_directories::check(root)==storage_directories::State::Missing,"missing GeoPuter root requires setup");
    check(storage_directories::create(root) && storage_directories::check(root)==storage_directories::State::Ready,
          "setup creates the four GeoPuter directories");
    check(storage_directories::create(root),"setup is repeatable");
    file=std::fopen(foreign,"rb");check(file!=nullptr,"setup preserves Launcher data");std::fclose(file);
    char sub[180];for(const char* suffix:{"/dataset","/logs","/export"}){std::snprintf(sub,sizeof(sub),"%s%s",root,suffix);check(!rmdir(sub),"remove test directory");}
    check(!rmdir(root) && !std::remove(foreign) && !rmdir(card),"remove test card");

    for(const auto prompt:{BootSetupPrompt::Format,BootSetupPrompt::Directories}) {
        GpsUiModel setup;UiData data{};data.settings=defaultSettings();data.boot.setup_prompt=prompt;
        data.revision=1;
        check(setup.setScreen({ScreenId::Boot,DisplayMode::View,1,data,0,ActionResult::None})==OperationStatus::Ok,"boot setup screen");
        // The App publishes the prompt after its first Boot screen acknowledgement.
        UpdateUiContent update{};update.generation=1;update.mode=DisplayMode::View;data.revision=2;update.data=data;
        check(setup.updateContent(update)==OperationStatus::Ok && setup.confirming(),"boot setup opens confirmation");
        setup.keyPressed(UiKey::Enter,1);
        check(setup.snapshot().action.kind==ActionKind::BootSetup && !setup.snapshot().action.confirmed,
              "default choice declines SD modification");
        data.boot.setup_prompt=BootSetupPrompt::None;data.revision=3;
        update.data=data;update.processed_action_id=setup.snapshot().action.action_id;update.action_result=ActionResult::Applied;
        check(setup.updateContent(update)==OperationStatus::Ok && !setup.confirming(),"decline closes setup prompt");
        data.boot.setup_prompt=prompt;data.revision=4;update.data=data;update.processed_action_id=0;update.action_result=ActionResult::None;
        check(setup.updateContent(update)==OperationStatus::Ok && setup.confirming(),"prompt can be shown again next boot");
        setup.keyPressed(UiKey::Right,2);setup.keyPressed(UiKey::Enter,3);
        check(setup.snapshot().action.kind==ActionKind::BootSetup && setup.snapshot().action.confirmed,
              "explicit right and Enter accepts setup");
    }

    BootStatus progress{};
    check(!progress.finish(), "pending checks cannot report Ready");
    progress = ready();
    progress.set(BootItem::Dataset, BootCheckState::Checking, "OPENING");
    check(!progress.finish(), "dataset validation must return before Ready");
    progress.dataset(PlaceState::Ready);
    check(progress.finish() && !progress.hasIssues() && progress.holdMs() == 2000, "normal startup finishes without waiting for GPS fix");
    progress.dataset(PlaceState::Unselected);
    check(progress.finish() && !progress.hasIssues() && progress.holdMs()==2000 &&
          !std::strcmp(progress.checks[static_cast<unsigned>(BootItem::Dataset)].detail,"NONE"),
          "unselected is a normal completed boot check, without warning delay");
    progress.settings(SettingsState::Defaults);
    check(!progress.hasIssues(), "first boot default settings are not an error");
    progress.card(CardState::NoCard);
    progress.dataset(PlaceState::NoCard);
    check(progress.finish() && progress.hasIssues() && progress.holdMs() == 5000, "no SD warns and completes startup");
    progress.settings(SettingsState::Loaded);
    check(progress.checks[static_cast<unsigned>(BootItem::Settings)].state == BootCheckState::Passed,
          "SD failure does not overwrite valid NVS outcome");
    progress = ready();
    progress.settings(SettingsState::Invalid);
    check(progress.finish() && progress.hasIssues() &&
          progress.checks[static_cast<unsigned>(BootItem::SD)].state == BootCheckState::Passed,
          "invalid NVS does not overwrite valid SD outcome");
    for (const auto state : {PlaceState::DatasetMissing,  PlaceState::EncodingError, PlaceState::DataError,
                             PlaceState::TooManyChunks, PlaceState::OutOfMemory, PlaceState::MetadataError, PlaceState::VersionError, PlaceState::NoCard}) {
        progress = ready(); progress.dataset(state);
        check(progress.finish() && progress.hasIssues(), "dataset errors are visible and nonfatal");
        GpsUiModel degraded;UiData data{};data.settings=defaultSettings();data.boot=progress;
        degraded.setScreen({ScreenId::Boot,DisplayMode::View,1,data,0,ActionResult::None});
        degraded.keyPressed(UiKey::Enter,1);
        check(degraded.snapshot().action.kind==ActionKind::ChangeScreen && degraded.snapshot().action.target==ScreenId::LivePlace,
              "every dataset failure, including unavailable SD, permits boot acknowledgement");
    }

    GpsUiModel ui;
    UiData screen_data{};
    SetUiScreen command{};
    command.data = screen_data;
    command.screen = ScreenId::Boot;
    command.mode = DisplayMode::View;
    command.generation = 1;
    screen_data.revision = 1;
    screen_data.settings = defaultSettings();
    check(ui.setScreen(command) == OperationStatus::Ok, "Boot is a valid screen");
    ui.tick(100); ui.tick(100000);
    for (auto key : {UiKey::Enter, UiKey::Back, UiKey::Other, UiKey::OpenSettings, UiKey::Up, UiKey::Down, UiKey::Left, UiKey::Right}) ui.keyPressed(key, 100001);
    check(ui.snapshot().action.kind == ActionKind::None, "unfinished boot neither sleeps nor accepts screen/menu actions");
    UpdateUiContent update{};
    update.generation = 1; update.mode = DisplayMode::View; UiData update_data = screen_data; update.data = update_data;
    update_data.revision = 2; update_data.boot = ready(); update_data.boot.finish();
    check(ui.updateContent(update) == OperationStatus::Ok, "App can publish completed startup checks");
    ui.keyPressed(UiKey::OpenSettings, 100002);
    check(ui.snapshot().action.kind == ActionKind::None, "2 cannot bypass boot acknowledgement");
    ui.keyPressed(UiKey::Enter, 100003);
    const auto action = ui.snapshot().action;
    check(action.kind == ActionKind::ChangeScreen && action.target == ScreenId::LivePlace, "Enter requests Live Place only after completion");
    command.screen = ScreenId::LivePlace; command.generation = 2;
    screen_data = update_data; command.processed_action_id = action.action_id;
    command.action_result = ActionResult::Applied;
    check(ui.setScreen(command) == OperationStatus::Ok, "App acknowledges boot completion and sets Live Place");
    ui.tick(200000);
    check(ui.snapshot().action.kind == ActionKind::None, "long startup cannot immediately put Live Place to sleep");
    ui.tick(215000);
    check(ui.snapshot().action.kind == ActionKind::Sleep, "idle timeout starts after leaving Boot");
    // A held ESC can precede the first App screen, and must survive that setup.
    GpsUiModel held;
    held.keyPressed(UiKey::Escape, 1);
    command = {}; command.data = screen_data; command.screen=ScreenId::Boot;command.mode=DisplayMode::View;
    command.generation=1;screen_data.settings=defaultSettings();
    check(held.setScreen(command)==OperationStatus::Ok, "early ESC does not block the initial screen");
    check(held.snapshot().action.kind==ActionKind::Maintenance && held.notificationPending(),
          "ESC held before Boot is retained and notifies App");
    const auto held_action=held.snapshot().action;
    command.screen=ScreenId::Settings;command.generation=2;screen_data.boot.maintenance=true;
    screen_data.storage.busy=true; // Settings have not been read yet.
    command.processed_action_id=held_action.action_id;command.action_result=ActionResult::Applied;
    check(held.setScreen(command)==OperationStatus::Ok && !held.confirming(),
          "startup ESC can show maintenance while NVS/SD initialization is pending");
    held.keyPressed(UiKey::Enter,2);held.keyPressed(UiKey::Enter,3);
    check(!held.editing() && held.snapshot().action.kind==ActionKind::None,
          "settings cannot be saved before startup NVS restoration completes");
    command={};command.data=screen_data;command.screen=ScreenId::Boot;command.mode=DisplayMode::View;command.generation=1;
    screen_data.settings=defaultSettings();
    for(const auto key:{UiKey::Other,UiKey::Back}) {
        GpsUiModel unrelated;unrelated.keyPressed(key,1);unrelated.setScreen(command);unrelated.keyPressed(key,2);
        check(unrelated.snapshot().action.kind==ActionKind::None,"Unmapped keys and Del cannot select maintenance at boot");
    }
    for (const bool fatal : {false,true}) {
        GpsUiModel recovery;
        screen_data.boot={};screen_data.boot.complete=false;
        if(fatal) screen_data.boot.dataset(PlaceState::DatasetMissing);
        check(recovery.setScreen(command)==OperationStatus::Ok,"boot/error screen setup");
        recovery.keyPressed(UiKey::Enter,2);
        check(recovery.snapshot().action.kind==ActionKind::None,"unfinished/fatal Boot cannot enter Live Place");
        recovery.keyPressed(UiKey::Escape,3);
        const auto entry=recovery.snapshot().action;
        check(entry.kind==ActionKind::Maintenance && entry.target==ScreenId::Settings,
              "ESC requests maintenance during checks and fatal startup errors");
        command.screen=ScreenId::Settings;command.generation=2;
        screen_data.boot.maintenance=true;
        screen_data.dataset={PlaceState::TooManyChunks,2000,1500};
        command.processed_action_id=entry.action_id;command.action_result=ActionResult::Applied;
        check(recovery.setScreen(command)==OperationStatus::Ok,
              "maintenance menus remain accessible even with an unusable dataset");
        recovery.tick(500000);recovery.tick(600000);
        const auto sleep=recovery.snapshot().action;
        check(sleep.kind==ActionKind::Sleep && recovery.snapshot().screen==ScreenId::Settings,
              "maintenance follows the inactivity timeout on the Settings screen");
        recovery.updateContent({DisplayMode::Background,2,screen_data,sleep.action_id,ActionResult::Applied});
        recovery.keyPressed(UiKey::Other,600000);
        const auto wake=recovery.snapshot().action;
        check(wake.kind==ActionKind::Wake,"the first maintenance key only wakes the screen");
        recovery.updateContent({DisplayMode::View,2,screen_data,wake.action_id,ActionResult::Applied});
        recovery.keyPressed(UiKey::Enter,600001);
        check(recovery.snapshot().page==SettingsPage::Operation,"maintenance reuses operation settings");
        recovery.keyPressed(UiKey::Escape,600002);
        recovery.keyPressed(UiKey::Escape,600003);
        check(recovery.dialog().kind()==DialogKind::RestartLogger && !recovery.confirmChoice(),
              "maintenance exit opens a Cancel-default restart confirmation");
        recovery.keyPressed(UiKey::Enter,600004);
        check(!recovery.confirming() && recovery.snapshot().action.kind==ActionKind::None,"cancel keeps maintenance settings open");
        recovery.keyPressed(UiKey::Escape,600005);recovery.keyPressed(UiKey::Right,600006);recovery.keyPressed(UiKey::Enter,600007);
        check(recovery.snapshot().action.kind==ActionKind::RestartLogger && recovery.snapshot().action.confirmed,
              "confirmed maintenance exit requests reboot instead of entering the faulty dataset");
        command.screen=ScreenId::Boot;command.generation=1;command.processed_action_id=0;command.action_result=ActionResult::None;
        screen_data={};screen_data.settings=defaultSettings();
    }
    GpsUiModel usb;
    usb.keyPressed(UiKey::Escape,1);
    command.screen=ScreenId::UsbStorage;
    check(usb.setScreen(command)==OperationStatus::InvalidRequest,
          "GPS UI rejects USB screens; USB has its own boot UI");
    for (const bool recording : {false,true}) {
        GpsUiModel runtime;
        command.screen=ScreenId::LivePlace;
        screen_data.storage.card_state=CardState::NoCard;
        screen_data.recording.state=recording?RecordingState::Recording:RecordingState::Stopped;
        runtime.setScreen(command);runtime.keyPressed(UiKey::Back,8);runtime.keyPressed(UiKey::Other,9);
        check(runtime.snapshot().action.kind==ActionKind::None,"runtime Del/unmapped keys do not enter maintenance");
        runtime.keyPressed(UiKey::Escape,10);
        check(runtime.snapshot().action.kind==ActionKind::ChangeScreen && runtime.snapshot().action.target==ScreenId::Menu,
              "runtime errors use maintenance when stopped and normal settings while recording");
    }
    GpsUiModel healthy;
    screen_data.storage.card_state=CardState::Mounted;screen_data.recording.state=RecordingState::Stopped;
    screen_data.gps.fix.valid=true;screen_data.gps.reception=GpsReception::Fix;
    healthy.setScreen(command);healthy.keyPressed(UiKey::Escape,20);
    check(healthy.snapshot().action.kind==ActionKind::ChangeScreen && healthy.snapshot().action.target==ScreenId::Menu,"healthy Live Place opens Settings with ESC");

}
