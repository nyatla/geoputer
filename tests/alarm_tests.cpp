#include "alarm/AlarmEngine.h"
#include "alarm/CellNeighborhood.h"
#include "task/ui/GpsUiModel.h"
#include "task/ui/AlarmText.h"
#include <cstring>
#include <stdexcept>
#include <cstdio>
using namespace geoputer;
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
alarm::Observation observation(uint32_t code,unsigned agree=9) {return {code,uint8_t(agree),9};}
void engineTests() {
    alarm::Settings s;s.enabled=true;s.judgement=alarm::Judgement::Immediate;alarm::Engine engine;
    check(!engine.observe(observation(1),s),"first position quietly establishes baseline");
    check(engine.observe(observation(2,1),s) && engine.observe(observation(1,1),s),"immediate reports each center region crossing");
    check(!engine.observe(observation(1),s),"moving cells within the same region is not a crossing");
    check(!engine.observe(observation(0),s),"undefined code never becomes an alert destination");
    engine.reset();s.judgement=alarm::Judgement::Standard;engine.observe(observation(1),s);
    for(unsigned i=0;i<100;++i)check(!engine.observe(observation(i%2+1,6),s),"six votes and boundary oscillation never change the accepted region");
    check(engine.observe(observation(2,7),s),"standard changes at seven of nine cells without waiting for a timer");
    check(!engine.observe(observation(2),s) && !engine.observe(observation(1,6),s),"duplicate candidate and weak return crossing stay quiet");
    check(engine.observe(observation(1,7),s),"return crossing requires the same seven-cell threshold");
    check(engine.observe(observation(3,8),s),"third region uses the same threshold");
    check(!engine.observe({},s) && !engine.observe(observation(1,6),s),"loss does not fabricate a region or lower the threshold");
    check(engine.observe(observation(1,7),s),"recovered samples can establish a real crossing");
    engine.reset();s.judgement=alarm::Judgement::Confirmed;engine.observe(observation(1),s);
    check(!engine.observe(observation(2,8),s) && engine.observe(observation(2),s),"confirmed waits for all nine cells");
    auto bad=observation(3);bad.valid_points=8;check(!engine.observe(bad,s),"invalid vote totals cannot trigger");
    bad=observation(3,8);bad.valid_points=8;check(!engine.observe(bad,s),"missing cell does not reduce confirmed denominator");
    s.enabled=false;check(!engine.observe(observation(3),s),"disabled notifications stay silent");
    alarm::Cell cell;
    for(int unit:{512,4096,8192,100000})for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x) {
        check(alarm::neighborCell(20*unit,70*unit,x,y,unit,unit*2,cell) && cell.x==20*unit+x && cell.y==70*unit+y,
              "neighbors are exactly one source cell for all resolutions and latitude");
    }
    check(alarm::neighborCell(1800,100,1,0,10,20,cell) && cell.x==-1799,"east neighbor wraps across date line");
    check(alarm::neighborCell(-1800,100,-1,0,10,20,cell) && cell.x==1799,"west neighbor wraps across date line");
    check(!alarm::neighborCell(0,1800,0,1,10,20,cell) && !alarm::neighborCell(0,-1800,0,-1,10,20,cell),"neighbors beyond either pole are unavailable");
    check(!alarm::neighborCell(0,0,1,0,0,20,cell),"invalid map resolution is rejected");
}
void soundTests() {
    alarm::SoundSession sound;
    sound.start(alarm::Tone::Double, 0);
    check(sound.active(359) && !sound.active(360), "one pattern has a bounded playback time");
    sound.start(alarm::Tone::Chime, 1000, 120);
    check(sound.active(1839) && !sound.active(1840), "managed audio allows bounded preparation");
    sound.start(alarm::Tone::Single, 2000);
    sound.stop();
    check(!sound.active(2001), "internal stop cancels a pending pattern");
    sound.start(alarm::Tone::Single, 0xfffffff0u);
    check(sound.active(uint32_t(0xfffffff0u+179)) && !sound.active(uint32_t(0xfffffff0u+180)),"audio timer handles tick wrap");
}
uint32_t hash(const uint8_t* p,size_t n){uint32_t v=2166136261u;for(size_t i=0;i<n;++i)v=(v^p[i])*16777619u;return v;}
void settingsTests() {
    auto s=defaultSettings();s.dataset=1;std::strcpy(s.wordbook_language,"ja");s.alert={true,alarm::Judgement::Confirmed,alarm::Tone::Chime,4};
    DatasetId id{};id.assign("jp-test");uint8_t b[SettingsRecordSize];encodeSettings(s,id,b);Settings result{};DatasetId restored{};
    check(decodeSettings(b,sizeof(b),result,restored) && alarm::same(result.alert,s.alert) && restored==id,"all alert settings and the dataset ID persist in NVS");
    for(auto level:{power::Level::None,power::Level::Normal,power::Level::Maximum}){
        s.power_level=level;encodeSettings(s,id,b);
        check(decodeSettings(b,sizeof(b),result,restored) && result.power_level==level && alarm::same(result.alert,s.alert) && restored==id,"power and alert settings round-trip independently");
    }
    s.power_level=power::Level::None;encodeSettings(s,id,b);
    b[11]=0x18;auto invalid=hash(b,sizeof(b)-4);for(unsigned i=0;i<4;++i)b[sizeof(b)-4+i]=invalid>>(8*i);
    check(!decodeSettings(b,sizeof(b),result),"reject reserved power level");
    b[11]=0xe0;invalid=hash(b,sizeof(b)-4);for(unsigned i=0;i<4;++i)b[sizeof(b)-4+i]=invalid>>(8*i);
    check(!decodeSettings(b,sizeof(b),result),"reject invalid tone");
    encodeSettings(s,id,b);
    b[2]=8;b[9]&=0x7f;b[10]&=1;b[11]&=0x1f;
    const auto old_hash=hash(b,sizeof(b)-4);for(unsigned i=0;i<4;++i)b[sizeof(b)-4+i]=old_hash>>(8*i);
    auto expected=defaultSettings().alert;expected.volume=s.alert.volume;
    check(decodeSettings(b,sizeof(b),result,restored) && alarm::same(result.alert,expected) && restored==id,
          "v8 keeps system volume, defaults alert to OFF and keeps the named dataset");
    uint8_t legacy[PreviousSettingsRecordSize];std::memcpy(legacy,b,sizeof(legacy));
    legacy[2]=5;legacy[3]=9;legacy[8]=1;legacy[9]=s.gps_mode;auto crc=hash(legacy,sizeof(legacy)-4);for(unsigned i=0;i<4;++i)legacy[sizeof(legacy)-4+i]=crc>>(8*i);
    check(decodeSettings(legacy,sizeof(legacy),result,restored) && alarm::same(result.alert,expected) && !result.dataset && restored.empty(),"v5 migration clears numeric selection and retains volume");
}
void uiTests() {
    UiData data{};data.settings=defaultSettings();data.dataset.state=PlaceState::Unselected;
    data.storage.card_state=CardState::NoCard;
    GpsUiModel model;model.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None});
    for(unsigned i=0;i<settingsRootIndex(SettingsRootItem::Alarm);++i)model.keyPressed(UiKey::Down,i+1);
    model.keyPressed(UiKey::Enter,20);check(model.snapshot().page==SettingsPage::Alarm,"root opens alert settings without an SD card or dataset");
    model.keyPressed(UiKey::Right,21);check(model.editDirty(),"alarm value changes directly");
    model.keyPressed(UiKey::Left,22);model.keyPressed(UiKey::Down,23);
    check(!model.editing() && model.snapshot().action.kind==ActionKind::None,"unchanged alert does not save on row movement");
    model.keyPressed(UiKey::Up,24);model.keyPressed(UiKey::Right,25);model.keyPressed(UiKey::Escape,26);
    check(!model.editing() && model.snapshot().page==SettingsPage::Alarm,"alarm Escape restores the item without leaving its page");
    model.keyPressed(UiKey::Right,27);model.keyPressed(UiKey::Down,28);
    check(model.snapshot().action.kind==ActionKind::SaveSettings && model.snapshot().action.settings.alert.enabled,"alert editing saves shared settings through NVS");
    check(AlarmRows==4 && AlarmVolumeRow==3 && alarmChoices(AlarmVolumeRow)==5 && alarmChoices(1)==3 && !std::strcmp(alarmLabel(1,true),"区域判定"),"four alert rows with one three-choice region judgement row");
    char text[32];alarmValueText(1,1,true,text,sizeof(text));check(!std::strcmp(text,"標準"),"standard has a word label rather than a numeric threshold");
    GpsUiModel sound;sound.setScreen({ScreenId::Settings,DisplayMode::View,1,data,0,ActionResult::None});
    for(unsigned i=0;i<settingsRootIndex(SettingsRootItem::Alarm);++i)sound.keyPressed(UiKey::Down,40+i);
    sound.keyPressed(UiKey::Enter,50);for(unsigned i=0;i<AlarmSoundRow;++i)sound.keyPressed(UiKey::Down,51+i);
    check(sound.snapshot().action.kind==ActionKind::None,"opening alerts and selecting sound do not play");
    auto ack=[&]{const auto id=sound.snapshot().action.action_id;check(sound.updateContent({DisplayMode::View,1,data,id,ActionResult::Applied})==OperationStatus::Ok,"acknowledge alert action");};
    sound.keyPressed(UiKey::Right,60);
    check(sound.snapshot().action.kind==ActionKind::PreviewAlarm && sound.snapshot().action.settings.alert.tone==alarm::Tone::Rising && sound.editDirty(),"tone switch previews the candidate while notification is OFF without saving");
    ack();sound.setAudioPreview(true);sound.setAudioActive(true);sound.keyPressed(UiKey::Right,61);
    check(sound.snapshot().action.kind==ActionKind::PreviewAlarm && sound.snapshot().action.settings.alert.tone==alarm::Tone::Falling,"preview playback does not consume next tone key as silence");
    ack();sound.keyPressed(UiKey::Escape,62);check(!sound.editing() && sound.snapshot().action.kind==ActionKind::None,"Escape cancels candidate rather than storing it");
    sound.keyPressed(UiKey::Right,63);ack();sound.keyPressed(UiKey::Down,64);
    check(sound.snapshot().action.kind==ActionKind::SaveSettings && sound.snapshot().action.settings.alert.tone==alarm::Tone::Rising,"leaving tone row commits the auditioned candidate once");
    const auto saved_tone=sound.snapshot().action;
    data.settings=saved_tone.settings;
    sound.updateContent({DisplayMode::View,1,data,saved_tone.action_id,ActionResult::Applied});
    sound.keyPressed(UiKey::Right,65);
    const auto preview_volume=sound.snapshot().action;
    check(sound.editValue()==2 && preview_volume.kind==ActionKind::PreviewAlarm &&
          preview_volume.settings.alert.volume==2 && preview_volume.settings.alert.tone==alarm::Tone::Rising &&
          sound.data().settings.alert.volume==1,"volume change previews the selected tone without saving");
    ack();sound.keyPressed(UiKey::Escape,66);
    check(!sound.editing() && sound.data().settings.alert.volume==1 &&
          sound.snapshot().action.kind==ActionKind::None,"Escape restores the saved volume");
    sound.keyPressed(UiKey::Right,67);ack();sound.keyPressed(UiKey::Enter,68);
    check(sound.snapshot().action.kind==ActionKind::SaveSettings && sound.snapshot().action.settings.alert.volume==2,
          "volume is saved by the same alert settings path");
    GpsUiModel dark;dark.setScreen({ScreenId::Settings,DisplayMode::Background,1,data,0,ActionResult::None});
    PlaceRequest q{1,12,{35.68,140.02,0,true}};q.token=51;q.dataset_generation=data.dataset.generation;q.alarm_sample=true;q.work_bytes=config::IndexReadBufferBytes;
    map::BufferLease buffer{};check(dark.beginPlaceSearch(q,buffer)==OperationStatus::StaleContent &&
                                  !dark.mapFrame().leased(),"background UI rejects a name lookup");
    q.include_name=false;
    check(dark.beginPlaceSearch(q,buffer)==OperationStatus::Ok && dark.mapFrame().leased(),
          "background UI lends the back area for a region-only lookup");
    auto another=q;another.token++;
    map::BufferLease second;
    check(dark.beginPlaceSearch(another,second)==OperationStatus::Unavailable,"a second request cannot take a live loan");
    q.buffer=buffer;
    check(dark.commitPlaceSearch(q)==OperationStatus::InvalidRequest,"region-only data cannot replace the displayed name");
    dark.setAudioActive(true);dark.keyPressed(UiKey::OpenMap,30);
    check(dark.snapshot().action.kind==ActionKind::Wake,"first key wakes the display while an alert plays");
    check(dark.updateContent({DisplayMode::View,1,data,dark.snapshot().action.action_id,ActionResult::Applied})==OperationStatus::Ok &&
          dark.mapFrame().leased() && dark.discardPlaceSearch(q)==OperationStatus::Ok && !dark.mapFrame().leased(),
          "waking retains the region loan until its explicit return");

    GpsUiModel live;
    live.setScreen({ScreenId::LivePlace, DisplayMode::View, 1, data, 0, ActionResult::None});
    live.setAudioActive(true);
    live.keyPressed(UiKey::Escape, 31);
    check(live.snapshot().action.kind == ActionKind::ChangeScreen && live.snapshot().action.target == ScreenId::Menu,
          "Esc opens the normal screen selector while an alert plays");
    data.editBrowse().export_job.phase = ExportPhase::Running;
    GpsUiModel exporting;
    exporting.setScreen({ScreenId::LogExport, DisplayMode::View, 1, data, 0, ActionResult::None});
    exporting.setAudioActive(true);
    const auto guide = exporting.shortcutGuide();
    check(guide.size() == 2 && guide[0].key == UiKey::Escape && guide[0].tone == ShortcutTone::Disabled &&
          guide[1].key == UiKey::ScreenOff && guide[1].tone == ShortcutTone::Normal,
          "an alert leaves Escape disabled and screen off available during export");
    exporting.keyPressed(UiKey::Escape, 32);
    check(exporting.snapshot().action.kind == ActionKind::None, "export keeps its key lock during an alert");
}
int main() {
    try {engineTests();soundTests();settingsTests();uiTests();
        std::puts("PASS: alert boundaries, thresholds, shared NVS settings, legacy volume, one-pattern playback and key behavior");
    } catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
