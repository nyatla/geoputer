#include "utils/CdcDiagnostic.h"
#include "GpsApplication.h"
#include "task/ui/ScreenNavigation.h"
#include "task/ui/GpsControls.h"
#include "task/ui/PlacePresentation.h"
#include "task/gps/GpsTime.h"
#include "utils/SystemClock.h"
#include "task/storage/ScreenshotFile.h"
#include <Arduino.h>
#include <esp_system.h>
#include <tusb.h>
#include <cstdio>
#include <cstring>

namespace geoputer {

bool GpsApplication::beginClock(bool usb_started) {
    usb_started_ = usb_started;
    data_.ble_phy = loadBlePhy();
    if (!notifications_.initialize() || !results_.initialize() || !ui_.initialize()) return false;
    ui_.setPowerMode(BootMode::GpsLogger);
    if (!ui_.start("UI", 8192, 1)) return false;
    data_.settings = defaultSettings();
    data_.map.scale = config::MapViewScale;
    data_.revision = 1;

    data_.boot.set(BootItem::Display, BootCheckState::Passed, "240X135");
    data_.boot.set(BootItem::Tasks, BootCheckState::Checking, "STARTING");
    data_.boot.set(BootItem::GPS, BootCheckState::Checking, "DEFERRED");
    data_.storage.busy = true; // Menus may be visible before Storage/NVS is ready.
    if (!setScreen(ScreenId::Boot)) return false;
    readUiContent(); // UI sampled startup ESC before its first screen acknowledgement.
    data_.boot.set(BootItem::Settings, BootCheckState::Checking, "NVS INIT");
    data_.boot.set(BootItem::SD, BootCheckState::Checking, "WAIT TIME");
    bootChanged();
    if (!publishUiContent()) return false;
    SyncReturn result{};
    StorageRequest storage_request{};
    storage_request.kind = MessageKind::InitializeStorage;
    storage_started_ = storage_.initialize() && storage_.start("Storage", 12288, 1);
    if (!callTask(TaskId::Storage, storage_.inbox(), storage_request, result) || result.status != OperationStatus::Ok) {
        message("STORAGE UNAVAILABLE");
        data_.boot.set(BootItem::Settings, BootCheckState::Failed, "NO STORE");
        gpsState().boot_stage_ = BootStage::NeedClock;
    } else {
        applyStorage(result.storage);
    }
    data_.storage.busy = gpsState().boot_stage_ == BootStage::NeedSettings || gpsState().boot_stage_ == BootStage::WaitSettings;
    data_.boot.set(BootItem::Tasks, storage_started_ ? BootCheckState::Passed : BootCheckState::Failed,
                   storage_started_ ? "3T/4Q" : "TASK ERR");
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[MEMORY] messages ui=");
        text.append(static_cast<unsigned>(sizeof(UiRequest)));
        text.append(" gps=");
        text.append(static_cast<unsigned>(sizeof(GpsRequest)));
        text.append(" storage=");
        text.append(static_cast<unsigned>(sizeof(StorageRequest)));
        text.append(" notify=");
        text.append(static_cast<unsigned>(sizeof(AppNotification)));
        text.append(" return=");
        text.append(static_cast<unsigned>(sizeof(ReturnMessage)));
        text.append(" sd_files=");
        text.append(config::SdMaxOpenFiles);
        text.append(" frame_bpp=");
        text.append(config::UiColorDepth);
    });
    bootChanged();
    if (!publishUiContent()) return false;
    if (usb_started_) CdcCommandTransport::setActivityHandler(wakeForCdc, this);
    return true;
}

bool GpsApplication::clockReady() const {
    uint64_t utc=0;
    return gpsState().boot_stage_==BootStage::WaitClock && systemClockUtcNow(utc);
}

bool GpsApplication::beginMode() {
    data_.boot.clock_waiting=false;
    if (screen_!=ScreenId::Boot && !setScreen(ScreenId::Boot)) return false;
    data_.boot.set(BootItem::SD,BootCheckState::Checking,"MOUNTING");
    bootChanged();
    if (!publishUiContent()) return false;
    mode_started_=true;
    StorageRequest request{};request.kind=MessageKind::ActivateStorage;
    SyncReturn result{};
    if (!callTask(TaskId::Storage,storage_.inbox(),request,result) || result.status!=OperationStatus::Ok) {
        data_.storage.card_state=CardState::Failed;
        data_.boot.set(BootItem::SD,BootCheckState::Failed,"NO STORE");
        gpsState().boot_stage_=BootStage::SelectMode;
    } else {
        applyStorage(result.storage);
        data_.boot.card(result.storage.card_state);
        gpsState().boot_stage_=BootStage::NeedSdDecision;
    }
    gpsState().boot_wait_started_at_=taskTimeMs();
    bootChanged();
    if(!publishUiContent())ui_data_dirty_=true;
    return true;
}

void GpsApplication::runClockOnce() {
    drainNotifications();
    if(ui_changed_)readUiContent();
    processClockAcquisition();
    advanceClockStartup();
    if(ui_data_dirty_)publishUiContent();
    if(!clockReady()) {
        AppNotification event{};
        if(notifications_.receive(event,pdMS_TO_TICKS(50)))handleNotification(event);
    }
}

void GpsApplication::updateCpuClock() {
    const bool reduce = mode_==DisplayMode::Background &&
        power::reduceCpuWhileScreenOff(data_.settings.power_level,BootMode::GpsLogger);
    if (reduce == cpu_reduced_) return;
    if (reduce) {
        const auto current=getCpuFrequencyMhz();
        if (current>power::ScreenOffCpuMhz && setCpuFrequencyMhz(power::ScreenOffCpuMhz)) {
            active_cpu_mhz_=current;
            cpu_reduced_=true;
        }
    } else if (active_cpu_mhz_ && setCpuFrequencyMhz(active_cpu_mhz_)) {
        cpu_reduced_=false;
    }
}

void GpsApplication::setDisplayMode(DisplayMode mode) {
    mode_=mode;
    updateCpuClock();
}

bool GpsApplication::saveClockTimeZone(int8_t offset_hours) {
    if(offset_hours==data_.settings.utc_offset_hours)return true;
    if(offset_hours < -12 || offset_hours > 14)return false;
    if(!mode_started_ && data_.storage.settings_state==SettingsState::Unavailable) {
        data_.settings.utc_offset_hours=offset_hours;
        setLocalUtcOffsetHours(offset_hours);
        ++data_.revision;ui_data_dirty_=true;
        return true;
    }
    StorageRequest request{};request.kind=MessageKind::SaveClockTimeZone;
    request.payload.clock_offset_hours=offset_hours;
    SyncReturn result{};
    if(!callTask(TaskId::Storage,storage_.inbox(),request,result) ||
       result.status!=OperationStatus::Ok)return false;
    applyStorage(result.storage);
    return data_.settings.utc_offset_hours==offset_hours;
}

bool GpsApplication::canSetClock() const {
    return !mode_started_ || (!gpsState().recorder_.control().id && loggerStopped(data_.recording,data_.storage.log));
}

void GpsApplication::processClockAcquisition() {
    if(!clock_acquire_pending_) return;
    if(!canSetClock() || screen_!=ScreenId::Settings || data_.settings.clock_mode!=SystemClockMode::Manual) {
        clock_acquire_pending_=clock_acquire_ready_=false;
        data_.clock_acquire=ClockAcquireState::Idle;
        ++data_.revision;ui_data_dirty_=true;
        return;
    }
    const uint32_t now=taskTimeMs();
    if(clock_acquire_ready_) {
        const uint32_t age=now-clock_sample_at_ms_;
        if(age<=ClockAcquisitionTimeoutMs && !saveClockTimeZone(clock_acquire_offset_hours_)) {
            clock_acquire_pending_=clock_acquire_ready_=false;
            data_.clock_acquire=ClockAcquireState::Idle;
            ++data_.revision;ui_data_dirty_=true;
            notifyError("TIME ZONE SAVE FAILED");
            return;
        }
        if(age<=ClockAcquisitionTimeoutMs &&
           setManualClockFromGps(clock_sample_utc_ms_+(taskTimeMs()-clock_sample_at_ms_))) {
            clock_acquire_pending_=clock_acquire_ready_=false;
            data_.clock_acquire=ClockAcquireState::Applied;
            ++data_.revision;ui_data_dirty_=true;
            if(mode_started_)notifyResult("CLOCK SET",ResultTone::Information);
            return;
        }
        clock_acquire_ready_=false;
    }
    if(now-clock_acquire_started_ms_>=ClockAcquisitionTimeoutMs) {
        clock_acquire_pending_=false;
        data_.clock_acquire=ClockAcquireState::TimedOut;
        ++data_.revision;ui_data_dirty_=true;
    }
}

