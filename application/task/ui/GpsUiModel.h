#pragma once

#include "GpsUiTypes.h"
#include "DisplayClock.h"
#include "ChoiceDialog.h"
#include "UiKeyGuide.h"
#include "UiShortcutGuide.h"
#include "ScreenNavigation.h"
#include "UiScreenResources.h"
#include "../../map/MapFrameReceiver.h"
#include "../../map/MapTracking.h"
#include "../../GpsMessages.h"

namespace geoputer {

class ScreenKeys;

// Owned exclusively by UITask. This state has no LCD/RTOS dependency.
class GpsUiModel {
public:
    OperationStatus setScreen(const SetUiScreen& command);
    OperationStatus updateContent(const UpdateUiContent& command);
    StartupFile* beginStartupFile() { return screen_ == ScreenId::Boot ? data_.beginStartupFile() : nullptr; }
    OperationStatus beginRemoteDataset(const DatasetRequest& request);
    bool remoteDatasetActive() const { return remote_dataset_; }
    bool actionPending() const { return action_.kind != ActionKind::None; }
    uint8_t remoteDatasetProgress() const { return remote_percent_; }
    OperationStatus beginDatasetRead(const DatasetRequest&,map::BufferLease&);
    OperationStatus commitDatasetRead(const DatasetCompletion&);
    OperationStatus discardDatasetRead(const DatasetCompletion&);
    OperationStatus datasetReadError(const DatasetCompletion&);
    OperationStatus updateDatasetProgress(const IndexProgress&);
    OperationStatus beginPlaceSearch(const PlaceRequest& request,map::BufferLease& buffer);
    OperationStatus commitPlaceSearch(const PlaceRequest& request);
    OperationStatus discardPlaceSearch(const PlaceRequest& request);
    OperationStatus beginMapFrame(const map::Request& request,map::BufferLease& buffer);
    OperationStatus discardMapFrame(const map::Request& request);
    OperationStatus commitMapFrame(const map::FrameInfo& info);
    const map::MapFrameReceiver& mapFrame() const { return screen_resources_.map.frame; }
    const map::CursorOffset& mapCursor() const { return screen_resources_.map.cursor; }
    void keyPressed(UiKey key, uint32_t now_ms);
    void tick(uint32_t now_ms, bool key_held = false);
    UiSnapshot snapshot() const;
    const UiData& data() const { return data_; }
    DisplayMode mode() const { return mode_; }
    bool takeRedraw();
    static constexpr uint32_t ScreenNameMs=1000;
    bool screenNameVisible()const {
        return screen_name_active_ && mode_==DisplayMode::View && !dialog_.active() && !resultNotice() &&
            last_tick_ms_-screen_name_started_ms_<ScreenNameMs;
    }
    const char* screenNameText()const {return screenName(screen_);}
    bool alarmSet()const {return data_.settings.alert.enabled && !data_.storage.nvs_error &&
        data_.storage.card_state==CardState::Mounted && data_.settings.dataset && data_.dataset.state==PlaceState::Ready;}
    bool alarmRinging()const {return audio_active_ && !audio_preview_;}
    bool notificationPending() const { return notification_pending_; }
    void notificationSent() { notification_pending_ = false; }
    uint8_t systemSettingValue(unsigned row) const {
        if (selection_ == row && editing()) return editValue();
        return row == SystemBootModeRow ? static_cast<uint8_t>(data_.boot_mode) : static_cast<uint8_t>(data_.ble_phy);
    }
    bool editing() const { return screen_resources_.settings.editing; }
    bool editDirty() const;
    uint8_t editValue() const { return screen_resources_.settings.edit_value; }
    const ClockEditor& clockEditor() const { return screen_resources_.settings.clock_editor; }
    const ManualClockInput& clockInput() const { return clockEditor().time; }
    int8_t clockOffsetHours() const { return clockEditor().offset_hours; }
    bool clockPrompt() const { return screen_resources_.settings.clock_prompt; }
    void setAudioActive(bool active) {if(active!=audio_active_){audio_active_=active;redraw_=true;}if(!active)audio_preview_=false;}
    void setAudioPreview(bool preview) {if(preview!=audio_preview_){audio_preview_=preview;redraw_=true;}}
    bool confirming() const { return dialog_.active(); }
    bool cdcTransferActive() const { return cdc_transfer_active_; }
    void setCdcTransferActive(bool active, uint32_t now) {
        if (cdc_transfer_active_ == active) return;
        cdc_transfer_active_ = active;
        last_input_ms_ = now;
        redraw_ = true;
    }
    const char* resultNotice() const { return result_notice_; }
    ResultTone resultTone() const { return result_tone_; }
    bool confirmChoice() const { return dialog_.selected(); }
    const ChoiceDialog& dialog() const { return dialog_; }
    UiKeyGuide keyGuide() const;
    UiShortcutGuide shortcutGuide() const;
    uint32_t licenseOffset() const { return screen_resources_.settings.license_offset; }
    unsigned datasetDetailFirstRow() const { return screen_resources_.settings.dataset.detail_first_row; }
    unsigned datasetWordbookIndex() const { return screen_resources_.settings.dataset.wordbook_index; }
    bool datasetListLoaded() const { return screen_resources_.settings.dataset.list_loaded; }
    const DatasetId& datasetDialogId() const { return screen_resources_.settings.dataset.dialog_id; }
    static constexpr uint32_t DatasetNoticeMs = 5000;
    bool datasetFailureVisible() const {
        return !data_.settings.dataset && data_.storage.dataset_failure.revision &&
            last_tick_ms_ - dataset_notice_started_ms_ < DatasetNoticeMs;
    }
    void showScreenshotError(const char* error) { showResult(error); }
    bool showingStartup() const { return screen_ == ScreenId::Boot; }
    bool viewingLicenses() const { return screen_ == ScreenId::Settings && screen_resources_.settings.page == SettingsPage::Licenses; }
    bool cardInfo() const { return screen_resources_.settings.card_info; }
    const DisplayClock& clock() const { return clock_; }
    void setClockUtc(bool known, uint64_t utc_epoch_ms, bool gps_synchronized = true);
    static constexpr uint32_t AccessLampMinMs = 150;
    bool sdAccessLit() const {
        return cdcTransferActive() ||
            (sd_seen_ && (data_.storage.sd.active || last_tick_ms_ - access_started_ms_ < AccessLampMinMs));
    }
    const BatteryStatus& battery() const { return battery_; }
    void setBattery(int percent, bool charging, bool known) {
        const int8_t value = percent >= 0 && percent <= 100 ? percent : -1;
        if (value != battery_.percent || charging != battery_.charging || known != battery_.charge_known) {
            battery_ = {value, charging, known}; redraw_ = true;
        }
    }

private:
    enum class ClockInputSource { Settings, Startup, GpsFallback };

