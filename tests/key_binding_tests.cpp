#include <stdexcept>
#include <string>
#include <cstring>
#include "task/ui/KeyBindings.h"
#include "task/ui/GpsUiModel.h"
#include "task/ui/ScreenNavigation.h"
#include "LogReplay.h"
using namespace geoputer;
namespace { void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);} }
void testKeyBindings() {
    UiData data{};data.settings=defaultSettings();data.storage.card_state=CardState::Mounted;
    data.gps.reception=GpsReception::Fix;data.gps.fix.valid=true;
    data.recording.state=RecordingState::Recording;
    const char keys[]={'1','2','3','4','0'};
    for(bool fn:{false,true}) {
        for(unsigned i=0;i<MenuCount;++i) {
            ScreenId target;check(screenShortcut(mapPhysicalKey(keys[i],fn),target) && target==MenuScreens[i].screen,"numeric root destination");
        }
        check(mapPhysicalKey('s',fn)==UiKey::ScreenOff && mapPhysicalKey('g',fn)==UiKey::GpsControl && mapPhysicalKey('p',fn)==UiKey::Playback,"S/G system controls and P playback");
        check(mapPhysicalKey('`',fn)==UiKey::Escape,"Fn-free physical Esc");
        check(mapPhysicalKey('+',fn)==UiKey::ZoomIn && mapPhysicalKey('=',fn)==UiKey::ZoomIn && mapPhysicalKey('-',fn)==UiKey::ZoomOut,"physical plus/equal and minus zoom bindings");
        check(mapPhysicalKey('v',fn)==UiKey::Other && mapPhysicalKey('\t',fn)==UiKey::Tab,"V removed and ASCII Tab normalized");
        check(mapPhysicalKey(' ',fn)==UiKey::Other && mapPhysicalKey('z',fn)==UiKey::Other,"former Space/Z bindings removed");
        check(mapPhysicalKey(';',fn)==UiKey::Up && mapPhysicalKey('.',fn)==UiKey::Down && mapPhysicalKey(',',fn)==UiKey::Left && mapPhysicalKey('/',fn)==UiKey::Right,"direction aliases");
        check(mapLicenseKey('.',fn,true)==UiKey::Right && mapLicenseKey(',',fn,true)==UiKey::Left && mapLicenseKey('.',fn,false)==UiKey::Down,"license angle bracket overrides");
    }
    for(auto from:{ScreenId::LivePlace,ScreenId::Map,ScreenId::GpsLogger,ScreenId::Logs,ScreenId::Settings,ScreenId::Menu}) {
        for(unsigned i=0;i<MenuCount;++i) {
            GpsUiModel ui;ui.setScreen({from,DisplayMode::View,1,data,0,ActionResult::None});
            ui.keyPressed(mapPhysicalKey(keys[i],false),1);auto a=ui.snapshot().action;
            check(from==MenuScreens[i].screen?a.kind==ActionKind::None:a.kind==ActionKind::ChangeScreen && a.target==MenuScreens[i].screen,"direct root transition");
            check(ui.data().recording.state==RecordingState::Recording,"navigation changed recording");
        }
        GpsUiModel ui;ui.setScreen({from,DisplayMode::View,1,data,0,ActionResult::None});
        ui.keyPressed(UiKey::Escape,1);auto a=ui.snapshot().action;
        check(a.kind==ActionKind::ChangeScreen && a.target==(from==ScreenId::LivePlace?ScreenId::Menu:ScreenId::LivePlace),"only Live Esc opens selector; other roots return Live");
    }
    for(auto from:{ScreenId::LivePlace,ScreenId::Map,ScreenId::GpsLogger,ScreenId::Logs,ScreenId::Settings,ScreenId::Menu}) {
        GpsUiModel ui;ui.setScreen({from,DisplayMode::View,1,data,0,ActionResult::None});
        ui.keyPressed(UiKey::Back,1);const auto action=ui.snapshot().action;
        check(from==ScreenId::LivePlace?action.kind==ActionKind::None:
            action.kind==ActionKind::ChangeScreen && action.target==ScreenId::LivePlace,"Del is Back everywhere and inert on Live");
    }
    for(char physical:{'r'}) {
        const auto mapped=mapPhysicalKey(physical,false);bool delivered=false;
        for(auto key:LocalShortcutKeys)delivered|=mapped==key;
        check(delivered,"R is included in the actual UI poller's dispatch table");
    }
    check(mapPhysicalKey('m',false)==UiKey::Other,"former M menu key removed");
    for(unsigned i=0;i<MenuCount;++i) {
        GpsUiModel cycle;cycle.setScreen({MenuScreens[i].screen,DisplayMode::View,1,data,0,ActionResult::None});
        cycle.keyPressed(UiKey::Tab,1);
        check(cycle.snapshot().action.kind==ActionKind::ChangeScreen && cycle.snapshot().action.target==MenuScreens[(i+1)%MenuCount].screen,"Tab cycles all top-level numeric destinations and wraps");
    }
    GpsUiModel selector;selector.setScreen({ScreenId::Menu,DisplayMode::View,1,data,0,ActionResult::None});
    selector.keyPressed(UiKey::Tab,1);check(selector.snapshot().action.target==ScreenId::LivePlace,"MENU Tab begins at first numeric destination");
    GpsUiModel back;back.setScreen({ScreenId::GpsLogger,DisplayMode::View,1,data,0,ActionResult::None});
    back.keyPressed(UiKey::Back,1);check(back.snapshot().action.kind==ActionKind::ChangeScreen && back.snapshot().action.target==ScreenId::LivePlace,"GPS Del returns to main");
    for(unsigned i=0;i<MenuCount;++i) {
        GpsUiModel ui;ui.setScreen({ScreenId::Menu,DisplayMode::View,1,data,0,ActionResult::None});
        for(unsigned row=0;row<i;++row)ui.keyPressed(UiKey::Down,1);
        ui.keyPressed(UiKey::Enter,2);check(ui.snapshot().action.target==MenuScreens[i].screen,"menu selection equals shortcut");
    }
    for(auto child:{ScreenId::Settings}) {
        GpsUiModel ui;ui.setScreen({child,DisplayMode::View,1,data,0,ActionResult::None});
        if(child==ScreenId::Settings)ui.keyPressed(UiKey::Enter,1);
        for(char key:keys)ui.keyPressed(mapPhysicalKey(key,false),2);
        ui.keyPressed(UiKey::Tab,2);
        check(ui.snapshot().action.kind==ActionKind::None,"settings child screens ignore numeric shortcuts");
        ui.keyPressed(UiKey::GpsControl,3);check(ui.confirming(),"G works on child screens too");
        ui.keyPressed(UiKey::OpenLivePlace,4);check(ui.snapshot().action.kind==ActionKind::None,"modal owns numeric shortcuts");
        ui.keyPressed(UiKey::Escape,5);check(!ui.confirming(),"modal Esc cancels");
        ui.keyPressed(UiKey::ScreenOff,6);check(ui.snapshot().action.kind==ActionKind::Sleep,"S on child screen");
    }
    GpsUiModel sleeping;sleeping.setScreen({ScreenId::Map,DisplayMode::Background,1,data,0,ActionResult::None});
    sleeping.keyPressed(UiKey::GpsControl,1);auto wake=sleeping.snapshot().action;
    check(wake.kind==ActionKind::Wake && !sleeping.confirming(),"first wake key performs no operation");
    sleeping.updateContent({DisplayMode::View,1,data,wake.action_id,ActionResult::Applied});
    check(sleeping.snapshot().screen==ScreenId::Map && sleeping.snapshot().action.kind==ActionKind::None,"wake preserves screen");
    auto text=[](const UiShortcutGuide& row) {
        std::string result;
        for(unsigned i=0;i<row.size();++i) {
            const auto key=row[i].key;
            const char c=key==UiKey::Escape?'@':key==UiKey::Enter?'!':key==UiKey::Tab?'~':key==UiKey::Left?'<':key==UiKey::Right?'>':
                key==UiKey::Up?'^':key==UiKey::Down?'v':shortcutCharacter(key);
            check(c!=0 && key!=UiKey::Back && key!=UiKey::Tab,"footer contains only explicit shortcut keys");result+=c;
        }
        check(result.empty() || (result.front()!=' ' && result.back()!=' ' && result.find("  ")==std::string::npos),"only one separator between nonempty groups");
        check(4+row.pixelWidth()<=236,"footer fits the display");return result;
    };
    const auto tone=[](const GpsUiModel& model, UiKey key) {
        const auto row=model.shortcutGuide();
        for(unsigned i=0;i<row.size();++i)if(row[i].key==key)return static_cast<int>(row[i].tone);
        return -1;
    };
    for(const auto sample:{std::pair{ScreenId::LivePlace,"@SG 12340"},
            {ScreenId::Map,"@SG 12340 +-"},{ScreenId::GpsLogger,"@SG 12340 !"},
            {ScreenId::Logs,"@SG 12340 !DE^v"},{ScreenId::Menu,"@SG 12340 !^v"},
            {ScreenId::Settings,"@SG 12340 !^v"},{ScreenId::LogProperties,"@SG 123 !E"},
            {ScreenId::LogStatistics,"@SG 123 R"},{ScreenId::Boot,"@"}}) {
        GpsUiModel ui;ui.setScreen({sample.first,DisplayMode::View,1,data,0,ActionResult::None});
        check(text(ui.shortcutGuide())==sample.second,"root/global/numeric/local footer order");
    }
    auto enterTone=[](const GpsUiModel& model) {
        const auto row=model.shortcutGuide();
        for(unsigned i=0;i<row.size();++i)if(row[i].key==UiKey::Enter)return int(row[i].tone);
        return -1;
    };
    GpsUiModel enter;enter.setScreen({ScreenId::LivePlace,DisplayMode::View,1,data,0,ActionResult::None});
    check(enterTone(enter)==-1,"LIVE has no Enter action");
    enter.setScreen({ScreenId::LogProperties,DisplayMode::View,2,data,0,ActionResult::None});
    check(enterTone(enter)==int(ShortcutTone::Disabled),"empty properties disable Enter");
    auto enter_data=data;enter_data.editBrowse().summary.records=1;
    enter.setScreen({ScreenId::LogProperties,DisplayMode::View,3,enter_data,0,ActionResult::None});
    check(enterTone(enter)==int(ShortcutTone::Normal),"nonempty properties enable Enter");
    enter_data.editBrowse().loading=true;
    enter.setScreen({ScreenId::Logs,DisplayMode::View,4,enter_data,0,ActionResult::None});
    check(enterTone(enter)==int(ShortcutTone::Disabled),"loading list disables Enter");
    enter_data.boot.complete=true;
    enter.setScreen({ScreenId::Boot,DisplayMode::View,5,enter_data,0,ActionResult::None});
    check(enterTone(enter)==int(ShortcutTone::Normal),"completed boot advertises Enter");
    enter.setScreen({ScreenId::Settings,DisplayMode::View,6,data,0,ActionResult::None});
    for(unsigned i=0;i<settingsRootIndex(SettingsRootItem::Licenses);++i)enter.keyPressed(UiKey::Down,10+i);
    enter.keyPressed(UiKey::Enter,20);
    check(enter.viewingLicenses() && enterTone(enter)==-1,"license scrolling has no Enter action");
    GpsUiModel settings;settings.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None});
    settings.keyPressed(UiKey::Enter,1);check(text(settings.shortcutGuide())=="@SG <>^v","scalar advertises direct edit and row navigation without Enter");
    settings.keyPressed(UiKey::Right,2);check(text(settings.shortcutGuide())=="@SG !<>^v","dirty scalar keeps row navigation and optional Enter confirmation");
    data.editBrowse().summary.records=100;data.editBrowse().target=10;data.dataset.state=PlaceState::Ready;data.settings.dataset=1;
    data.storage.log.open=false;
    GpsUiModel point;point.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None});
    check(text(point.shortcutGuide())=="@SG 123 BE<>^v","text viewer local ordering");
    point.keyPressed(UiKey::GpsControl,1);check(point.dialog().kind()==DialogKind::GpsControl,"G opens GPS choices");
    check(text(point.shortcutGuide())=="@S !<>","the confirmation retains S and excludes navigation shortcuts");
    point.keyPressed(UiKey::Back,2);check(!point.confirming(),"Del cancels view menu");
    data.editBrowse().map_mode=true;
    point.setScreen({ScreenId::LogPoint,DisplayMode::View,2,data,0,ActionResult::None});
    check(text(point.shortcutGuide())=="@SG 123 BE+-P<>^v","map viewer local ordering");
    for(auto screen:{ScreenId::LogProperties,ScreenId::LogPoint,ScreenId::LogStatistics}) {
        for(const auto& item:LogViewShortcuts) {
            GpsUiModel local;local.setScreen({screen,DisplayMode::View,1,data,0,ActionResult::None});
            local.keyPressed(item.key,1);const auto action=local.snapshot().action;
            const bool current=selectedLogView(screen,data,item.action);
            check(current?action.kind==ActionKind::None:action.kind==ActionKind::Browse && action.browse_action==item.action,
                  "child numeric keys select local views, never top-level screens");
        }
        GpsUiModel local;local.setScreen({screen,DisplayMode::View,1,data,0,ActionResult::None});
        local.keyPressed(UiKey::OpenLogs,1);local.keyPressed(UiKey::OpenSettings,2);
        check(local.snapshot().action.kind==ActionKind::None,"4/0 stay inactive in log child views");
        local.keyPressed(UiKey::GpsControl,3);local.keyPressed(UiKey::OpenMap,4);local.keyPressed(UiKey::Tab,5);
        check(local.confirming() && local.snapshot().action.kind==ActionKind::None,"modal owns child numeric keys");
    }
    auto unavailable=data;unavailable.settings.dataset=0;
    GpsUiModel blocked;blocked.setScreen({ScreenId::LogProperties,DisplayMode::View,1,unavailable,0,ActionResult::None});
    blocked.keyPressed(UiKey::OpenMap,1);
    check(blocked.snapshot().action.kind==ActionKind::None,"local map shortcut blocked without dataset");
    for(unsigned i=0;i<blocked.shortcutGuide().size();++i)if(blocked.shortcutGuide()[i].key==UiKey::OpenMap)
        check(blocked.shortcutGuide()[i].tone==ShortcutTone::Disabled,"unavailable map number is grey");
    unavailable=data;unavailable.editBrowse().loading=true;
    for(const auto& item:LogViewShortcuts) {
        GpsUiModel loading;loading.setScreen({ScreenId::LogProperties,DisplayMode::View,1,unavailable,0,ActionResult::None});
        loading.keyPressed(item.key,1);check(loading.snapshot().action.kind==ActionKind::None,"local view changes wait for current read");
    }
    auto tab_data=data;tab_data.editBrowse().loading=false;tab_data.editBrowse().error=LogReadError::None;
    tab_data.editBrowse().map_mode=false;
    for(const auto sample:{std::pair{ScreenId::LogProperties,BrowseAction::Text},
                          {ScreenId::LogPoint,BrowseAction::Map},{ScreenId::LogStatistics,BrowseAction::Text}}) {
        GpsUiModel cycle;cycle.setScreen({sample.first,DisplayMode::View,1,tab_data,0,ActionResult::None});
        cycle.keyPressed(UiKey::Tab,1);
        check(cycle.snapshot().action.kind==ActionKind::Browse && cycle.snapshot().action.browse_action==sample.second,"Tab chooses next local numeric view and wraps stats to text");
    }
    tab_data.editBrowse().map_mode=true;
    GpsUiModel map_cycle;map_cycle.setScreen({ScreenId::LogPoint,DisplayMode::View,1,tab_data,0,ActionResult::None});
    map_cycle.keyPressed(UiKey::Tab,1);check(map_cycle.snapshot().action.browse_action==BrowseAction::Statistics,"map Tab selects statistics");
    tab_data.editBrowse().map_mode=false;tab_data.settings.dataset=0;
    GpsUiModel skip;skip.setScreen({ScreenId::LogPoint,DisplayMode::View,1,tab_data,0,ActionResult::None});
    skip.keyPressed(UiKey::Tab,1);check(skip.snapshot().action.browse_action==BrowseAction::Statistics,"Tab skips unavailable local map");
    tab_data.editBrowse().summary.records=0;
    GpsUiModel only;only.setScreen({ScreenId::LogStatistics,DisplayMode::View,1,tab_data,0,ActionResult::None});
    only.keyPressed(UiKey::Tab,1);check(only.snapshot().action.kind==ActionKind::None,"Tab does not reopen its only available destination");
    const auto only_guide=only.shortcutGuide();
    for(unsigned i=0;i<only_guide.size();++i)check(only_guide[i].key!=UiKey::Tab,"Tab remains an implicit key without a footer mark");
    tab_data=data;tab_data.editBrowse().loading=true;
    GpsUiModel loading_tab;loading_tab.setScreen({ScreenId::LogPoint,DisplayMode::View,1,tab_data,0,ActionResult::None});
    loading_tab.keyPressed(UiKey::Tab,1);check(loading_tab.snapshot().action.kind==ActionKind::None,"Tab waits for the current log read");
    GpsUiModel boot_tab;boot_tab.setScreen({ScreenId::Boot,DisplayMode::View,1,data,0,ActionResult::None});
    boot_tab.keyPressed(UiKey::Tab,1);check(boot_tab.snapshot().action.kind==ActionKind::None,"Boot has no numeric Tab navigation");
    GpsUiModel wake_tab;wake_tab.setScreen({ScreenId::Map,DisplayMode::Background,1,data,0,ActionResult::None});
    wake_tab.keyPressed(UiKey::Tab,1);check(wake_tab.snapshot().action.kind==ActionKind::Wake,"first Tab only wakes display");
    // While playing, directional keys change playback, including at point edges.
    data.editBrowse().playing=true;data.editBrowse().target=data.editBrowse().index=0;
    GpsUiModel first_while_playing;
    first_while_playing.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None});
    check(tone(first_while_playing,UiKey::FirstPoint)==int(ShortcutTone::Normal),
          "B is available at the first point while it can pause playback");
    first_while_playing.keyPressed(UiKey::FirstPoint,1);
    check(first_while_playing.snapshot().action.kind==ActionKind::Browse &&
          first_while_playing.snapshot().action.browse_action==BrowseAction::Point &&
          first_while_playing.snapshot().action.browse_index==0,"B keeps the jump-and-pause action at the first point");
    for(const auto sample:{std::pair{UiKey::Up,BrowseAction::ReplayFaster},
            {UiKey::Down,BrowseAction::ReplaySlower},{UiKey::Left,BrowseAction::ReplayReverse}}) {
        GpsUiModel ui;ui.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None});
        ui.keyPressed(sample.first,1);check(ui.snapshot().action.kind==ActionKind::Browse &&
            ui.snapshot().action.browse_action==sample.second,"PLAY directions are controls even at first point");
    }
    data.editBrowse().replay_reverse=true;data.editBrowse().target=data.editBrowse().index=99;
    GpsUiModel backwards;backwards.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None});
    backwards.keyPressed(UiKey::Right,1);check(backwards.snapshot().action.browse_action==BrowseAction::ReplayForward,"Right selects forward at the last point");
    data.editBrowse().replay_speed=replay::SpeedCount-1;
    GpsUiModel fastest;fastest.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None});
    check(tone(fastest,UiKey::Up)==int(ShortcutTone::Disabled) &&
          tone(fastest,UiKey::Down)==int(ShortcutTone::Normal),"rate maximum grays Up");
    fastest.keyPressed(UiKey::Up,1);check(fastest.snapshot().action.kind==ActionKind::None,"rate maximum ignores repeated Up");
    data.editBrowse().replay_speed=0;
    GpsUiModel slowest;slowest.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None});
    check(tone(slowest,UiKey::Up)==int(ShortcutTone::Normal) &&
          tone(slowest,UiKey::Down)==int(ShortcutTone::Disabled),"rate minimum grays Down");
    slowest.keyPressed(UiKey::Down,1);check(slowest.snapshot().action.kind==ActionKind::None,"rate minimum ignores repeated Down");
    data.editBrowse().playing=false;data.editBrowse().target=data.editBrowse().index=50;
    for(const auto sample:{std::pair{UiKey::Left,49u},{UiKey::Right,51u},{UiKey::Up,40u},{UiKey::Down,60u}}) {
        GpsUiModel ui;ui.setScreen({ScreenId::LogPoint,DisplayMode::View,1,data,0,ActionResult::None});
        ui.keyPressed(sample.first,1);check(ui.snapshot().action.browse_action==BrowseAction::Point &&
            ui.snapshot().action.browse_index==sample.second,"PAUSE directions keep one/ten point navigation");
    }
    data.editBrowse().replay_speed=config::LogReplayDefaultSpeed;data.editBrowse().replay_reverse=false;
    auto read_error=data;read_error.editBrowse().error=LogReadError::Io;read_error.editBrowse().target=0;
    GpsUiModel unavailable_playback;
    unavailable_playback.setScreen({ScreenId::LogPoint,DisplayMode::View,1,read_error,0,ActionResult::None});
    check(tone(unavailable_playback,UiKey::Playback)==int(ShortcutTone::Disabled),
          "playback is gray after a failed log read");
    unavailable_playback.keyPressed(UiKey::Playback,1);
    check(unavailable_playback.snapshot().action.kind==ActionKind::None,"disabled playback sends no request");
    check(tone(unavailable_playback,UiKey::FirstPoint)==int(ShortcutTone::Normal),
          "first point remains available for retry after a read failure");
    unavailable_playback.keyPressed(UiKey::FirstPoint,2);
    check(unavailable_playback.snapshot().action.kind==ActionKind::Browse &&
          unavailable_playback.snapshot().action.browse_action==BrowseAction::Point &&
          unavailable_playback.snapshot().action.browse_index==0,"B retries the failed first point");
    GpsUiModel stats;stats.setScreen({ScreenId::LogStatistics,DisplayMode::View,1,data,0,ActionResult::None});
    stats.keyPressed(mapPhysicalKey('r',false),1);check(stats.snapshot().action.browse_action==BrowseAction::Recalculate,"R requests statistics refresh");
    for (bool from_point : {false, true}) {
        UiData scanning = data;
        scanning.editBrowse().loading = true;
        scanning.editBrowse().statistics_from_point = from_point;
        GpsUiModel progress;
        progress.setScreen({ScreenId::LogStatistics, DisplayMode::View, 1, scanning, 0, ActionResult::None});
        check(tone(progress, UiKey::Recalculate) == int(ShortcutTone::Disabled), "R is grey while scanning");
        progress.keyPressed(UiKey::Recalculate, 1);
        check(progress.snapshot().action.kind == ActionKind::None, "R does not restart an active scan");
        progress.keyPressed(UiKey::Escape, 2);
        const auto back = progress.snapshot().action;
        check(back.kind == ActionKind::ChangeScreen && back.target == (from_point ? ScreenId::LogPoint : ScreenId::LogProperties),
              "statistics returns to its origin while scanning");
    }
    GpsUiModel modal;modal.setScreen({ScreenId::GpsLogger,DisplayMode::View,1,data,0,ActionResult::None});
    modal.keyPressed(UiKey::Enter,1);check(text(modal.shortcutGuide())=="@S !<>","GPS choices show Escape, S and local keys");
    check(text(sleeping.shortcutGuide())=="@SG 12340 +-","wake restores footer");
    UiData export_data=data;export_data.recording.state=RecordingState::Stopped;
    auto& export_view=export_data.editBrowse();export_view={};export_view.error=LogReadError::None;
    export_view.count=1;export_view.list_records[0]=12;export_view.revision=1;
    std::strcpy(export_view.names[0],"20261121_100000_0.gps.dat");
    GpsUiModel exporter;exporter.setScreen({ScreenId::Logs,DisplayMode::View,1,export_data,0,ActionResult::None});
    exporter.keyPressed(mapPhysicalKey('e',false),1);
    auto export_action=exporter.snapshot().action;
    check(export_action.kind==ActionKind::Browse && export_action.browse_action==BrowseAction::Export &&
          export_action.browse_index==0,"E selects a saved log for export");
    export_view.export_job.phase=ExportPhase::Selecting;
    exporter.setScreen({ScreenId::LogExport,DisplayMode::View,2,export_data,export_action.action_id,ActionResult::Applied});
    exporter.keyPressed(UiKey::Down,2);exporter.keyPressed(UiKey::Enter,3);
    export_action=exporter.snapshot().action;
    check(export_action.kind==ActionKind::Browse && export_action.browse_action==BrowseAction::StartExport &&
          export_action.browse_index==1,"format selection requests KML");
    export_view.export_job.phase=ExportPhase::Running;
    exporter.updateContent({DisplayMode::View,2,export_data,export_action.action_id,ActionResult::Applied});
    exporter.keyPressed(UiKey::Escape,4);
    check(exporter.snapshot().action.kind==ActionKind::None,"running export cannot leave its screen");
    export_view.export_job.phase=ExportPhase::Complete;++export_data.revision;
    exporter.updateContent({DisplayMode::View,2,export_data,0,ActionResult::None});
    exporter.keyPressed(UiKey::Escape,5);
    check(exporter.snapshot().action.kind==ActionKind::ChangeScreen &&
          exporter.snapshot().action.target==ScreenId::Logs,"completed export returns to log list");
    data.boot.maintenance=true;GpsUiModel maintenance;maintenance.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None});
    for(auto key:{UiKey::GpsControl,UiKey::OpenMap,UiKey::Tab})maintenance.keyPressed(key,1);
    check(!maintenance.confirming() && maintenance.snapshot().action.kind==ActionKind::None,"maintenance blocks GPS and navigation shortcuts");
    maintenance.keyPressed(UiKey::Escape,2);check(maintenance.dialog().kind()==DialogKind::RestartLogger,"maintenance exit preserved");
}