bool GpsApplication::callUi(UiRequest& request, SyncReturn& result) {
    return callTask(TaskId::UI, ui_.inbox(), request, result);
}

bool GpsApplication::awaitSyncResult(SyncSendResult sent, SyncReturn& result) {
    if (sent != SyncSendResult::AwaitingResult) {
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[APP] sync send failed: ");
            text.append(static_cast<unsigned>(sent));
        });
        return false;
    }
    for (;;) {
        const auto received = sync_.receiveSyncResult(result, pdMS_TO_TICKS(50));
        if (received == SyncReceiveResult::Returned) return true;
        if (received == SyncReceiveResult::ProtocolError) {
            writeCdcDiagnostic([&](ConsoleText& text) { text.append("[APP] mismatched sync return; pending request retained"); });
        }
        // A timeout ends this receive call, not the accepted synchronous request.
        drainNotifications();
        vTaskDelay(1);
    }
}

bool GpsApplication::setScreen(ScreenId target, uint32_t action_id, ActionResult action_result) {
    if(!mode_started_ && target!=ScreenId::Boot && target!=ScreenId::Settings)return false;
    const auto previous=screen_;
    AppUiData frame = data_;
    prepareScreenView(frame,target,previous);
    UiRequest request{};
    request.kind = MessageKind::SetUiScreen;
    new (&request.payload.screen) SetUiScreen{
        target, DisplayMode::View, generation_ + 1, frame, action_id, action_result,
        target==ScreenId::Settings && !mode_started_};
    const uint32_t sent_revision = frame.revision;
    SyncReturn result{};
    if (!callUi(request, result) || result.status != OperationStatus::Ok) return false;
    // Commit working-resource ownership only after UI accepts the screen.
    // Old completions during the sync wait still see the original resources.
    {
        if(gpsState().map_request_.token)gpsState().map_cancel_=true;
        if(gpsState().map_session_.token)gpsState().map_session_close_=true;
    }
    screenResources().enter(screenGroup(target));
    if(screenResources().hasMap())screenResources().map()={};
    prepareScreenView(data_,target,previous);
    if(isLogBrowser(target) || isLogBrowser(previous))prepareLogScreen(target,previous);
    screen_ = target;
    setDisplayMode(DisplayMode::View);
    ++generation_;
    if (target == ScreenId::LivePlace || target == ScreenId::Map || viewingLogPoint(target)) refreshPlace();
    ui_data_dirty_ = data_.revision != sent_revision;
    if (action_id) last_ui_action_ = {action_id, action_result};
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[APP] screen=");
        text.append(target==ScreenId::Menu ? "Menu" : target==ScreenId::Map ? "Map" : target == ScreenId::LivePlace ? "LivePlace" : target == ScreenId::Boot ? "Boot" : target==ScreenId::Logs?"Logs":target==ScreenId::LogPoint?"LogPoint":target==ScreenId::LogProperties?"LogProperties":target==ScreenId::LogStatistics?"LogStatistics":target==ScreenId::GpsLogger?"GpsLogger":"Settings");
        text.append(" generation=");
        text.append(static_cast<unsigned long>(generation_));
        text.append(" action=");
        text.append(static_cast<unsigned long>(action_id));
        text.append(" stack_free=");
        text.append(static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    });
    return true;
}

void GpsApplication::handleNotification(const AppNotification& event) {
    if (event.source == TaskId::Storage && event.kind == MessageKind::CdcFileChunkReady) {
        if (event.request_id == cdc_file_loan_ && cdc_file_loan_)
            cdc_commands_.completeFileChunk(event.payload.cdc_chunk);
        return;
    }
    if (event.kind == MessageKind::CdcActivity) {
        if (event.source == TaskId::Application) cdc_wake_pending_.store(false);
        return;
    }

    if(event.source==TaskId::Storage && event.kind==MessageKind::AlarmRegionReady) {
        auto& state=gpsState();
        const auto& request=state.place_request_;
        if(state.place_queued_ && !state.place_alarm_seen_ && request.alarm_sample &&
           request.include_name && event.request_id==request.token) {
            state.place_alarm_seen_=true;
            completeAlarmSample(request,PlaceState::Ready,event.payload.alarm_region);
        }
        return;
    }
    if(event.source==TaskId::Storage && event.kind==MessageKind::LogExportProgress) {
        if(screen_==ScreenId::LogExport && data_.hasBrowse()) {
            auto& view=data_.editBrowse();
            const auto& update=event.payload.export_job;
            if(view.export_job.phase==ExportPhase::Running &&
               std::strcmp(view.export_job.name,update.name)==0 &&
               view.export_job.format==update.format && update.processed>=view.export_job.processed) {
                view.export_job=update;++view.revision;++data_.revision;ui_data_dirty_=true;
            }
        }
        return;
    }

    if(event.source==TaskId::Storage && event.kind==MessageKind::LogStatisticsProgress) {
        const auto& progress=event.payload.log_progress;
        if(screen_==ScreenId::LogStatistics && data_.hasBrowse() && progress.token==browse_waiting_ && progress.screen_generation==generation_ && !browse_cancel_) {
            auto& view=data_.editBrowse();view.statistics.processed=progress.processed;
            view.statistics.elapsed_ms=progress.elapsed_ms;view.statistics_total=progress.total;
            ++data_.revision;ui_data_dirty_=true;
        }
        return;
    }
    if(event.source==TaskId::Storage && event.kind==MessageKind::MapCompleted) {completeMap(event.payload.map);return;}
    if(event.source==TaskId::Storage && event.kind==MessageKind::DatasetProgress) {
        if(gpsState().dataset_applying_ && gpsState().dataset_waiting_ && event.payload.index_progress.token==gpsState().dataset_waiting_) {
            gpsState().dataset_progress_=event.payload.index_progress;gpsState().dataset_progress_dirty_=true;
        }
        return;
    }
    if (event.source == TaskId::UI && event.kind == MessageKind::UiContentChanged) ui_changed_ = true;
    if (event.source == TaskId::Storage && (event.kind == MessageKind::RgCacheStateChanged || event.kind == MessageKind::SdAccessChanged)) {
        const bool changed = event.kind == MessageKind::RgCacheStateChanged ?
            applyActivity(data_.storage.rg, event.payload.rg) : applyActivity(data_.storage.sd, event.payload.sd);
        if (changed) { ++data_.revision; ui_data_dirty_ = true; }
        return;
    }
    if (event.source == TaskId::Storage && (event.kind == MessageKind::SettingsWritten || event.kind == MessageKind::ReadCompleted || event.kind == MessageKind::ReadFailed || event.kind == MessageKind::StorageOperationCompleted || event.kind == MessageKind::StorageError || event.kind == MessageKind::LogWritten || event.kind==MessageKind::LogExportCompleted)) {
        const auto& completed = event.payload.storage_completion;
        applyStorage(completed.snapshot);

        if(completed.read_kind==StorageReadKind::Export) {
            if(screen_==ScreenId::LogExport && data_.hasBrowse()) {
                auto& view=data_.editBrowse();
                if(std::strcmp(view.export_job.name,completed.export_job.name)==0) {
                    const bool failed=completed.export_job.phase==ExportPhase::Failed &&
                        view.export_job.phase!=ExportPhase::Failed;
                    view.export_job=completed.export_job;++view.revision;++data_.revision;ui_data_dirty_=true;
                    if(failed)notifyError(exportErrorName(completed.export_job.error));
                }
            }
            return;
        }

        if (completed.read_kind == StorageReadKind::DatasetBrowser) { completeDataset(completed.dataset); return; }
        if(completed.read_kind==StorageReadKind::LogBrowse) {
            if (completed.logs) completeBrowser(*completed.logs);
            return;
        }
        if (completed.read_kind == StorageReadKind::Log) { gpsState().recorder_.retryAt(taskTimeMs()); return; }
        if (completed.read_kind == StorageReadKind::Dataset) {
            if (completed.request_id != gpsState().dataset_check_waiting_) return;
            gpsState().dataset_check_waiting_ = 0;
            if(completed.dataset_check.state==PlaceState::Waiting) {
                if(screen_==ScreenId::Boot && gpsState().boot_stage_==BootStage::WaitDataset)gpsState().boot_stage_=BootStage::NeedDataset;
                else gpsState().dataset_check_needed_=true;
                return;
            }
            if (applyDatasetInfo(data_.dataset, completed.dataset_check.info)) refreshPlace();
            if (screen_ == ScreenId::Boot && gpsState().boot_stage_ == BootStage::WaitDataset && completed.request_id == BootDatasetRequest) {
                data_.boot.dataset(completed.dataset_check.state); gpsState().boot_stage_ = BootStage::Complete; bootChanged();
            }
            return;
        }
        if (completed.read_kind == StorageReadKind::Settings && gpsState().boot_stage_ == BootStage::WaitSettings && completed.request_id == BootSettingsRequest) {
            if(event.kind==MessageKind::ReadFailed && completed.settings_read==PlaceState::Waiting) {
                gpsState().boot_stage_=BootStage::NeedSettings;
            } else {
                data_.boot.settings(completed.snapshot.settings_state);
                gpsState().boot_stage_=BootStage::NeedClock;
            }
            bootChanged();
            return;
        }
        if (completed.read_kind == StorageReadKind::Place) {
            // Only stage completion here: this handler also runs while another
            // synchronous call is waiting. UI commands run later in processPlace.
            auto& state=gpsState();
            if(state.place_queued_ && completed.request_id==state.place_request_.token &&
               completed.place_loan==state.place_request_.buffer.id) {
                state.place_completion_ready_=true;
            }
            return;
        }
        const bool requested=completed.operation_id && completed.operation_id==storage_operation_id_;
        const bool boot_setup=gpsState().boot_stage_==BootStage::WaitSdOperation && requested;
        const bool quiet_save=requested && quiet_settings_save_;
        const bool usb_restart_notice=requested && usb_restart_notice_;
        if (requested) {
            storage_operation_id_ = 0;
            quiet_settings_save_ = false;
            usb_restart_notice_ = false;
        }
        if(boot_setup) {
            if(completed.snapshot.operation_ok && completed.snapshot.card_state==CardState::Mounted)restart_pending_=true;
            else {
                notifyError("SD SETUP FAILED");
                data_.boot.card(completed.snapshot.card_state);
                data_.boot.set(BootItem::SD,BootCheckState::Failed,"SETUP ERR");
                gpsState().boot_stage_=BootStage::SelectMode;
                gpsState().boot_wait_started_at_=taskTimeMs();
                bootChanged();
            }
            return;
        }
        if (requested && completed.snapshot.operation == StorageOperation::PrepareRestart) {
            if (completed.snapshot.operation_ok) restart_pending_ = true;
            else {
                data_.restarting = false;
                notifyError("SD OPERATION FAILED");
            }
            return;
        }
        if (!completed.snapshot.operation_ok) {
            const char* text = completed.snapshot.operation==StorageOperation::SaveSettings || completed.operation_id==0
                    ? "SETTINGS ERROR" : "SD OPERATION FAILED";
            if (requested) notifyError(text);
            else if (!completed.operation_id) message(text);
        } else if (completed.snapshot.operation == StorageOperation::SaveSettings) {
            if (usb_restart_notice) notifyResult("USB serial changes\ntake effect after restart",ResultTone::Information);
            else if (requested && !quiet_save) notifyResult("SETTINGS SAVED",ResultTone::Information);
        } else if (completed.snapshot.operation == StorageOperation::Unmount) {
            if (requested) notifyResult("SAFE TO REMOVE SD",ResultTone::Information);
        } else if (completed.snapshot.operation == StorageOperation::Format) restart_pending_ = true;
        else if (completed.snapshot.operation == StorageOperation::Remount) {
            gpsState().dataset_check_needed_ = true;
            refreshPlace();
            if (requested) notifyResult("SD MOUNTED",ResultTone::Information);
        }
    }
    if (event.source == TaskId::GPS && (event.kind == MessageKind::GpsSampleReady || event.kind == MessageKind::GpsStatusChanged)) {
        const auto old_state = data_.gps.reception;
        const bool had_fix = data_.gps.fix.valid;
        if (!applyGpsSnapshot(data_.gps, event.payload.gps)) return;
        const auto clock_sample=GpsClockSample::from(data_.gps);
        if(clock_acquire_pending_ && clock_sample.follows(clock_acquire_started_ms_,clock_acquire_seq_)) {
            clock_sample_utc_ms_=clock_sample.utc_ms;
            clock_sample_at_ms_=clock_sample.at_ms;
            clock_acquire_ready_=true;
        }
        if ((!data_.gps.fix.valid || !had_fix) && !viewingLogPoint(screen_)) refreshPlace();
        adoptLogSample();
        ++data_.revision;
        ui_data_dirty_ = true;
        // No nested synchronous UI request here, including during another task's result wait.
        if (old_state != data_.gps.reception)
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[GPS] ");
                text.append(gpsReceptionName(data_.gps.reception));
            });
        if constexpr (config::DetailedDiagnostics) {
            if (data_.gps.fix.valid) writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[GPS] FIX LAT=");
                text.append(LogCoordinate{data_.gps.fix.latitude});
                text.append(" LON=");
                text.append(LogCoordinate{data_.gps.fix.longitude});
                text.append(" sample=");
                text.append(static_cast<unsigned long>(data_.gps.sample_seq));
            });
        }
    }
}

