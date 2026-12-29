#pragma once

#include "apps/common/ReferenceJson.h"
#include "GpsMessages.h"
#include "alarm/AlarmEngine.h"
#include "GpsAppState.h"
#include "map/MapTracking.h"
#include "utils/SyncClient.h"
#include "task/ui/GpsUiTask.h"
#include "task/ui/AppUiCdc.h"
#include "utils/CdcCommandTransport.h"
#include "task/gps/GpsTask.h"
#include "task/storage/GpsStorageTask.h"
#include "task/storage/PlaceSearchFlow.h"

namespace geoputer {

// Runs on Arduino's main loopTask; no additional GpsApplication FreeRTOS task is created.
class GpsApplication {
public:
    GpsApplication(UiFrameBuffer& frame, HardwareSerial& gps_uart)
        : sync_(results_), ui_(notifications_, results_, frame), storage_(notifications_, results_),
          gps_(gps_uart, notifications_, results_) {}
    bool beginClock(bool usb_started);
    bool clockReady() const;
    bool beginMode();
    void runClockOnce();
    void runOnce();

private:
    [[gnu::noinline]] void saveScreenshot();
    static void wakeForCdc(void* context);
    void serviceCdc(uint32_t now);
    bool cdcFileReleasePending() const { return cdc_file_loan_ && !cdc_commands_.holdingFile(); }
    void processAlarm();
    void completeAlarmSample(const PlaceRequest&,PlaceState,const alarm::Observation&);
    bool alarmAvailable()const;
    bool playAlarm(const alarm::Settings&,bool preview=false);
    void stopAlarm();
    [[gnu::noinline]] bool audioCommand(const alarm::AudioCommand&);
    void processMap();
    bool changeMapScale(uint8_t scale);
    void completeMap(const map::FrameInfo& info);
    void mapState(bool busy,map::Error error);
    map::Error mapAvailability() const;
    [[gnu::noinline]] bool mapStorageCommand(MessageKind kind,const map::Request& command);
    [[gnu::noinline]] bool mapUiCommand(MessageKind kind,const map::FrameInfo& info,map::BufferLease* buffer=nullptr);
    bool callUi(UiRequest& request, SyncReturn& result);
    template <typename Request>
    bool callTask(TaskId peer, Queue<Request, 1>& destination, Request& request, SyncReturn& result) {
        if (peer == TaskId::Storage && !storage_started_) return false;
        return awaitSyncResult(sync_.sendSync(peer, destination, request, pdMS_TO_TICKS(50)), result);
    }
    bool awaitSyncResult(SyncSendResult sent, SyncReturn& result);
    bool publishUiContent(uint32_t action_id = 0, ActionResult action_result = ActionResult::None);
    bool setScreen(ScreenId target, uint32_t action_id = 0,
                   ActionResult action_result = ActionResult::None);
    void handleNotification(const AppNotification& event);
    void drainNotifications();
    void readUiContent();
    // Keep the transfer frame out of action dispatch even under optimization.
    [[gnu::noinline]] bool readUiSnapshot(UiSnapshot& content);
    void finishUiAction(uint32_t action_id,bool accepted);
    void applyStorage(const StorageSnapshot& state);
    bool operateStorage(const UiAction& action);
    bool saveStartupSetting(const UiAction& action);
    void message(const char* value);
    void notifyResult(const char* text, ResultTone tone);
    void notifyError(const char* text) { notifyResult(text, ResultTone::Error); }
    void refreshPlace();
    bool canSearchPlace() const;
    bool canRequestRegion() const;
    void requestPlace();
    [[gnu::noinline]] void processPlace();
    [[gnu::noinline]] bool placeUiCommand(MessageKind kind,const PlaceRequest& request,map::BufferLease* buffer=nullptr);
    void advanceClockStartup();
    void advanceBoot();
    void processDatasetCheck();
    void initializeGps();
    bool ensureGpsReception();
    void enterMaintenance();
    void bootChanged();
    void adoptLogSample();
    bool appendPendingLog();
    void processLog();
    void updateLogElapsed();
    void updateCpuClock();
    bool canSetClock() const;
    void processClockAcquisition();
    bool saveClockTimeZone(int8_t offset_hours);
    void setDisplayMode(DisplayMode mode);
    bool logRequest(MessageKind kind, const LogCommand& command);
    bool queueLogAction(const UiAction& action);
    void prepareLogScreen(ScreenId target,ScreenId previous);
    bool operateBrowser(const UiAction& action);
    void processBrowser();
    void processReplay();
    void completeBrowser(const LogReadReply& reply);
    bool showCachedPoint();
    bool operateDataset(const UiAction& action);
    bool remoteDatasetActive() const;
    bool requestDataset(DatasetRequest request);
    void completeDataset(const DatasetCompletion& completion);
    void processDataset();
    [[gnu::noinline]] bool datasetUiCommand(MessageKind,const DatasetCompletion&,map::BufferLease* =nullptr,const IndexProgress* =nullptr);
    bool datasetChangeReady() const;
    bool datasetOperationReady(DatasetAction action) const;

    Queue<AppNotification, 8> notifications_;
    Queue<ReturnMessage, 1> results_;
    SyncClient sync_;
    GpsUiTask ui_;
    AppUiCdc cdc_commands_{BootMode::GpsLogger};
    CdcReferenceSnapshot cdc_reference_{};
    uint64_t log_reference_started_ = UINT64_MAX;
    uint32_t log_reference_session_ = 0;
    std::atomic<bool> cdc_wake_pending_{false};
    uint32_t cdc_file_loan_ = 0; // Initial Storage request ID, retained until Storage accepts the return.
    GpsStorageTask storage_;
    ScreenId screen_ = ScreenId::LivePlace;
    uint32_t generation_ = 0;
    struct {
        uint32_t id = 0;
        ActionResult result = ActionResult::None;
    } last_ui_action_;
    AppUiData data_{};
    bool ui_changed_ = false;
    bool ui_data_dirty_ = false;
    DisplayMode mode_ = DisplayMode::View;
    uint32_t storage_operation_id_ = 0;
    bool quiet_settings_save_ = false;
    bool usb_started_ = true, usb_restart_notice_ = false;
    uint32_t browse_token_=0,browse_waiting_=0,browse_release_generation_=0;
    bool browse_cancel_=false,restart_pending_=false;
    uint32_t active_cpu_mhz_=0;
    bool cpu_reduced_=false;
    bool clock_acquire_pending_=false,clock_acquire_ready_=false;
    bool storage_started_=false,mode_started_=false;
    int8_t clock_acquire_offset_hours_=9;
    uint32_t clock_acquire_started_ms_=0,clock_acquire_seq_=0,clock_sample_at_ms_=0;
    uint64_t clock_sample_utc_ms_=0;
    using BootStage=AppBootStage;
    GpsAppState& gpsState(){return state_;}
    const GpsAppState& gpsState()const{return state_;}
    AppScreenResources& screenResources(){return state_.screen_resources_;}
    const AppScreenResources& screenResources()const{return state_.screen_resources_;}
    GpsTask gps_;
    GpsAppState state_;
    static constexpr uint32_t BootSettingsRequest = 0x80000001u;
    static constexpr uint32_t BootDatasetRequest = 0x80000002u;
};

}  // namespace geoputer