    friend class BootScreen;
    friend class GpsLoggerScreen;
    friend class MapScreen;
    friend class MenuScreen;
    friend class LogListScreen;
    friend class LogPropertiesScreen;
    friend class LogExportScreen;
    friend class SettingsScreen;
    friend class DatasetSettingsScreen;
    friend class GpsClockScreen;

    UiKey nextNumericKey(const UiKeyGuide& guide) const;
    ScreenKeys logViewKeys() const;
    void openGpsControls();
    void openClockInput(ClockInputSource source);
    void closeClockInput();
    void leaveEditableSettings();

    void updateScreenName();
    void copyData(const UiFrame& frame);
    void datasetChanged();
    void suppressDatasetResult();
    void updateDialogState();
    bool canDeleteLog() const;
    bool canExportLog() const;
    void acknowledge(uint32_t action_id, ActionResult result);
    void changed();
    void datasetAction(DatasetAction kind);
    void returnToDatasetList();
    void browseAction(BrowseAction kind,uint32_t index=0);
    void action(ActionKind kind, ScreenId target = ScreenId::LivePlace);
    void acceptDialog(DialogKind kind);



    UiScreenResources screen_resources_;
    bool remote_dataset_ = false;
    uint8_t remote_percent_ = 0;
    void finishRemoteDataset();
    DatasetRequest dataset_borrow_{};
    bool dataset_owned_=false,dataset_publishable_=false;
    ResultTone result_tone_ = ResultTone::Error;
    PlaceRequest place_borrow_{}; // Survives screen changes until Storage has stopped.
    const char* result_notice_ = nullptr;
    void showResult(const char* text, ResultTone tone = ResultTone::Error) {
        result_notice_ = text;
        result_tone_ = tone;
        redraw_ = true;
    }
    void updateMapCursor();
    bool screenOffAvailable() const;
    bool acceptsMap(const map::Request& request) const;
    bool acceptsMap(const map::FrameInfo& info) const;
    ScreenId screen_ = ScreenId::LivePlace;
    DisplayMode mode_ = DisplayMode::View;
    uint32_t generation_ = 0;
    uint32_t revision_ = 0;
    uint32_t next_action_id_ = 0;
    uint32_t last_input_ms_ = 0;
    uint32_t last_tick_ms_ = 0;
    uint32_t access_started_ms_ = 0;
    uint32_t dataset_notice_started_ms_ = 0;
    uint32_t screen_name_started_ms_=0;
    uint16_t screen_name_key_=UINT16_MAX;
    bool screen_name_active_=false;
    uint8_t selection_ = 0;




    ChoiceDialog dialog_;







    bool audio_active_=false,audio_preview_=false;
    bool early_maintenance_key_ = false;
    RecordingState gps_dialog_state_ = RecordingState::Stopped;
    UiData data_{};
    BatteryStatus battery_{};
    bool sd_seen_ = false;
    bool cdc_transfer_active_ = false;
    DisplayClock clock_;
    UiAction action_{};
    bool redraw_ = false;
    bool notification_pending_ = false;
};

}  // namespace geoputer