bool GpsApplication::publishUiContent(uint32_t action_id, ActionResult action_result) {
    const AppUiData frame = data_;
    UiRequest request{};
    request.kind = MessageKind::UpdateUiContent;
    new (&request.payload.update) UpdateUiContent{mode_, generation_, frame, action_id, action_result};
    const uint32_t sent_revision = frame.revision;
    SyncReturn result{};
    const bool accepted = callUi(request, result) && result.status == OperationStatus::Ok;
    // A newer GPS notification may arrive while this update's result is awaited.
    ui_data_dirty_ = !accepted || data_.revision != sent_revision;
    return accepted;
}

void GpsApplication::drainNotifications() {
    AppNotification event{};
    // Bound this work so result retrieval is revisited even under notification load.
    for (unsigned i = 0; i < 8 && notifications_.receive(event); ++i) handleNotification(event);
}

bool GpsApplication::readUiSnapshot(UiSnapshot& content) {
    // Release the large request/result frame before dispatching an action that
    // can send another UI request. Only the small immutable snapshot survives.
    UiRequest request{};
    request.kind = MessageKind::GetUiContent;
    SyncReturn result{};
    if (!callUi(request, result) || result.status != OperationStatus::Ok) return false;
    content = result.content;
    return true;
}

void GpsApplication::finishUiAction(uint32_t action_id,bool accepted) {
    const auto result = accepted ? ActionResult::Applied : ActionResult::Rejected;
    last_ui_action_ = {action_id, result};
    if (!publishUiContent(action_id, result)) ui_changed_ = true;
}

