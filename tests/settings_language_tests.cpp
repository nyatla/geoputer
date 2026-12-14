#include <cstring>
#include <stdexcept>
#include "Settings.h"
#include "BuildInfo.h"
#include "task/storage/SettingsStore.h"
#include "task/ui/SettingsText.h"
#include "task/ui/GpsUiModel.h"
#include "task/ui/Shinonome.h"

using namespace geoputer;
namespace {
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void updateChecksum(uint8_t (&record)[SettingsRecordSize]) {
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < SettingsRecordSize-4; ++i) hash = (hash ^ record[i]) * 16777619u;
    for (unsigned i = 0; i < 4; ++i) record[SettingsRecordSize-4+i] = static_cast<uint8_t>(hash >> (8*i));
}
}

void testSettingsLanguage() {
    check(defaultSettings().language == UiLanguage::Japanese, "new settings default to Japanese");
    const uint8_t legacy[] = {0x47,0x50,0x01,0x06,0x02,0x04,0x03,0x04,0x02,0x00,0x00,0x00,0x26,0xcf,0x63,0x6b};
    Settings restored{};
    check(decodeSettings(legacy, sizeof(legacy), restored) && restored.language == UiLanguage::Japanese &&
          restored.log_interval == 2 && restored.flush_interval == 4 && restored.screen_timeout == 3 &&
          restored.brightness == 4 && restored.dataset == 0 && restored.gps_mode == 0,
          "v1 NVS fixture keeps scalar settings and clears obsolete numeric selection");
    Preferences::records.clear();
    Preferences::records["geoputer/config"] = {legacy, legacy + sizeof(legacy)};
    SettingsStore store;
    check(store.begin() && store.load(restored) == SettingsState::Loaded, "existing NVS record is accepted");
    restored.language = UiLanguage::English;
    check(store.save(restored), "language selection saves the current NVS record");
    SettingsStore rebooted; Settings after_reboot{};
    check(rebooted.begin() && rebooted.load(after_reboot) == SettingsState::Loaded && sameSettings(restored, after_reboot),
          "reboot retains the selected language and original settings");
    ManualClockInput hint{};
    check(!rebooted.loadClockHint(hint),"missing manual clock candidate leaves the clock unknown");
    check(store.saveClockHint({2026,11,26,10,45}) && rebooted.loadClockHint(hint) &&
          hint.year==2026 && hint.minute==45,"last confirmed manual input survives reboot as an input candidate");
    check(!store.saveClockHint({2025,2,29,0,0}),"invalid calendar date is not saved as a clock candidate");
    check(Preferences::records["geoputer/config"][2] == 9 && Preferences::records["geoputer/config"][3] == SettingCount,
          "saved record carries the new version and field count");
    uint8_t record[SettingsRecordSize]; encodeSettings(restored,DatasetId{}, record);
    record[2] = 6; record[3] = 9; record[9] &= 1; record[10] &= 1; record[11] &= 0x1fu; updateChecksum(record);
    Settings migrated{};
    check(decodeSettings(record,sizeof(record),migrated) && migrated.utc_offset_hours == 9 &&
          migrated.language == restored.language, "v6 record migrates to the default UTC offset");
    encodeSettings(restored,DatasetId{},record);
    record[2]=7;record[3]=10;record[9]&=0x3fu;record[10]&=1;record[11]&=0x1fu;updateChecksum(record);
    check(decodeSettings(record,sizeof(record),migrated) && migrated.clock_mode==SystemClockMode::Gps,
          "v7 record migrates to GPS clock synchronization");
    encodeSettings(restored,DatasetId{},record);
    record[10] = 8; updateChecksum(record);
    check(!decodeSettings(record, sizeof(record), after_reboot) && sameSettings(after_reboot, restored),
          "invalid alert judgement is rejected even with a valid checksum, without changing active settings");
    encodeSettings(restored,DatasetId{}, record); record[2] = 10; updateChecksum(record);
    check(!decodeSettings(record, sizeof(record), after_reboot), "unsupported future format is rejected");
    encodeSettings(restored,DatasetId{}, record); record[11] = 5; updateChecksum(record);
    check(!decodeSettings(record, sizeof(record), after_reboot), "invalid volume remains rejected");
    encodeSettings(restored,DatasetId{},record);record[45]='x';updateChecksum(record);
    check(!decodeSettings(record,sizeof(record),after_reboot),"bytes after the dataset ID terminator are rejected");

    GpsUiModel ui; UiData data{}; data.settings = defaultSettings();
    ui.setScreen({ScreenId::Settings, DisplayMode::View, 1, data, 0, ActionResult::None});
    ui.keyPressed(UiKey::Enter, 1); ui.keyPressed(UiKey::Enter, 2); ui.keyPressed(UiKey::Right, 3);
    check(ui.editValue() == 1 && ui.data().settings.language == UiLanguage::Japanese, "language preview does not apply before confirmation");
    ui.keyPressed(UiKey::Escape, 4);
    check(ui.data().settings.language == UiLanguage::Japanese && ui.snapshot().action.kind == ActionKind::None,
          "cancelling language edit preserves the active language");
    ui.keyPressed(UiKey::Enter, 5); ui.keyPressed(UiKey::Right, 6); ui.keyPressed(UiKey::Enter, 7);
    const auto action = ui.snapshot().action;
    check(action.kind == ActionKind::SaveSettings && action.settings.language == UiLanguage::English,
          "confirmed Language change is a normal App-owned settings save");
    data.storage.busy=true;data.storage.operation=StorageOperation::SaveSettings;++data.revision;
    ui.updateContent({DisplayMode::View, 1, data, action.action_id, ActionResult::Applied});
    check(ui.data().settings.language == UiLanguage::Japanese && !ui.resultNotice(),
          "admitting a row save does not apply it or show a result dialog");
    ui.keyPressed(UiKey::Escape, 29);
    check(ui.snapshot().page==SettingsPage::Operation && !ui.resultNotice(),
          "leaving waits for NVS rather than treating admission as a saved change");
    data.storage.busy=false;data.settings=action.settings;++data.revision;
    ui.updateContent({DisplayMode::View,1,data,0,ActionResult::None});
    check(ui.snapshot().page==SettingsPage::Root && !ui.resultNotice() &&
          ui.data().settings.language==UiLanguage::English,"leaving applies the saved setting without prompting");
    ui.keyPressed(UiKey::Enter,29);
    for (unsigned n=0;n<20;++n) ui.keyPressed(UiKey::Down, 30+n);
    check(ui.snapshot().selected_setting == OperationRowCount-1, "Operation reaches the manual clock action");
    ui.keyPressed(UiKey::Escape, 50);
    check(ui.snapshot().page==SettingsPage::Root && !ui.resultNotice(),"an unchanged visit has no exit notice");
    for(unsigned n=0;n<settingsRootIndex(SettingsRootItem::Dataset);++n)ui.keyPressed(UiKey::Down,30+n);
    ui.keyPressed(UiKey::Enter, 40);
    check(ui.snapshot().page == SettingsPage::DatasetList && !ui.editing(), "Dataset opens its list");
    GpsUiModel alarm;UiData alarm_data{};alarm_data.settings=defaultSettings();
    alarm.setScreen({ScreenId::Settings,DisplayMode::View,1,alarm_data,0,ActionResult::None});
    for(unsigned n=0;n<settingsRootIndex(SettingsRootItem::Alarm);++n)alarm.keyPressed(UiKey::Down,1);
    alarm.keyPressed(UiKey::Enter,2);
    alarm.keyPressed(UiKey::Right,3);
    alarm.keyPressed(UiKey::Down,4);
    const auto alarm_save=alarm.snapshot().action;
    check(alarm_save.kind==ActionKind::SaveSettings,"moving to a different alarm row commits the changed value");
    alarm_data.settings=alarm_save.settings;++alarm_data.revision;
    alarm.updateContent({DisplayMode::View,1,alarm_data,alarm_save.action_id,ActionResult::Applied});
    check(!alarm.resultNotice() && alarm.snapshot().page==SettingsPage::Alarm &&
          alarm.snapshot().selected_setting==1,"alarm settings remain usable after a row save");
    alarm.keyPressed(UiKey::Escape,5);
    check(alarm.snapshot().page==SettingsPage::Root && !alarm.resultNotice() &&
          sameSettings(alarm.data().settings,alarm_save.settings),"leaving preserves saved alarm changes without prompting");
    check(std::strcmp(settingsRootLabel(UiLanguage::Japanese,SettingsSystemRow),"システム設定")==0 &&
          std::strcmp(settingsRootLabel(UiLanguage::English,SettingsSystemRow),"System settings")==0,
          "System is localized on the root menu");
    check(OperationRowCount==9 && SettingCount==11 && operationSettingIndex(6)==static_cast<unsigned>(SettingId::UtcOffset) &&
          operationSettingIndex(7)==static_cast<unsigned>(SettingId::ClockMode) &&
          std::strcmp(settingsOperationLabel(UiLanguage::English,OperationRowCount),"--")==0,
          "clock mode follows UTC offset and manual entry is the final Operation row");
    check(std::strcmp(settingsRootLabel(UiLanguage::Japanese,settingsRootIndex(SettingsRootItem::Dataset)),"データセット")==0 &&
          std::strcmp(settingsRootLabel(UiLanguage::English,settingsRootIndex(SettingsRootItem::Dataset)),"Datasets")==0,
          "dataset selection is localized on the root menu");
    check(std::strcmp(settingsSystemLabel(UiLanguage::Japanese,0),"モード")==0 &&
          std::strcmp(settingsSystemLabel(UiLanguage::English,1),"GPS source")==0 &&
          std::strcmp(settingsSystemLabel(UiLanguage::Japanese,SystemRestartRow),"再起動")==0 &&
          std::strcmp(settingsSystemLabel(UiLanguage::Japanese,SettingsSystemResetRow),"初期化")==0 &&
          std::strcmp(settingsSystemLabel(UiLanguage::English,SettingsSystemResetRow),"Reset")==0 &&
          SettingsRootCount==7 && SettingsSystemCount==5,
          "System labels are localized");
    for (const auto language : {UiLanguage::Japanese,UiLanguage::English}) {
        const bool ja=language==UiLanguage::Japanese;
        check(std::strcmp(settingsModeValue(language,static_cast<uint8_t>(BootMode::GpsLogger)),ja?"GPSロガー":"GPS Logger")==0 &&
              std::strcmp(settingsModeValue(language,static_cast<uint8_t>(BootMode::UsbStorage)),ja?"USBマスストレージ":"USB Mass Storage")==0 &&
              std::strcmp(settingsModeValue(language,static_cast<uint8_t>(BootMode::WifiManagement)),ja?"Wi-Fiファイル管理":"Wi-Fi File Manager")==0 &&
              std::strcmp(settingsModeValue(language,static_cast<uint8_t>(BootMode::BleRemote)),ja?"BLEリモート操作":"BLE Remote Control")==0,
              "startup mode values describe their purpose in both languages");
    }
    check(std::strcmp(ProductName,"Geoputer")==0 && std::strlen(ApplicationVersion)>0,
          "About identifies the application separately from OSS licenses");
    for (auto language : {UiLanguage::Japanese,UiLanguage::English}) {
        GpsUiModel about;UiData info{};info.settings=defaultSettings();info.settings.language=language;
        about.setScreen({ScreenId::Settings,DisplayMode::View,1,info,0,ActionResult::None});
        for(unsigned n=0;n<settingsRootIndex(SettingsRootItem::About);++n)about.keyPressed(UiKey::Down,10+n);
        about.keyPressed(UiKey::Enter,20);
        check(about.snapshot().page==SettingsPage::About && about.snapshot().action.kind==ActionKind::None,
              "About opens locally from its own root item in both languages");
        for(auto key : {UiKey::Up,UiKey::Down,UiKey::Left,UiKey::Right,UiKey::Other,UiKey::DeleteLog})about.keyPressed(key,21);
        info.revision=1;info.storage.busy=true;
        about.updateContent({DisplayMode::View,1,info,0,ActionResult::None});
        check(about.snapshot().page==SettingsPage::About && about.snapshot().action.kind==ActionKind::None && !about.editing(),
              "About is read-only and survives asynchronous storage/GPS updates");
        about.keyPressed(UiKey::Enter,22);
        check(about.snapshot().page==SettingsPage::Root &&
              about.snapshot().selected_setting==settingsRootIndex(SettingsRootItem::About),
              "Enter returns to the About root item without issuing a task request");
        about.keyPressed(UiKey::Enter,23);about.keyPressed(UiKey::Escape,24);
        check(about.snapshot().page==SettingsPage::Root && about.snapshot().action.kind==ActionKind::None,
              "Escape also closes About locally");
    }
    char text[32];
    settingsValueText(UiLanguage::Japanese, 1, 2, text, sizeof(text));
    check(std::strcmp(text,"10秒") == 0, "Japanese intervals use localized units");
    settingsValueText(UiLanguage::English, 1, 2, text, sizeof(text));
    check(std::strcmp(text,"10 s") == 0, "English intervals use ASCII units");
    settingsValueText(UiLanguage::Japanese, 3, 4, text, sizeof(text));
    check(std::strcmp(text,"消灯しない") == 0, "Japanese never-sleep choice is localized");
    settingsValueText(UiLanguage::English, 3, 4, text, sizeof(text));
    check(std::strcmp(text,"Never") == 0, "English never-sleep choice is localized");
    check(std::strcmp(settingsOperationLabel(UiLanguage::Japanese, 0), "表示言語") == 0 &&
          std::strcmp(settingsOperationLabel(UiLanguage::English, 0), "Language") == 0,
          "Language is the first operation setting in both languages");
    check(std::strcmp(settingsMessage(UiLanguage::Japanese,"SETTINGS SAVED"),"設定を保存しました") == 0 &&
          std::strcmp(settingsMessage(UiLanguage::English,"SETTINGS SAVED"),"SETTINGS SAVED") == 0,
          "settings completion messages follow the active language");
    // All Japanese menu/confirmation characters must exist in the current font.
    for (unsigned group=0;group<4;++group) for (unsigned row=0;row<(group==0?SettingsRootCount:group==1?OperationRowCount:group==3?14u:4u);++row) {
        const char* label = group==0?settingsRootLabel(UiLanguage::Japanese,row):
            group==1?settingsOperationLabel(UiLanguage::Japanese,row):
            group==2?settingsStorageLabel(UiLanguage::Japanese,row):settingsLabel(UiLanguage::Japanese,static_cast<SettingsLabel>(row));
        while (*label) {
            const auto c=static_cast<unsigned char>(*label++); uint32_t cp=c; unsigned remaining=0;
            if(c>=0xe0){cp=c&15;remaining=2;} else if(c>=0xc0){cp=c&31;remaining=1;}
            while(remaining--) cp=(cp<<6)|(static_cast<unsigned char>(*label++)&63);
            check(shinonomeGlyph(cp)!=shinonomeGlyph(U'□'), "localized menu/confirmation glyph is present in Shinonome");
        }
    }
}