void GpsApplication::readUiContent() {
    ui_changed_ = false;
    UiSnapshot content{};
    if (!readUiSnapshot(content)) {
        ui_changed_ = true;
        vTaskDelay(pdMS_TO_TICKS(10));
        return;
    }
    const auto& action = content.action;
    if (action.kind == ActionKind::None) return;
    if (content.screen != screen_ || action.screen_generation != generation_ || content.screen_generation != generation_) {
        if (!publishUiContent(action.action_id, ActionResult::Rejected)) ui_changed_ = true;
        return;
    }
    if (action.action_id == last_ui_action_.id) {
        if (!publishUiContent(action.action_id, last_ui_action_.result)) ui_changed_ = true;
        return;
    }

    if(action.kind==ActionKind::BootClock && !mode_started_ &&
       gpsState().boot_stage_==BootStage::WaitClock && data_.boot.clock_waiting && !clockReady()) {
        const bool open=screen_==ScreenId::Boot && action.target==ScreenId::Settings;
        const bool retry=screen_==ScreenId::Settings && content.page==SettingsPage::Clock && action.target==ScreenId::Boot;
        if((open || retry) && setScreen(action.target,action.action_id,ActionResult::Applied)) {
            if(retry)gpsState().boot_wait_started_at_=taskTimeMs();
        } else finishUiAction(action.action_id,false);
        return;
    }

    // Before the clock gate opens, only time entry and the deferred boot
    // maintenance request are legal. Storage and mode operations start later.
    if(!mode_started_ && action.kind!=ActionKind::SetClock &&
       action.kind!=ActionKind::AcquireGpsClock && action.kind!=ActionKind::CancelGpsClock &&
       action.kind!=ActionKind::Maintenance) {
        finishUiAction(action.action_id,false);
        return;
    }

    if(action.kind==ActionKind::BootSetup && screen_==ScreenId::Boot &&
       gpsState().boot_stage_==BootStage::AwaitSdDecision && data_.boot.setup_prompt!=BootSetupPrompt::None) {
        const auto prompt=data_.boot.setup_prompt;
        data_.boot.setup_prompt=BootSetupPrompt::None;
        bool accepted=true;
        if(action.confirmed) {
            gpsState().boot_stage_=BootStage::WaitSdOperation;
            data_.boot.set(BootItem::SD,BootCheckState::Checking,"PREPARING");
            UiAction command=action;
            command.storage_operation=prompt==BootSetupPrompt::Format?StorageOperation::Format:StorageOperation::PrepareDirectories;
            accepted=operateStorage(command);
        }
        if(!action.confirmed || !accepted) {
            gpsState().boot_stage_=BootStage::SelectMode;
            gpsState().boot_wait_started_at_=taskTimeMs();
            data_.boot.card(data_.storage.card_state);
        }
        bootChanged();finishUiAction(action.action_id,accepted);
        return;
    }


    if(screen_==ScreenId::Settings && content.page==SettingsPage::Alarm && mode_==DisplayMode::View && action.kind==ActionKind::PreviewAlarm) {
        const auto& candidate=action.settings.alert;
        finishUiAction(action.action_id,!data_.storage.nvs_error && alarm::valid(candidate) && playAlarm(candidate,true));
        return;
    }
    if(action.kind==ActionKind::MapScale) {
        const bool accepted=changeMapScale(action.map_scale);
        finishUiAction(action.action_id,accepted);
        return;
    }
    if(action.kind==ActionKind::AcquireGpsClock && screen_==ScreenId::Settings &&
       content.page==SettingsPage::Clock && mode_==DisplayMode::View && canSetClock() &&
       data_.settings.clock_mode==SystemClockMode::Manual) {
        const bool available=data_.boot.checks[static_cast<unsigned>(BootItem::GPS)].state==BootCheckState::Passed &&
            data_.gps.reception!=GpsReception::Unavailable;
        if(available) {
            clock_acquire_pending_=true;clock_acquire_ready_=false;
            clock_acquire_started_ms_=taskTimeMs();clock_acquire_seq_=data_.gps.sample_seq;
            clock_acquire_offset_hours_=action.clock_offset_hours;
            data_.clock_acquire=ClockAcquireState::Waiting;
            ++data_.revision;ui_data_dirty_=true;
        } else notifyError("GPS UNAVAILABLE");
        finishUiAction(action.action_id,available);
        return;
    }
    if(action.kind==ActionKind::CancelGpsClock && screen_==ScreenId::Settings &&
       content.page==SettingsPage::Clock) {
        clock_acquire_pending_=clock_acquire_ready_=false;
        data_.clock_acquire=ClockAcquireState::Idle;
        ++data_.revision;ui_data_dirty_=true;
        finishUiAction(action.action_id,true);
        return;
    }
    if(action.kind==ActionKind::SetClock && screen_==ScreenId::Settings &&
       content.page==SettingsPage::Clock && mode_==DisplayMode::View && canSetClock() &&
       (data_.settings.clock_mode==SystemClockMode::Manual ||
        (data_.settings.clock_mode==SystemClockMode::Gps && action.clock_gps_fallback))) {
        const auto& input=action.clock_input;
        const LocalDateTime local{input.year,input.month,input.day,input.hour,input.minute,0};
        uint64_t validated_utc=0;
        const bool valid=localMinuteUtc(local,action.clock_offset_hours,validated_utc);
        if(valid && !saveClockTimeZone(action.clock_offset_hours)) {
            notifyError("TIME ZONE SAVE FAILED");
            finishUiAction(action.action_id,false);
            return;
        }
        const bool accepted=valid && (action.clock_gps_fallback?
            setGpsModeClockLocalFallback(local):setManualClockLocal(local));
        if(accepted) {
            data_.clock_acquire=ClockAcquireState::Idle;
            StorageRequest request{};request.kind=MessageKind::SaveClockHint;request.payload.clock_hint=input;
            SyncReturn saved{};
            if(callTask(TaskId::Storage,storage_.inbox(),request,saved) && saved.status==OperationStatus::Ok) {
                applyStorage(saved.storage);
            } else if(mode_started_)notifyError("CLOCK PRESET NOT SAVED");
            else writeCdcDiagnostic([&](ConsoleText& text) { text.append("[CLOCK] preset not saved"); });
        }
        if(!accepted)notifyError("INVALID TIME");
        finishUiAction(action.action_id,accepted);
        return;
    }
    if (action.kind == ActionKind::Maintenance && mode_ == DisplayMode::View && (screen_ == ScreenId::Boot || (screen_ == ScreenId::LivePlace && placeIssue(data_) != PlaceState::Ready))) {
        const bool allowed = datasetChangeReady() && !restart_pending_;
        if (allowed) {
            data_.boot.maintenance = true;
            bootChanged();
            writeCdcDiagnostic([&](ConsoleText& text) { text.append("[BOOT] maintenance requested; automatic GPS/GIS startup disabled"); });
        } else message("STOP LOGGER FIRST");
        finishUiAction(action.action_id,allowed);
        if (allowed && mode_started_) enterMaintenance();
        return;
    }
    if (action.kind == ActionKind::RestartLogger && data_.boot.maintenance && screen_ == ScreenId::Settings && content.page == SettingsPage::Root && action.confirmed && datasetChangeReady()) {
        // Do not interrupt a storage operation; its completion must be observed first.
        const bool allowed = !data_.storage.busy && !storage_operation_id_ && !gpsState().dataset_waiting_;
        if (allowed) restart_pending_ = true;
        else message("STORAGE BUSY");
        finishUiAction(action.action_id,allowed);
        return;
    }
    if (action.kind == ActionKind::Wake && mode_ == DisplayMode::Background) {
        setDisplayMode(DisplayMode::View);
        finishUiAction(action.action_id,true);
        return;
    }

    if (action.kind == ActionKind::Sleep && mode_ == DisplayMode::View) {
        setDisplayMode(DisplayMode::Background);
        if(viewingLogPoint(screen_)) {data_.editBrowse().playing=false;++data_.revision;}
        finishUiAction(action.action_id,true);
        return;
    }
    if (mode_ == DisplayMode::View && screen_ == ScreenId::Settings && content.page == SettingsPage::System) {
        if (action.kind == ActionKind::SaveBootMode || action.kind == ActionKind::SaveBlePhy) {
            finishUiAction(action.action_id,saveStartupSetting(action));
            return;
        }
        if (action.kind == ActionKind::RestartSystem && action.confirmed) {
            const bool log_stopped = datasetChangeReady();
            bool ready = systemRestartAllowed(data_) && log_stopped &&
                         !storage_operation_id_ && !gpsState().dataset_waiting_;
            if (ready) {
                data_.restarting = true;
                if (data_.storage.card_state == CardState::Mounted) {
                    auto prepare = action;
                    prepare.storage_operation = StorageOperation::PrepareRestart;
                    ready = operateStorage(prepare);
                    if (!ready) data_.restarting = false;
                } else restart_pending_ = true;
            } else notifyError(log_stopped ? "STORAGE BUSY" : "STOP LOGGER FIRST");
            finishUiAction(action.action_id,ready);
            return;
        }
    }
    if (screen_ == ScreenId::Settings && mode_ == DisplayMode::View && ((action.kind == ActionKind::SaveSettings && (content.page == SettingsPage::Operation || content.page == SettingsPage::Alarm)) || (action.kind == ActionKind::ResetSettings && content.page == SettingsPage::Reset && action.confirmed) || (action.kind == ActionKind::Storage && content.page == SettingsPage::Storage))) {
        const bool accepted = operateStorage(action);
        finishUiAction(action.action_id,accepted);
        return;
    }
    if (action.kind == ActionKind::Dataset && screen_ == ScreenId::Settings && mode_ == DisplayMode::View) {
        const bool accepted = operateDataset(action);
        finishUiAction(action.action_id,accepted);
        return;
    }
    if (action.kind == ActionKind::Logging && mode_ == DisplayMode::View) {
        if (!queueLogAction(action)) {
            finishUiAction(action.action_id,false);
        }
        return;
    }
    if(action.kind==ActionKind::Browse && isLogBrowser(screen_) && mode_==DisplayMode::View) {
        const auto before=generation_;
        const bool accepted=operateBrowser(action);
        if (before == generation_) finishUiAction(action.action_id, accepted);
        return;
    }
    const bool valid = mode_started_ && !data_.boot.maintenance && action.kind == ActionKind::ChangeScreen &&
                       ((screen_ == ScreenId::Boot && data_.boot.complete && action.target == ScreenId::LivePlace) ||
                        (rootScreenTransition(screen_, content.page, action.target) && !data_.browse().deleting) ||
                        (screen_==ScreenId::LogProperties && action.target==ScreenId::Logs) ||
                        (screen_==ScreenId::LogPoint && action.target==ScreenId::LogProperties) ||
                        (screen_==ScreenId::LogExport && data_.browse().export_job.phase!=ExportPhase::Running &&
                         action.target==(data_.browse().export_from_properties?ScreenId::LogProperties:ScreenId::Logs)) ||
                        (screen_==ScreenId::LogStatistics && action.target==(data_.browse().statistics_from_point?ScreenId::LogPoint:ScreenId::LogProperties)));
    if (valid) {
        if (!setScreen(action.target, action.action_id, ActionResult::Applied)) ui_changed_ = true;
    } else {
        finishUiAction(action.action_id, false);
    }
}

void GpsApplication::notifyResult(const char* text, ResultTone tone) {
    data_.message[0] = '\0';
    data_.result_notice = text && *text ? text : "OPERATION FAILED";
    data_.result_tone = tone;
    ++data_.result_notice_revision;
    ++data_.revision;
    ui_data_dirty_ = true;
}

void GpsApplication::message(const char* value) {
    std::snprintf(data_.message, sizeof(data_.message), "%s", value);
    data_.message_at_ms = taskTimeMs();
    ++data_.revision;
    ui_data_dirty_ = true;
}

void GpsApplication::applyStorage(const StorageSnapshot& state) {
    if (!state.revision || (data_.storage.revision && static_cast<int32_t>(state.revision - data_.storage.revision) <= 0)) return;
    const auto old_card = data_.storage.card_state;
    const auto old_dataset = data_.settings.dataset;
    const auto old_failure = data_.storage.dataset_failure.revision;
    const auto rg = data_.storage.rg;
    const auto sd = data_.storage.sd;
    const auto log = data_.storage.log;
    const auto log_result = data_.storage.log_result;
    data_.storage = state;

    // App can have accepted more RAM records since Storage constructed this notification.
    if (applyLogSnapshot(data_.storage.log, log) || (log.revision && log.revision == data_.storage.log.revision)) data_.storage.log_result = log_result;
    applyActivity(data_.storage.rg, rg);
    applyActivity(data_.storage.sd, sd);
    if (state.settings_state == SettingsState::Defaults || state.settings_state == SettingsState::Loaded || state.settings_state == SettingsState::Saved || (state.dataset_failure.revision && !state.settings.dataset)) {
        data_.settings = state.settings;
        setSystemClockMode(data_.settings.clock_mode);
    }
    if(state.dataset_failure.revision!=old_failure && screen_==ScreenId::Boot) data_.boot.settings(state.settings_state);
    if (!data_.settings.dataset) {
        data_.dataset.state = PlaceState::Unselected;
        if (old_dataset || data_.place_state != PlaceState::Unselected) refreshPlace();
    } else if (state.card_state!=CardState::Mounted) {
        if(data_.dataset.state!=PlaceState::NoCard || old_card!=state.card_state || !old_dataset) {
            data_.dataset={PlaceState::NoCard,0,config::MaxDatasetChunks,data_.dataset.generation};
            refreshPlace();
        }
    } else if (old_card!=CardState::Mounted) {
        data_.dataset={PlaceState::Waiting,0,config::MaxDatasetChunks,data_.dataset.generation};
        refreshPlace();
    }
    ++data_.revision;
    ui_data_dirty_ = true;
}

bool GpsApplication::operateStorage(const UiAction& action) {
    if (!storage_started_) { notifyError("STORAGE UNAVAILABLE"); return false; }
    if (gpsState().dataset_applying_ || data_.storage.busy || storage_operation_id_) { notifyError("STORAGE BUSY"); return false; }
    const bool saving = action.kind == ActionKind::SaveSettings || action.kind == ActionKind::ResetSettings;
    const auto value = action.kind == ActionKind::ResetSettings ? defaultSettings() : action.settings;
    if (action.kind == ActionKind::ResetSettings && (data_.settings.dataset || data_.settings.wordbook_language[0])) {
        DatasetRequest reset{}; reset.action = DatasetAction::Clear; reset.reset_settings = true;
        return requestDataset(reset);
    }
    if (saving && (!validSettings(value) || value.gps_mode != 0 || value.dataset != data_.settings.dataset || std::strcmp(value.wordbook_language, data_.settings.wordbook_language))) {
        notifyError("SETTING NOT AVAILABLE"); return false;
    }
    if (!saving && (data_.storage.log.open || data_.storage.log.closing || data_.storage.log.buffered || gpsState().recorder_.control().id)) {
        notifyError("STOP LOGGER FIRST"); return false;
    }
    if (!saving && (action.storage_operation == StorageOperation::None || action.storage_operation == StorageOperation::SaveSettings || (action.storage_operation == StorageOperation::Format && !action.confirmed))) {
        notifyError("INVALID SD OPERATION"); return false;
    }
    StorageRequest request{};
    request.kind = saving ? MessageKind::SaveSettings : MessageKind::OperateStorage;
    request.payload.storage_command = {saving ? StorageOperation::SaveSettings : action.storage_operation,
                                       saving?value:data_.settings, action.action_id, action.confirmed};
    SyncReturn result{};
    storage_operation_id_ = action.action_id;
    quiet_settings_save_ = action.kind==ActionKind::SaveSettings;
    const bool next_usb = power::policy(value.power_level,BootMode::GpsLogger).usb_enabled;
    const bool old_usb = power::policy(data_.settings.power_level,BootMode::GpsLogger).usb_enabled;
    usb_restart_notice_ = quiet_settings_save_ && old_usb != next_usb && next_usb != usb_started_;
    if (!callTask(TaskId::Storage, storage_.inbox(), request, result) || result.status != OperationStatus::Ok) {
        storage_operation_id_ = 0;
        quiet_settings_save_ = false;
        usb_restart_notice_ = false;
        notifyError(saving ? "SETTINGS SAVE REJECTED" : "SD OPERATION REJECTED");
        return false;
    }
    applyStorage(result.storage);
    if (storage_operation_id_ && !quiet_settings_save_)
        message(action.storage_operation == StorageOperation::PrepareRestart ? "RESTARTING..." :
                saving ? "SAVING SETTINGS..." : "SD WORKING...");
    return true;
}

void GpsApplication::refreshPlace() {

    gpsState().place_flow_.refresh();
    clearPlacePresentation(data_, !data_.settings.dataset ? PlaceState::Unselected :
                           data_.storage.card_state != CardState::Mounted ? PlaceState::NoCard :
                           datasetInactive(data_.dataset.state) ? data_.dataset.state :
                           !displayedFix(screen_,data_).valid ? PlaceState::NoFix : PlaceState::Waiting);
    ++data_.revision;
    ui_data_dirty_ = true;
}

bool GpsApplication::canSearchPlace() const {
    return !ui_.cdcExchange().transferActive() && canRequestRegion() && !data_.boot.maintenance &&
           (screen_ == ScreenId::LivePlace || screen_ == ScreenId::Map ||
            (viewingLogPoint(screen_) && data_.browse().point_loaded && !data_.browse().loading && data_.browse().error==LogReadError::None)) &&
           mode_ == DisplayMode::View && displayedFix(screen_,data_).valid;
}

bool GpsApplication::canRequestRegion() const {
    const auto& state=gpsState();
    return storage_started_ && data_.settings.dataset && data_.storage.card_state==CardState::Mounted &&
           data_.dataset.state==PlaceState::Ready && !data_.storage.busy && !browse_waiting_ &&
           !state.place_request_.token && !state.map_request_.token && !state.dataset_pending_ && !state.dataset_waiting_ &&
           !state.dataset_check_needed_ && !state.dataset_check_waiting_;
}

void GpsApplication::requestPlace() {
    if(!canRequestRegion())return;
    auto& state=gpsState();
    const bool replay=viewingLogPoint(screen_);
    const auto& displayed=displayedFix(screen_,data_);
    const uint32_t displayed_sample=replay?data_.browse().index+1:data_.gps.sample_seq;
    bool show_name=canSearchPlace();
    if(show_name && state.place_flow_.sameCell(displayed,data_.dataset.unit_inv_x,data_.dataset.unit_inv_y)) {
        // The area is already known: keep the main-screen coordinates current
        // without reading code pixels, touching the name LRU or issuing SD work.
        if(data_.place_fix.latitude!=displayed.latitude || data_.place_fix.longitude!=displayed.longitude) {
            data_.place_fix=displayed;++data_.revision;ui_data_dirty_=true;
        }
        show_name=false;
    }
    show_name=show_name && state.place_flow_.waitMs(displayed_sample)==0;
    bool check_alarm=alarmAvailable() && data_.gps.sample_seq && state.alarm_sample_seq_!=data_.gps.sample_seq;
    if(replay && show_name && check_alarm) {
        // Replay and the live alarm use different coordinates. Let each proceed
        // on its own turn when both have pending fixes.
        if(state.place_last_replay_)show_name=false;
        else check_alarm=false;
    }
    if(!show_name && !check_alarm)return;
    const auto& fix=show_name?displayed:data_.gps.fix;
    const uint32_t sample=show_name?displayed_sample:data_.gps.sample_seq;
    StorageRequest request{};
    request.kind = MessageKind::SearchPlace;
    request.source = TaskId::Application;
    if (++gpsState().place_request_id_ == 0) ++gpsState().place_request_id_;
    request.request_id = gpsState().place_request_id_;
    request.sent_at_ms = taskTimeMs();
    auto& search=request.payload.place_request;
    search={generation_,sample,fix};search.token=request.request_id;
    search.dataset_generation=data_.dataset.generation;
    search.alarm_sample=check_alarm;
    search.include_name=show_name;
    if(check_alarm) {
        search.alarm_revision=state.alarm_revision_;
        search.neighborhood=data_.settings.alert.judgement!=alarm::Judgement::Immediate;
    }
    search.work_bytes=config::IndexReadBufferBytes;
    if(!placeUiCommand(MessageKind::BeginPlaceSearch,search,&search.buffer))return;
    // A queue-full or changed dataset still leaves a loan to return to UI.
    if(search.dataset_generation!=data_.dataset.generation || sendSpeculative(storage_.inbox(),request)!=SpeculativeResult::Queued) {
        state.place_request_=search;state.place_queued_=false;
        state.place_completion_ready_=state.place_discard_=true;
        return;
    }
    state.place_request_=search;state.place_queued_=true;
    state.place_completion_ready_=state.place_discard_=false;
    state.place_started_last_=true;state.place_last_replay_=replay && show_name;
    if(check_alarm)state.alarm_sample_seq_=search.sample_seq;
    if(show_name) {
        state.place_flow_.sent(request.request_id,search);
        beginPlacePresentation(data_,search);
        ++data_.revision;ui_data_dirty_=true;
    }
}

bool GpsApplication::placeUiCommand(MessageKind kind,const PlaceRequest& request,map::BufferLease* buffer) {
    UiRequest command{};command.kind=kind;command.payload.place=request;
    SyncReturn result{};
    if(!callUi(command,result) || result.status!=OperationStatus::Ok)return false;
    if(buffer)*buffer=result.map_buffer;
    return true;
}

void GpsApplication::processPlace() {
    auto& state=gpsState();
    if(!state.place_request_.token || !state.place_completion_ready_)return;
    const auto request=state.place_request_;
    const auto& result=*placeResultMemory(request);
    const bool valid=state.place_queued_ && samePlaceRequest(result.request,request);
    const auto alarm_state=valid?result.state:PlaceState::NotFound;
    const auto observation=valid?result.alarm:alarm::Observation{};
    if(state.place_queued_ && request.include_name) {
        // UI retains the display text. Read the state before the synchronous
        // commit returns the workspace and ends the result's lifetime.
        const auto place = placeCompletion(result);
        const bool has_text = result.lines[0][0] || result.lines[1][0];
        const bool accepted=valid && place.state!=PlaceState::Waiting && applyDatasetInfo(data_.dataset,place.dataset);
        const auto canPublish = [&] {
            const bool replay=viewingLogPoint(screen_);
            return accepted && !state.place_discard_ &&
                state.place_flow_.accepts(request.token,request.screen_generation,generation_) &&
                request.dataset_generation==data_.dataset.generation &&
                !datasetInactive(data_.dataset.state) && !datasetInactive(place.state) && mode_==DisplayMode::View &&
                (screen_==ScreenId::LivePlace || screen_==ScreenId::Map || replay) && displayedFix(screen_,data_).valid &&
                (!replay || (!data_.browse().loading && request.sample_seq==data_.browse().index+1));
        };
        const bool committed=canPublish() && placeUiCommand(MessageKind::CommitPlaceSearch,request);
        if(!committed) {
            state.place_discard_=true;
            if(!placeUiCommand(MessageKind::DiscardPlaceSearch,request))return;
        }
        // GPS or Storage notifications may invalidate the result while App
        // waits for UI. A successful commit already returned the loan.
        const bool publish=committed && canPublish();
        state.place_flow_.completed(request.token,request.screen_generation,generation_);
        if(publish) {
            applyPlaceState(data_,place,has_text);
            if constexpr (config::DetailedDiagnostics) writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[APP] place state=");
                text.append(placeStateName(place.state));
            });
        } else if(committed || (accepted && datasetInactive(data_.dataset.state))) {
            refreshPlace();
        } else state.place_flow_.refresh();
        ++data_.revision;ui_data_dirty_=true;
    } else if(!placeUiCommand(MessageKind::DiscardPlaceSearch,request))return;
    if(valid && !state.place_alarm_seen_)completeAlarmSample(request,alarm_state,observation);
    state.place_request_={};state.place_completion_ready_=state.place_queued_=state.place_discard_=state.place_alarm_seen_=false;
}

void GpsApplication::bootChanged() {
    ++data_.revision;
    ui_data_dirty_ = true;
}

void GpsApplication::initializeGps() {
    GpsRequest request{};
    request.kind = MessageKind::StartGpsReception;
    SyncReturn result{};
    const bool gps_started = gps_.initialize() && gps_.start("GPS", 4096, 2);
    if (!gps_started || !callTask(TaskId::GPS, gps_.inbox(), request, result) || result.status != OperationStatus::Ok) {
        data_.gps = {};
        data_.gps.reception = GpsReception::Unavailable;
        ++data_.revision;
        ui_data_dirty_ = true;
        writeCdcDiagnostic([&](ConsoleText& text) { text.append("[APP] GPS initialization failed; UI remains available"); });
        data_.boot.set(BootItem::GPS, BootCheckState::Failed, "UART ERR");
    } else {
        applyGpsSnapshot(data_.gps, result.gps);
        data_.boot.set(BootItem::GPS, BootCheckState::Passed, "UART OK");
    }
    const bool tasks_ok = gps_started && data_.boot.checks[static_cast<unsigned>(BootItem::Tasks)].state == BootCheckState::Passed;
    data_.boot.set(BootItem::Tasks, tasks_ok ? BootCheckState::Passed : BootCheckState::Failed, tasks_ok ? "4T/5Q" : "TASK ERR");
    bootChanged();
}

void GpsApplication::enterMaintenance() {
    gpsState().boot_stage_ = BootStage::Complete;
    if (screen_ == ScreenId::Settings) return;
    if (screen_ == ScreenId::Boot) {
        if (data_.boot.checks[static_cast<unsigned>(BootItem::GPS)].state == BootCheckState::Checking)
            data_.boot.set(BootItem::GPS, BootCheckState::Warning, "SKIPPED");
        if (data_.boot.checks[static_cast<unsigned>(BootItem::Dataset)].state == BootCheckState::Pending)
            data_.boot.set(BootItem::Dataset, BootCheckState::Warning, "SKIPPED");
    }
    bootChanged();
    if (setScreen(ScreenId::Settings)) writeCdcDiagnostic([&](ConsoleText& text) { text.append("[BOOT] maintenance settings ready; automatic GPS logging/GIS disabled"); });
}

void GpsApplication::advanceClockStartup() {
    if (gpsState().boot_stage_ == BootStage::NeedSettings) {
        StorageRequest request{};
        request.kind=MessageKind::LoadSettings;
        request.source=TaskId::Application;
        request.request_id=BootSettingsRequest;
        request.sent_at_ms=taskTimeMs();
        if(sendSpeculative(storage_.inbox(),request)==SpeculativeResult::Queued) {
            gpsState().boot_stage_=BootStage::WaitSettings;
            data_.boot.set(BootItem::Settings,BootCheckState::Checking,"READING");
            data_.storage.busy=true;
            bootChanged();
        }
        return;
    }
    if (gpsState().boot_stage_ == BootStage::NeedClock) {
        initializeGps();
        gpsState().boot_stage_=BootStage::WaitClock;
        gpsState().boot_wait_started_at_=taskTimeMs();
        data_.boot.clock_waiting=data_.settings.clock_mode==SystemClockMode::Gps && !clockReady();
    }
    if (gpsState().boot_stage_ == BootStage::WaitClock && screen_==ScreenId::Boot && !clockReady() &&
        (!data_.boot.clock_waiting || taskTimeMs()-gpsState().boot_wait_started_at_>=ClockAcquisitionTimeoutMs))
        setScreen(ScreenId::Settings);
}

void GpsApplication::advanceBoot() {
    if (data_.boot.maintenance) {
        enterMaintenance();
        return;
    }
    if (screen_ != ScreenId::Boot) return;
    if (gpsState().boot_stage_ == BootStage::NeedSdDecision) {
        const auto card=data_.storage.card_state;
        data_.boot.setup_prompt=card==CardState::Unsupported?BootSetupPrompt::Format:
                                card==CardState::NeedsSetup?BootSetupPrompt::Directories:BootSetupPrompt::None;
        gpsState().boot_stage_=data_.boot.setup_prompt==BootSetupPrompt::None?BootStage::SelectMode:BootStage::AwaitSdDecision;
        bootChanged();
        if(gpsState().boot_stage_==BootStage::AwaitSdDecision)return;
    }
    if (gpsState().boot_stage_ == BootStage::SelectMode) {
        if (taskTimeMs() - gpsState().boot_wait_started_at_ < config::BootMaintenanceWindowMs) return;
        gpsState().boot_stage_ = BootStage::NeedDataset;
        // Process a pending maintenance key before starting the dataset check.
        if (ui_changed_) return;
    }
    if (gpsState().boot_stage_ == BootStage::NeedDataset && !storage_started_) {
        data_.boot.set(BootItem::Dataset,BootCheckState::Warning,"NO STORE");
        gpsState().boot_stage_ = BootStage::Complete;
    } else if (gpsState().boot_stage_ == BootStage::NeedDataset) {
        StorageRequest request{};
        request.kind = MessageKind::CheckDataset;
        request.source = TaskId::Application;
        request.request_id = BootDatasetRequest;
        request.sent_at_ms = taskTimeMs();
        if (sendSpeculative(storage_.inbox(), request) == SpeculativeResult::Queued) {
            gpsState().boot_stage_ = BootStage::WaitDataset;
            gpsState().dataset_check_waiting_ = request.request_id;
            data_.boot.set(BootItem::Dataset,BootCheckState::Checking,"OPENING");
            data_.storage.busy = true;
            bootChanged();
        }
    }
    if (gpsState().boot_stage_ == BootStage::Complete && !data_.boot.complete && data_.boot.finish()) {
        if (storage_started_ && data_.settings.dataset && data_.dataset.state == PlaceState::Ready) {
            UiRequest loan{};
            loan.kind = MessageKind::BeginStartupFile;
            SyncReturn reply{};
            if (callTask(TaskId::UI, ui_.inbox(), loan, reply) && reply.status == OperationStatus::Ok) {
                StorageRequest request{};
                request.kind = MessageKind::ReadStartupFile;
                request.payload.startup_file = reply.startup_file;
                data_.boot.file_ready = callTask(TaskId::Storage, storage_.inbox(), request, reply) &&
                                        reply.status == OperationStatus::Ok;
            }
        }
        gpsState().boot_completed_at_ = taskTimeMs();
        bootChanged();
        for (unsigned i = 0; i < BootStatus::Count; ++i)
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[BOOT] ");
                text.append(bootItemName(i));
                text.append(": ");
                text.append(data_.boot.checks[i].detail);
            });
        writeCdcDiagnostic([&](ConsoleText& text) { text.append(data_.boot.hasIssues() ? "[BOOT] Ready with warnings" : "[BOOT] Ready"); });
    }
}

void GpsApplication::processDatasetCheck() {
    if (!gpsState().dataset_check_needed_ || gpsState().dataset_check_waiting_ || screen_ == ScreenId::Boot ||
        data_.storage.card_state!=CardState::Mounted || data_.storage.busy || restart_pending_ ||
        gpsState().dataset_applying_ || gpsState().map_request_.token) return;
    StorageRequest request{}; request.kind = MessageKind::CheckDataset; request.source = TaskId::Application;
    if (++gpsState().place_request_id_ == 0) ++gpsState().place_request_id_;
    request.request_id = gpsState().place_request_id_; request.sent_at_ms = taskTimeMs();
    if (sendSpeculative(storage_.inbox(), request) != SpeculativeResult::Queued) return;
    gpsState().dataset_check_needed_ = false; gpsState().dataset_check_waiting_ = request.request_id;
    data_.storage.busy = true; ++data_.revision; ui_data_dirty_ = true;
}

void GpsApplication::updateLogElapsed() {
    const auto now = taskTimeMs();
    if (data_.recording.now_ms / 1000 != now / 1000 && screen_ == ScreenId::GpsLogger) {
        ++data_.revision; ui_data_dirty_ = true;
    }
    if (gpsState().recorder_.updateElapsed(data_.recording, now)) {
        ++data_.revision; ui_data_dirty_ = true;
    }
}

void GpsApplication::adoptLogSample() {
    const auto now = taskTimeMs();
    auto& recorder = gpsState().recorder_;
    const auto sample = recorder.adopt(data_.recording, data_.gps, data_.storage.log.session_id, now,
                                      LogIntervals[data_.settings.log_interval] * 1000u);
    if (sample == RecordingSession::Sample::Ignored) return;
    // Also runs while another synchronous control call is waiting for its return.
    if (sample == RecordingSession::Sample::Pending && !appendPendingLog()) recorder.retryAt(now + 1000);
    ++data_.revision; ui_data_dirty_ = true;
}

bool GpsApplication::appendPendingLog() {
    auto& recorder = gpsState().recorder_;
    LogSnapshot snapshot;
    const auto error = storage_.tryAppendLog(recorder.pendingRecord(), snapshot);
    if (applyLogSnapshot(data_.storage.log, snapshot)) { ++data_.revision; ui_data_dirty_ = true; }
    data_.storage.log_result = error == LogError::None ? snapshot.error : error;
    if (error != LogError::None) {
        if (!gpsState().dataset_applying_) message(logErrorName(error));
        return false;
    }
    recorder.accepted(data_.recording, taskTimeMs());
    ++data_.revision; ui_data_dirty_ = true;
    return true;
}

bool GpsApplication::logRequest(MessageKind kind, const LogCommand& command) {
    StorageRequest request{};
    request.kind = kind; request.payload.log = command;
    SyncReturn result{};
    if (!callTask(TaskId::Storage, storage_.inbox(), request, result)) {
        notifyError("LOG ERROR"); return false;
    }
    applyStorage(result.storage);
    if (result.status != OperationStatus::Ok) {
        notifyError(logErrorName(result.storage.log_result)); return false;
    }
    return true;
}

bool GpsApplication::queueLogAction(const UiAction& action) {
    if (data_.boot.maintenance || gpsState().dataset_applying_ || restart_pending_) return false;
    auto& recorder = gpsState().recorder_;
    if (recorder.control().id) return action.action_id == recorder.control().id;
    if (screen_ == ScreenId::Boot || !action.confirmed || !gpsControlAllowed(data_, action.log_action)) return false;
    return recorder.queue(action.log_action, action.action_id, data_.recording.state);
}

bool GpsApplication::ensureGpsReception() {
    GpsRequest request{}; request.kind = MessageKind::StartGpsReception;
    SyncReturn result{};
    if (!callTask(TaskId::GPS, gps_.inbox(), request, result) || result.status != OperationStatus::Ok) {
        notifyError("GPS CONTROL FAILED"); return false;
    }
    applyGpsSnapshot(data_.gps, result.gps);
    refreshPlace();
    return true;
}

void GpsApplication::processLog() {
    const auto now = taskTimeMs();
    auto& recorder = gpsState().recorder_;
    if (!recorder.retryDue(now)) return;
    if (data_.recording.pending && !appendPendingLog()) {
        recorder.retryAt(now + 1000);
        return;
    }
    const auto control = recorder.control();
    if (!control.id) return;
    LogCommand command{};
    command.session_id = data_.storage.log.session_id;
    command.sample_seq = data_.storage.log.accepted_seq;
    bool ok = true;
    updateLogElapsed();
    if (control.action == LogAction::Start) {
        ok = ensureGpsReception();
        command.utc_offset_hours = data_.settings.utc_offset_hours;
        command.session_id = (static_cast<uint64_t>(esp_random()) << 32) | esp_random();
        if (!command.session_id) command.session_id = 1;
        // A failed clock read must not become a 1970 filename.
        command.created_utc_ms = UINT64_MAX;
        if (ok) systemClockUtcNow(command.created_utc_ms);
        char filename_time[32];
        if (ok && !formatLocalFilenameTime(command.created_utc_ms, command.utc_offset_hours, filename_time, sizeof(filename_time))) {
            notifyError("TIME INVALID");
            ok = false;
        }
        if (ok) ok = logRequest(MessageKind::OpenLogSession, command);
        if (ok) {
            if (++log_reference_session_ == 0) ++log_reference_session_;
            log_reference_started_ = command.created_utc_ms;
        }
    } else if (control.action != LogAction::Resume && data_.recording.state != RecordingState::Stopped) {
        ok = logRequest(control.action == LogAction::Stop ? MessageKind::CloseLogSession : MessageKind::FlushLog, command);
    }
    recorder.completeControl(data_.recording, ok, data_.gps.sample_seq, taskTimeMs());
    ++data_.revision; ui_data_dirty_ = true;
    finishUiAction(control.id, ok);
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[APP] logger state=");
        text.append(static_cast<unsigned>(data_.recording.state));
        text.append(" accepted=");
        text.append(static_cast<unsigned long>(data_.storage.log.accepted));
        text.append(" saved=");
        text.append(static_cast<unsigned long>(data_.storage.log.saved));
        text.append(" dropped=");
        text.append(static_cast<unsigned long>(data_.recording.dropped));
    });
}

void GpsApplication::saveScreenshot() {
    auto& frame = ui_.frameBuffer();
    if (!frame.screenshot.pending()) return;
    ScreenshotWrite output{frame.data};
    if (data_.storage.card_state == CardState::NoCard)
        output.result = ScreenshotResult::NoCard;
    else if (data_.storage.card_state != CardState::Mounted || !storage_started_)
        output.result = ScreenshotResult::CardUnavailable;
    else if (ui_.cdcExchange().transferActive() || storage_operation_id_ || remoteDatasetActive() || gpsState().dataset_waiting_ ||
             (data_.hasBrowse() && data_.browse().export_job.phase == ExportPhase::Running))
        output.result = ScreenshotResult::Busy;
    else {
        StorageRequest request{};
        request.kind = MessageKind::SaveScreenshot;
        request.payload.screenshot = &output;
        SyncReturn reply{};
        if (!callTask(TaskId::Storage, storage_.inbox(), request, reply)) output.result = ScreenshotResult::Busy;
    }
    frame.screenshot.complete(output.result);
}

void GpsApplication::runOnce() {

    drainNotifications();
    {processDataset();processPlace();}
    if (restart_pending_) {
        data_.restarting = true;
        stopAlarm();
        message("RESTARTING...");
        publishUiContent();
        // The next boot may advertise a different set of USB interfaces.
        // Let the host observe removal before restarting the controller.
        tud_disconnect();
        vTaskDelay(pdMS_TO_TICKS(150));
        ESP.restart();
        return;
    }

    saveScreenshot();
    processAlarm();
    updateLogElapsed();
    processLog();
    serviceCdc(taskTimeMs());
    const bool transferring = ui_.cdcExchange().transferActive();
    if (transferring) {
        requestPlace(); // Keep live alarm checks running without updating the displayed name.
    } else {
        if (ui_changed_) {
            readUiContent();
            return;
        }
        processClockAcquisition();
        advanceBoot();
        processDatasetCheck();
        processReplay();
        processBrowser();
        // Both requests use a single Storage worker. Alternate when both can start.
        if(gpsState().place_started_last_) {
            processMap();
            requestPlace();
        } else {
            requestPlace();
            processMap();
        }
        if (ui_data_dirty_) {
            if (!publishUiContent()) vTaskDelay(pdMS_TO_TICKS(10));
            return;
        }
        if (screen_ == ScreenId::Boot && data_.boot.complete && taskTimeMs() - gpsState().boot_completed_at_ >= data_.boot.holdMs()) {
            if (!setScreen(ScreenId::LivePlace)) vTaskDelay(pdMS_TO_TICKS(10));
            return;
        }
    }
    AppNotification event{};
    TickType_t wait = portMAX_DELAY;
    if (!transferring && screen_ == ScreenId::Boot) {
        if (data_.boot.complete) {
            const auto elapsed = taskTimeMs() - gpsState().boot_completed_at_;
            const auto hold = data_.boot.holdMs();
            wait = elapsed < hold ? pdMS_TO_TICKS(hold - elapsed) : 0;
        } else if (gpsState().boot_stage_ == BootStage::NeedSdDecision || gpsState().boot_stage_ == BootStage::SelectMode || gpsState().boot_stage_ == BootStage::NeedDataset) {
            wait = pdMS_TO_TICKS(50);  // Only retry requests that were not queued.
        }
    } else if (canSearchPlace()) {
        const auto remaining = gpsState().place_flow_.waitMs(viewingLogPoint(screen_)?data_.browse().index+1:data_.gps.sample_seq,
            displayedFix(screen_,data_),data_.dataset.unit_inv_x,data_.dataset.unit_inv_y);
        if (remaining != UINT32_MAX) wait = pdMS_TO_TICKS(remaining ? remaining : 50);
    }
    if(!transferring && (showingMap(screen_,data_) || gpsState().map_request_.token || gpsState().map_session_close_ || (viewingLogPoint(screen_) && data_.browse().playing))) {if(wait==portMAX_DELAY || wait>pdMS_TO_TICKS(20))wait=pdMS_TO_TICKS(20);}
    if (data_.recording.state != RecordingState::Stopped || data_.recording.pending || gpsState().recorder_.control().id) {
        const TickType_t log_wait = pdMS_TO_TICKS(100);
        if (wait == portMAX_DELAY || wait > log_wait) wait = log_wait;
    }
    if(gpsState().alarm_audio_owned_ || (alarmAvailable() && gpsState().alarm_sample_seq_!=data_.gps.sample_seq)) {if(wait==portMAX_DELAY || wait>pdMS_TO_TICKS(20))wait=pdMS_TO_TICKS(20);}
    if(gpsState().dataset_pending_ || gpsState().dataset_ready_ || gpsState().dataset_progress_dirty_) {if(wait==portMAX_DELAY || wait>pdMS_TO_TICKS(20))wait=pdMS_TO_TICKS(20);}
    if(gpsState().dataset_check_needed_ && !gpsState().dataset_check_waiting_ && data_.storage.card_state == CardState::Mounted) { if(wait==portMAX_DELAY || wait>pdMS_TO_TICKS(50)) wait=pdMS_TO_TICKS(50); }
    if(clock_acquire_pending_ &&
       (wait==portMAX_DELAY || wait>pdMS_TO_TICKS(100)))wait=pdMS_TO_TICKS(100);
    if(browse_cancel_ || browse_release_generation_ || (screenResources().hasLogs() && screenResources().logs().need && !browse_waiting_)) { if(wait==portMAX_DELAY || wait>pdMS_TO_TICKS(50)) wait=pdMS_TO_TICKS(50); }
    if (cdc_commands_.receivingFile()) {
        const auto cdc_wait = (cdc_commands_.uploadReady() ||
            (!cdc_commands_.uploadBlocked() && CdcCommandTransport::system().inputPending())) ? 0 :
            pdMS_TO_TICKS(cdc_commands_.fileRxWait(taskTimeMs()));
        if (wait == portMAX_DELAY || wait > cdc_wait) wait = cdc_wait;
    } else if (cdc_commands_.sending()) {
        const auto delay_ms = cdc_commands_.txWait(taskTimeMs(),CdcCommandTransport::txReady());
        auto cdc_wait = delay_ms ? std::max<TickType_t>(1,pdMS_TO_TICKS(delay_ms)) : 0;
        // A refill still due after serviceCdc means the Storage mailbox was occupied.
        if (cdc_wait > 1 && cdc_commands_.canPrepareFileRefill(CdcCommandTransport::system())) cdc_wait = 1;
        if (wait == portMAX_DELAY || wait > cdc_wait) wait = cdc_wait;
    } else if ((cdcFileReleasePending() || CdcCommandTransport::system().inputPending()) &&
               (wait == portMAX_DELAY || wait > pdMS_TO_TICKS(10))) {
        wait = pdMS_TO_TICKS(10);
    }
    // A disconnected frame loan can become releasable on bus reset without a TX event.
    if (!cdc_commands_.sending() && ui_.cdcExchange().frame() == UiCdcExchange::Frame::Borrowed &&
        (wait == portMAX_DELAY || wait > pdMS_TO_TICKS(50))) wait = pdMS_TO_TICKS(50);
    if (notifications_.receive(event, wait)) handleNotification(event);
}

}  // namespace geoputer
