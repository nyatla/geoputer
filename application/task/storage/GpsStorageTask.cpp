#include "ScreenshotFile.h"
#include "../../utils/CdcDiagnostic.h"
#include "../../utils/CdcCommandTransport.h"
#include "GpsStorageTask.h"
#include "../../hardware/CardSpi.h"
#include "../../utils/ElapsedTime.h"
#include "../../utils/SystemClock.h"
#include "../../utils/HeapDiagnostics.h"
#include "DatasetSelection.h"
#include "dataset/DatasetIndex.h"
#include "dataset/DatasetReadMemory.h"
#include <SD.h>
#include "StorageCard.h"
#include "StorageFs.h"
#include "StorageDirectories.h"
#include <esp_heap_caps.h>
#include <cstring>
#include <algorithm>
#include "../../utils/SyncClient.h"
#include "../../hardware/LoraSafety.h"

namespace geoputer {

namespace {
constexpr const char* cacheLookupName(CacheLookup lookup) {
    switch (lookup) {
        case CacheLookup::Hit: return "HIT";
        case CacheLookup::Miss: return "MISS";
        case CacheLookup::Reused: return "REUSED";
        case CacheLookup::Partial: return "PARTIAL";
        case CacheLookup::Error: return "ERROR";
        default: return "NONE";
    }
}

bool allowedBeforeCardActivation(MessageKind kind) {
    switch (kind) {
    case MessageKind::InitializeStorage:
    case MessageKind::ActivateStorage:
    case MessageKind::GetStorageStatus:
    case MessageKind::SaveClockHint:
    case MessageKind::SaveClockTimeZone:
    case MessageKind::ReadCdcDataset:
    case MessageKind::ReadCdcDetail:
    case MessageKind::MutateCdcFile:
    case MessageKind::AbortCdcUpload:
    case MessageKind::ReleaseCdcFile:
        return true;
    default:
        return false;
    }
}
}

LogError GpsStorageTask::tryAppendLog(const LogCommand& command, LogSnapshot& snapshot) {
    if (!card_activated_.load(std::memory_order_acquire)) {
        snapshot = logSnapshot();
        return LogError::Io;
    }
    const auto error = gpsState().log_.writer().append(command, taskTimeMs());
    snapshot = logSnapshot();
    return error;
}

void GpsStorageTask::closeCard() {
    SdAccessScope access(this);
    cdc_reader_.reset();
    closeCdcUpload();
    if(auto* map=work().activeMap())map->release(map->info().request);
    {
        gpsState().screen_resources_.clearMaps();gpsState().place_lookup_.close();
    }
    if (drive_ == 0xFF) return;
    unmountStorageCard(drive_);
    releaseStorageCard(drive_);
    drive_ = 0xFF;
    mounted_ = false;
}

void GpsStorageTask::mountCard() {
    SdAccessScope access(this);
    closeCard();
    state_.card_state = CardState::NoCard;
    state_.card_bytes = state_.total_bytes = state_.free_bytes = 0;
    state_.fat_type = 0;
    drive_ = initStorageCard(12, &spi_, config::SdSpiHz);
    if (drive_ == 0xFF) { state_.sd_error = state_.error = -10; return; }
    {
        gpsState().place_lookup_.setDrive(drive_);
        gpsState().log_.writer().setDrive(drive_);
        work().setDrive(drive_);
    }
    int mount_result=FR_INT_ERR;
    mounted_ = mountStorageCard(drive_, "/sd", config::SdMaxOpenFiles, false,&mount_result);  // Never format on mount failure.
    const auto type = sdcard_type(drive_);
    if (type == CARD_SD || type == CARD_SDHC || type == CARD_MMC) {
        state_.card_bytes = static_cast<uint64_t>(sdcard_num_sectors(drive_)) * 512;
        state_.card_state = CardState::Unsupported;
    }
    if (!mounted_) {
        state_.card_state=mount_result==FR_NO_FILESYSTEM?CardState::Unsupported:CardState::Failed;
        state_.sd_error=state_.error=mount_result;
        return;
    }
    char volume[] = {static_cast<char>('0' + drive_), ':', '\0'};
    FATFS* fs = nullptr;
    DWORD free_clusters = 0;
    const auto result = f_getfree(volume, &free_clusters, &fs);
    if (result != FR_OK || !fs) {
        state_.card_state = CardState::Failed;
        state_.sd_error = state_.error = static_cast<int32_t>(result);
        return;
    }
    state_.fat_type = fs->fs_type == FS_FAT32 ? 32 : fs->fs_type == FS_FAT16 ? 16 : 12;
    state_.total_bytes = static_cast<uint64_t>(fs->n_fatent - 2) * fs->csize * 512;
    state_.free_bytes = static_cast<uint64_t>(free_clusters) * fs->csize * 512;
    state_.card_state = fs->fs_type == FS_FAT32 ? CardState::Mounted : CardState::Unsupported;
    state_.sd_error = state_.error = 0;
    if(state_.card_state==CardState::Mounted) {
        const auto layout=storage_directories::check();
        if(layout==storage_directories::State::Missing)state_.card_state=CardState::NeedsSetup;
        else if(layout==storage_directories::State::Error) {
            state_.card_state=CardState::Failed;
            state_.sd_error=state_.error=-12;
        }
    }
}

bool GpsStorageTask::prepareDirectories() {
    SdAccessScope access(this);
    if(!mounted_ || (state_.card_state!=CardState::NeedsSetup && state_.card_state!=CardState::Mounted))return false;
    if(!storage_directories::create())return false;
    state_.card_state=CardState::Mounted;
    state_.sd_error=state_.error=0;
    return true;
}

bool GpsStorageTask::formatCard() {
    SdAccessScope access(this);
    // Only reached via a confirmed command. No automatic formatting or NVS erasure.
    closeCard();
    drive_ = initStorageCard(12, &spi_, config::SdSpiHz);
    if (drive_ == 0xFF) { state_.sd_error = state_.error = -10; return false; }
    char volume[] = {static_cast<char>('0' + drive_), ':', '\0'};
    uint8_t work[4096];
    // MBR partitioning keeps a freshly formatted card usable by M5Launcher.
    const auto result = f_mkfs(volume, FM_FAT32, 0, work, sizeof(work));
    closeCard();
    if (result != FR_OK) {
        state_.card_state = CardState::Failed;
        state_.total_bytes = state_.free_bytes = 0;
        state_.fat_type = 0;
        state_.sd_error = state_.error = static_cast<int32_t>(result);
        return false;
    }
    mountCard();
    return state_.card_state == CardState::Mounted ||
           (state_.card_state == CardState::NeedsSetup && prepareDirectories());
}

void GpsStorageTask::configureDataset() {

    state_.selected_dataset = gpsState().selected_dataset_.id;
    gpsState().screen_resources_.clearMaps();
    gpsState().place_lookup_.configure(gpsState().selected_dataset_.id.view(),
                            state_.settings.wordbook_language);
}

void GpsStorageTask::releaseDataset(PlaceState reason) {
    if (!releaseUnusableDataset(settings_store_, state_, reason)) return;
    gpsState().selected_dataset_.id = {};
    configureDataset();
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[DATASET RELEASE] reason=");
        text.append(placeStateName(reason));
        text.append(" saved=");
        text.append(!state_.dataset_failure.save_failed);
    });
}

bool GpsStorageTask::loadSettings() {
    state_.settings_state = settings_store_.load(state_.settings,gpsState().selected_dataset_.id);
    state_.clock_hint_valid=settings_store_.loadClockHint(state_.clock_hint);
    setLocalUtcOffsetHours(state_.settings.utc_offset_hours);
    configureDataset();
    if (state_.settings_state != SettingsState::Loaded && state_.settings_state != SettingsState::Defaults) {
        state_.nvs_error = state_.error = -20;
        return false;
    }
    state_.nvs_error = 0;
    return true;
}

bool GpsStorageTask::saveSettings(const Settings& value,const DatasetId* id) {
    // One versioned, checked record; never clear the namespace or the NVS partition.
    const DatasetId& selected=id?*id:gpsState().selected_dataset_.id;
    if (!settings_store_.save(value,selected)) {
        state_.settings_state = SettingsState::Failed;
        state_.nvs_error = state_.error = -21;
        return false;
    }
    const bool selection_changed = state_.settings.dataset != value.dataset ||
        gpsState().selected_dataset_.id!=selected ||
        std::strcmp(state_.settings.wordbook_language, value.wordbook_language);
    state_.settings = value;
    setLocalUtcOffsetHours(value.utc_offset_hours);
    state_.selected_dataset = selected;
    state_.dataset_failure.save_failed = false;
    if (selection_changed) {
        gpsState().place_lookup_.configure(selected.view(),value.wordbook_language);
        gpsState().screen_resources_.clearMaps();
    }
    state_.settings_state = SettingsState::Saved;
    state_.nvs_error = 0;
    return true;
}

void GpsStorageTask::handle(const StorageRequest& request) {
    if (request.source != TaskId::Application || request.request_id == 0) return;
    if(request.kind==MessageKind::ReleaseLogBrowse) {
        if (!card_activated_.load(std::memory_order_acquire)) return;
        browse_release_generation_=std::max(browse_release_generation_,request.payload.log_read.screen_generation);
        return;
    }
    if(request.kind==MessageKind::CancelLogRead) {
        if (!card_activated_.load(std::memory_order_acquire)) return;
        if(has_read_ && work().logs().result().request.kind!=LogReadKind::Delete && request.payload.log_read.token==work().logs().result().request.token) work().logs().cancel();
        return;
    }
    // Speculative reads still produce a completion when the card is inactive;
    // the App must be able to return any UI-owned result buffer it lent us.
    if (request.kind == MessageKind::LoadSettings || request.kind == MessageKind::SearchPlace || request.kind == MessageKind::CheckDataset) {
        // run() dequeues only when the job and reply slots are available.
        // A map loan can still be active; completeJob returns a retry result.
        job_kind_ = request.kind == MessageKind::LoadSettings ? JobKind::LoadSettings :
                    request.kind == MessageKind::SearchPlace ? JobKind::SearchPlace : JobKind::CheckDataset;
        gpsState().place_request_ = request.kind == MessageKind::SearchPlace ? request.payload.place_request : PlaceRequest{};
        job_ = {}; job_request_id_ = request.request_id;
        state_.busy = true;
        return;
    }
    if (request.kind == MessageKind::ContinueCdcFile) {
        auto& completion = replies_.beginCompletion();
        completion.kind = MessageKind::CdcFileChunkReady;
        completion.source = TaskId::Storage;
        completion.request_id = request.request_id;
        completion.payload.cdc_chunk = continueCdcFile(request.payload.cdc_refill);
        return;
    }
    if (!card_activated_.load(std::memory_order_acquire) && !allowedBeforeCardActivation(request.kind)) {
        auto& pending = replies_.beginReturn();
        prepareSyncReturn(pending, TaskId::Storage, request, ++sequence_);
        pending.payload.result.status = OperationStatus::Unavailable;
        pending.payload.result.storage = state_;
        if (request.kind == MessageKind::OpenLogSession || request.kind == MessageKind::FlushLog ||
            request.kind == MessageKind::CloseLogSession)
            pending.payload.result.storage.log_result = LogError::Io;
        return;
    }
    auto& pending_return = replies_.beginReturn();
    prepareSyncReturn(pending_return, TaskId::Storage, request, ++sequence_);
    auto& result = pending_return.payload.result;
    if (request.kind == MessageKind::ReadCdcDataset) {
        result.cdc_file = readCdcDataset(request.payload.cdc_session);
        result.status = OperationStatus::Ok;
        return;
    }
    if (request.kind == MessageKind::ReadCdcDetail) {
        result.cdc_file = readCdcDetail(request.payload.cdc_detail);
        result.status = OperationStatus::Ok;
        return;
    }
    if (request.kind == MessageKind::ReadCdcFile) {
        result.cdc_file = readCdcFile(request.payload.cdc_file);
        result.status = OperationStatus::Ok;
        return;
    }
    if (request.kind == MessageKind::BeginCdcUpload) {
        result.cdc_file = beginCdcUpload(request.payload.cdc_upload);
        result.status = OperationStatus::Ok;
        return;
    }
    if (request.kind == MessageKind::WriteCdcUpload) {
        result.cdc_file = {nullptr,writeCdcUpload(request.payload.cdc_upload_piece)};
        result.status = OperationStatus::Ok;
        return;
    }
    if (request.kind == MessageKind::AbortCdcUpload) {
        auto error = CdcFileError::Cancelled;
        if (CdcCommandTransport::connection() == request.payload.cdc_session)
            error = closeCdcUpload() ? CdcFileError::None : CdcFileError::Io;
        result.cdc_file = {nullptr,error};
        result.status = OperationStatus::Ok;
        return;
    }
    if (request.kind == MessageKind::MutateCdcFile) {
        result.cdc_file = {nullptr,mutateCdcFile(request.payload.cdc_mutation)};
        result.status = OperationStatus::Ok;
        return;
    }
    if (request.kind == MessageKind::ReleaseCdcFile) {
        closeCdcUpload();
        if (cdc_reader_) {
            SdAccessScope access(this);
            cdc_reader_.reset();
        }
        gpsState().screen_resources_.endFile(gpsState().code_images_.map);
        result.status = OperationStatus::Ok;
        return;
    }
    if(request.kind==MessageKind::RequestMap) {
        if(initialized_ && gpsState().code_images_.map.available() && !hasJob() &&
           !replies_.completionPending() && !has_read_ && !work().mapBusy()) {
            const auto& command=request.payload.map;
            gpsState().screen_resources_.selectMap(command.session);
            auto* map=work().forMap();
            if(map && map->start(command,gpsState().screen_resources_.session(command.session))) {
                if(state_.card_state!=CardState::Mounted)map->fail(map::Error::NoCard);
                else if(!state_.settings.dataset)map->fail(map::Error::NoDataset);
                else if(command.dataset_generation!=gpsState().place_lookup_.datasetInfo().generation)map->fail(map::Error::Stale);
                result.status=OperationStatus::Ok;
            }
        }
    } else if(request.kind==MessageKind::ReleaseMap || request.kind==MessageKind::CancelMap) {
        auto* map=work().activeMap();
        if(!map || map->release(request.payload.map)) {
            result.status=OperationStatus::Ok;
            reportMapHeap(request.kind==MessageKind::ReleaseMap?"released-retained":"cancelled",request.payload.map.token,
                gpsState().screen_resources_.retainedMapBytes());
        }
    } else if(request.kind==MessageKind::CloseMapSession) {
        if(!work().mapBusy()) {
            // UI detaches; Storage keeps the fixed raster and its pixel key.
            // A new screen may render it again when the dataset/viewport match.
            result.status=OperationStatus::Ok;reportMapHeap("session-closed",request.payload.map.token);
        }

    } else if (request.kind == MessageKind::DatasetOperation) {
        if (initialized_ && !has_read_ && !hasJob() && !replies_.completionPending() && !work().mapBusy() && !cdc_writer_ && validDatasetMemory(request.payload.dataset)) {
            gpsState().dataset_request_ = request.payload.dataset;
            gpsState().dataset_request_.language[sizeof(gpsState().dataset_request_.language)-1] = 0;
            job_kind_ = JobKind::BrowseDatasets;
            job_ = {}; job_request_id_ = request.request_id;
            state_.busy = true; ++state_.revision; result.status = OperationStatus::Ok;
        } else result.status = OperationStatus::Unavailable;
    } else if (request.kind == MessageKind::InitializeStorage) {
        if (!initialized_) {
            nvs_ready_ = settings_store_.begin();
            state_.settings = defaultSettings();
            configureDataset();
            state_.settings_state = nvs_ready_ ? SettingsState::Defaults : SettingsState::Unavailable;
            state_.nvs_error = nvs_ready_ ? 0 : -20;
            state_.revision = 1;
            initialized_ = true;
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[STORAGE] NVS=");
                text.append(nvs_ready_ ? "ready" : "error");
                text.append(" SD=pending clock");
            });
        }
        result.status = OperationStatus::Ok;  // Clock setup needs NVS only.
    } else if (request.kind == MessageKind::ActivateStorage) {
        uint64_t utc = 0;
        const bool clock_ready = systemClockUtcNow(utc);
        if (initialized_ && clock_ready && !card_activated_.load(std::memory_order_relaxed)) {
            initializeCardHardware();
            mountCard();
            card_activated_.store(true, std::memory_order_release);
            ++state_.revision;
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[STORAGE] SD=");
                text.append(cardStateName(state_.card_state));
                text.append(" spi_hz=");
                text.append(static_cast<unsigned long>(config::SdSpiHz));
                text.append(" spi_actual_hz=");
                text.append(static_cast<unsigned long>(spiClockDivToFrequency(spi_.getClockDivider())));
            });
        }
        result.status = initialized_ && clock_ready ? OperationStatus::Ok : OperationStatus::Unavailable;
    } else if (request.kind == MessageKind::SaveScreenshot) {
        if (auto* capture = request.payload.screenshot) {
            if (state_.card_state == CardState::NoCard) capture->result = ScreenshotResult::NoCard;
            else if (state_.card_state != CardState::Mounted) capture->result = ScreenshotResult::CardUnavailable;
            else {
                const SdAccessScope access(this);
                capture->result = saveScreenshotFile(drive_, capture->pixels);
            }
            result.status = OperationStatus::Ok;
        }
    } else if (request.kind == MessageKind::ReadStartupFile) {
        const auto name = gpsState().place_lookup_.mapFilename();
        if (auto* file = request.payload.startup_file; file && !name.empty()) {
            std::snprintf(file->map, sizeof(file->map), "%.*s", static_cast<int>(name.size()), name.data());
            const auto language = gpsState().place_lookup_.selectedLanguage();
            std::snprintf(file->language, sizeof(file->language), "%.*s",
                          static_cast<int>(language.size()), language.data());
            result.status = OperationStatus::Ok;
        } else result.status = OperationStatus::Unavailable;
    } else if (request.kind == MessageKind::GetStorageStatus) {
        result.status = initialized_ ? OperationStatus::Ok : OperationStatus::Unavailable;
    } else if (request.kind == MessageKind::SaveClockHint) {
        const auto& hint=request.payload.clock_hint;
        if (initialized_ && nvs_ready_ && settings_store_.saveClockHint(hint)) {
            state_.clock_hint=hint;state_.clock_hint_valid=true;++state_.revision;
            result.status=OperationStatus::Ok;
        } else result.status=OperationStatus::Unavailable;
    } else if (request.kind == MessageKind::SaveClockTimeZone) {
        Settings candidate=state_.settings;
        candidate.utc_offset_hours=request.payload.clock_offset_hours;
        if (initialized_ && nvs_ready_ && !hasJob() && !has_read_ &&
            !replies_.completionPending() && !work().mapBusy() &&
            validSettings(candidate) && saveSettings(candidate)) {
            ++state_.revision;
            result.status=OperationStatus::Ok;
        } else result.status=OperationStatus::Unavailable;
    } else if(request.kind==MessageKind::ListLogs || request.kind==MessageKind::ReadLogSummary || request.kind==MessageKind::ReadLogRecords || request.kind==MessageKind::DeleteLog || request.kind==MessageKind::ReadLogStatistics) {
        if(initialized_ && !has_read_ && !hasJob() && !replies_.completionPending() &&
           !work().mapBusy() && !cdc_reader_ && !cdc_writer_) {
            auto read=request.payload.log_read;
            read.kind=request.kind==MessageKind::ReadLogStatistics?LogReadKind::Statistics:request.kind==MessageKind::ListLogs?LogReadKind::List:request.kind==MessageKind::ReadLogSummary?LogReadKind::Summary:request.kind==MessageKind::DeleteLog?LogReadKind::Delete:LogReadKind::Records;
            auto* logs=work().forLogs();
            if(logs && logs->begin(read)) {
                has_read_=true; read_prepared_=false; read_request_id_=request.request_id;statistics_progress_at_=taskTimeMs();
                const auto log=logSnapshot(); read_barrier_session_=log.session_id; read_barrier_=log.accepted;
                state_.busy=true; ++state_.revision; result.status=OperationStatus::Ok;
            }
        } else result.status=OperationStatus::Unavailable;
    } else if(request.kind==MessageKind::StartLogExport) {
        const auto& command=request.payload.export_request;
        if(initialized_ && state_.card_state==CardState::Mounted && !has_read_ && !hasJob() &&
           !replies_.completionPending() && !work().mapBusy() && !gpsState().log_.writer().hasRetainedSession() &&
           validLogName(command.name) && validExportFormat(command.format)) {
            auto* exporter=gpsState().screen_resources_.beginExport(gpsState().code_images_.map,drive_);
            if(exporter && exporter->begin(command.name,command.format)) {
                job_kind_=JobKind::Export;job_request_id_=request.request_id;
                statistics_progress_at_=taskTimeMs();state_.busy=true;++state_.revision;
                result.status=OperationStatus::Ok;
            } else if(exporter)gpsState().screen_resources_.endExport(gpsState().code_images_.map);
        }
    } else if (initialized_ && (request.kind == MessageKind::OpenLogSession || request.kind == MessageKind::FlushLog || request.kind == MessageKind::CloseLogSession)) {
        const auto& command = request.payload.log;
        LogError error = LogError::Invalid;
        if (state_.card_state != CardState::Mounted) error = LogError::Io;
        else if (request.kind == MessageKind::OpenLogSession) {
            error = gpsState().log_.writer().open(command.session_id, command.created_utc_ms, command.utc_offset_hours);
        } else error = gpsState().log_.writer().requestFlush(command.session_id, command.sample_seq,
                                                request.kind == MessageKind::CloseLogSession);
        state_.log = logSnapshot();
        state_.log_result = error;
        ++state_.revision;
        result.status = error == LogError::None ? OperationStatus::Ok : OperationStatus::Unavailable;
    } else if (initialized_ && !hasJob() && !replies_.completionPending() && !work().mapBusy() && (request.kind == MessageKind::SaveSettings || request.kind == MessageKind::OperateStorage)) {
        const auto command = request.payload.storage_command;
        const bool saving = request.kind == MessageKind::SaveSettings &&
                            command.operation == StorageOperation::SaveSettings && validSettings(command.settings);
        const bool sd_operation = request.kind == MessageKind::OperateStorage &&
                                  (command.operation == StorageOperation::Remount || command.operation == StorageOperation::Unmount ||
                                   ((command.operation == StorageOperation::Format || command.operation == StorageOperation::PrepareDirectories ||
                                     command.operation == StorageOperation::PrepareRestart) && command.confirmed));
        if ((saving && nvs_ready_) || (sd_operation && !has_read_ && !cdc_writer_ && !gpsState().log_.writer().hasRetainedSession())) {
            job_ = command; job_request_id_ = request.request_id;
            job_kind_ = JobKind::Operation;
            state_.busy = true; state_.operation = command.operation;
            if (saving) state_.settings_state = SettingsState::Saving;
            ++state_.revision;
            result.status = OperationStatus::Ok;
        } else if (saving) result.status = OperationStatus::Unavailable;
    }
    state_.log = logSnapshot();
    result.storage = state_;
}

void GpsStorageTask::sendReturn() {
    replies_.sendReturn(results_);
}

void GpsStorageTask::completeDatasetJob() {
    auto& view=*datasetResultMemory(gpsState().dataset_request_);
    view={};view.purpose=gpsState().dataset_request_.purpose;view.id=gpsState().dataset_request_.id;
    const bool listing=datasetListing(gpsState().dataset_request_.action);
    const bool maintenance=gpsState().dataset_request_.action==DatasetAction::RebuildIndex || gpsState().dataset_request_.action==DatasetAction::VerifyIndex;
    const bool clearing = gpsState().dataset_request_.action == DatasetAction::Clear;
    const auto action=gpsState().dataset_request_.action;
    const bool measuring=action==DatasetAction::MeasureRegions;
    const bool applying=datasetExclusive(action);
    gpsState().index_started_at_=taskTimeMs();gpsState().index_progress_={};gpsState().index_progress_.token=gpsState().dataset_request_.token;
    gpsState().index_progress_.verifying=gpsState().dataset_request_.action==DatasetAction::VerifyIndex;
    const auto log = logSnapshot();
    const bool recording_apply = action == DatasetAction::Apply && log.open && !log.closing;
    if (applying && !recording_apply && (log.open || log.closing || log.buffered)) view.error = DatasetError::NotStopped;
    else if (clearing) {
        clearDatasetSelection(view);
    } else if (maintenance && !gpsState().dataset_request_.id) view.error = DatasetError::Unselected;
    else if(listing && gpsState().dataset_request_.purpose==DatasetPurpose::Select && (!mounted_ || state_.card_state!=CardState::Mounted)) view.count=1;
    else if (!mounted_ || state_.card_state != CardState::Mounted) view.error = DatasetError::Missing;
    else if(maintenance) {
        maintainDatasetIndex(view);
    } else if(measuring) {
        measureDatasetRegions(view);
    } else {
        if(listing)DatasetCatalog(config::DatasetRoot,this,drive_,&work().files()).readInto(gpsState().dataset_request_,state_.settings.language,view);
        else {
            StorageIndexLease workspace(gpsState().code_images_.map,gpsState().screen_resources_);
            if(!workspace){view.detail=true;view.error=DatasetError::Busy;}
            else {
                if (recording_apply) {
                    flushLog(true, false);
                    workspace.work()->setIoCheckpoint(indexIoCheckpoint, this);
                }
                DatasetRequest lookup=gpsState().dataset_request_;
                if(lookup.id==gpsState().selected_dataset_.id && !lookup.language[0])
                    std::memcpy(lookup.language,state_.settings.wordbook_language,sizeof(lookup.language));
                DatasetCatalog(config::DatasetRoot,this,drive_,&work().files(),workspace.work()).readInto(lookup,state_.settings.language,view);
            }
        }
    }
    if (action==DatasetAction::Apply && view.error == DatasetError::None) {
        applyDatasetSelection(view);
    }
    if(applying) {
        gpsState().index_progress_.phase=view.error==DatasetError::None?IndexPhase::Complete:IndexPhase::Failed;
        gpsState().index_progress_.percent=view.error==DatasetError::None?100:gpsState().index_progress_.percent;
        gpsState().index_progress_.elapsed_ms=taskTimeMs()-gpsState().index_started_at_;view.progress=gpsState().index_progress_;
        gpsState().index_progress_dirty_=false;
    }
    view.applying = applying; view.revision = gpsState().dataset_request_.token;
    state_.busy = has_read_; ++state_.revision;
    auto& completion = replies_.beginCompletion(); completion.kind = view.error == DatasetError::None ? MessageKind::ReadCompleted : MessageKind::ReadFailed;
    completion.source = TaskId::Storage; completion.request_id = job_request_id_;
    completion.sequence = ++sequence_; completion.sent_at_ms = taskTimeMs();
    auto& result = completion.payload.storage_completion;
    result.request_id = job_request_id_; result.snapshot = state_;
    result.read_kind = StorageReadKind::DatasetBrowser; result.dataset={gpsState().dataset_request_,view.error};
     job_kind_ = JobKind::None;
    return;
}

void GpsStorageTask::measureDatasetRegions(DatasetView& view) {
    const auto directory=DatasetCatalog{}.directory(view.id.view());
    DatasetMetadata metadata;
    readDatasetMetadataInto(directory.view(),state_.settings.language,"",metadata,this,{}, {drive_,work().files().tryAvailable()});
    view.error=metadata.error;
    if(view.error!=DatasetError::None)return;
    StorageIndexLease workspace(gpsState().code_images_.map,gpsState().screen_resources_);
    if(!workspace){view.error=DatasetError::Busy;return;}
    try {
        DatasetIndex index(drive_,this,indexProgress,this,&work().files(),workspace.work());
        view.info.regions.count=index.measureRegions(TemporaryPath({directory.view(),"/",metadata.map}).view());
        view.info.regions.measured=true;
    } catch(const MapChunkLimitExceeded&) {
        view.error=DatasetError::TooManyChunks;
    } catch(const std::bad_alloc&) {
        view.error=DatasetError::NoMemory;
    } catch(const std::exception&) {
        view.error=DatasetError::Data;
    }
}

void GpsStorageTask::clearDatasetSelection(DatasetView& view) {
    Settings candidate = gpsState().dataset_request_.reset_settings ? defaultSettings() : state_.settings;
    candidate.dataset = 0;
    std::memset(candidate.wordbook_language, 0, sizeof(candidate.wordbook_language));
    const DatasetId none{};
    if (!saveSettings(candidate,&none)) view.error = DatasetError::SaveFailed;
}

void GpsStorageTask::maintainDatasetIndex(DatasetView& view) {
    StorageIndexLease workspace(gpsState().code_images_.map,gpsState().screen_resources_);
    if(!workspace){view.error=DatasetError::Busy;return;}
    const bool active=gpsState().dataset_request_.id==gpsState().selected_dataset_.id;
    if(active)gpsState().place_lookup_.close();
    const auto directory=DatasetCatalog{}.directory(gpsState().dataset_request_.id.view());
    DatasetMetadata metadata;
    readDatasetMetadataInto(directory.view(),state_.settings.language,"",metadata,this,{}, {drive_,work().files().tryAvailable()});
    view.error=metadata.error;
    if(view.error==DatasetError::None) {
        DatasetIndex index(drive_,this,indexProgress,this,&work().files(),workspace.work());
        view.error=gpsState().dataset_request_.action==DatasetAction::RebuildIndex?
            index.rebuild(directory.view(),metadata):
            index.verifyAgainstDataset(directory.view(),metadata);
    }
    if(active && view.error!=DatasetError::None)releaseDataset(datasetErrorState(view.error));
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[DATASET CACHE] action=");
        text.append(gpsState().dataset_request_.action==DatasetAction::RebuildIndex?"REBUILD":"VERIFY");
        text.append(" target=");
        text.append(gpsState().dataset_request_.id.c_str());
        text.append(" result=");
        text.append(static_cast<unsigned>(view.error));
        text.append(" elapsed_ms=");
        text.append(static_cast<unsigned long>(taskTimeMs()-gpsState().index_started_at_));
    });
}

void GpsStorageTask::applyDatasetSelection(DatasetView& view) {
    Settings candidate = gpsState().dataset_request_.reset_settings ? defaultSettings() : state_.settings;
    candidate.dataset = 1;
    std::snprintf(candidate.wordbook_language, sizeof(candidate.wordbook_language), "%s", view.info.language);
    const DatasetCatalog catalog(config::DatasetRoot,this,drive_);
    const auto directory = catalog.directory(gpsState().dataset_request_.id.view());
    DatasetMetadata metadata;
    readDatasetMetadataInto(directory.view(),candidate.language,candidate.wordbook_language,metadata,this,
                            {}, {drive_,work().files().tryAvailable()});
    if (metadata.error != DatasetError::None) view.error = metadata.error;
    else {
        StorageIndexLease workspace(gpsState().code_images_.map,gpsState().screen_resources_);
        if(!workspace){view.error=DatasetError::Busy;return;}
        if (logSnapshot().open) workspace.work()->setIoCheckpoint(indexIoCheckpoint, this);
        struct ApplyContext { GpsStorageTask* task; const Settings* settings; const DatasetId* id; } context{this, &candidate,&gpsState().dataset_request_.id};
        const auto index_started = taskTimeMs();
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[DATASET INDEX] generating ");
            text.append(gpsState().dataset_request_.id.c_str());
            text.append(" lang=");
            text.append(candidate.wordbook_language);
        });
        view.error = DatasetIndex(drive_, this,indexProgress,this,&work().files(),workspace.work()).apply(directory.view(), metadata, [](void* pointer) {
            const auto& apply = *static_cast<ApplyContext*>(pointer);
            return apply.task->saveSettings(*apply.settings,apply.id);
        }, &context);
        if(view.error==DatasetError::None)catalog.readIndexInfo(directory.view(),view.info);
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[DATASET INDEX] result=");
            text.append(static_cast<unsigned>(view.error));
            text.append(" elapsed_ms=");
            text.append(static_cast<unsigned long>(taskTimeMs() - index_started));
        });
    }
}

void GpsStorageTask::completeJob() {
    switch (job_kind_) {
        case JobKind::None: return;
        case JobKind::Export: stepExport(); return;
        case JobKind::BrowseDatasets: completeDatasetJob(); return;
        case JobKind::SearchPlace:
        case JobKind::ReadPlaceName: completePlaceJob(StorageReadKind::Place); return;
        case JobKind::CheckDataset: completePlaceJob(StorageReadKind::Dataset); return;
        case JobKind::LoadSettings: {
            state_.error = 0;
            PlaceCompletion place{};
            const bool waiting = work().mapBusy();
            const bool ok = !waiting && initialized_ && loadSettings();
            place.state = waiting ? PlaceState::Waiting : ok ? PlaceState::Ready : PlaceState::DataError;
            publishJobCompletion(StorageReadKind::Settings,ok,&place);
            return;
        }
        case JobKind::Operation: break;
    }
    state_.error = 0;
    bool ok = false;
    switch (job_.operation) {
        case StorageOperation::SaveSettings: ok = saveSettings(job_.settings); break;
        case StorageOperation::Remount: mountCard(); ok = state_.card_state == CardState::Mounted; break;
        case StorageOperation::Unmount: case StorageOperation::PrepareRestart:
            closeCard(); state_.card_state = CardState::Unmounted;
            state_.card_bytes = state_.total_bytes = state_.free_bytes = 0; state_.fat_type = 0;
            state_.sd_error = 0;
            ok = true; break;
        case StorageOperation::Format: ok = formatCard(); break;
        case StorageOperation::PrepareDirectories: ok = prepareDirectories(); break;
        default: break;
    }
    publishJobCompletion(StorageReadKind::None,ok);
}

void GpsStorageTask::completePlaceJob(StorageReadKind kind) {
    auto& storage = gpsState();
    const auto& request = storage.place_request_;
    auto& lookup = storage.place_lookup_;
    const bool search = kind == StorageReadKind::Place;
    auto* output = search && validPlaceMemory(request) ? placeResultMemory(request) : nullptr;
    PlaceCompletion place{request,PlaceState::Waiting,0,lookup.datasetInfo()};
    DatasetPreparation prepared;
    const char* detail = prepared.detail;
    const PlaceReadTiming* timing = nullptr;
    state_.error = 0;
    if (!work().mapBusy()) {
        if (search && job_kind_ != JobKind::ReadPlaceName && storage.screen_resources_.retainedMapBytes())
            reportMapHeap("place-begin-retained",job_request_id_,storage.screen_resources_.retainedMapBytes());
        if (!card_activated_.load(std::memory_order_acquire) ||
            (state_.settings.dataset && (!mounted_ || state_.card_state != CardState::Mounted))) {
            place.state = place.dataset.state = PlaceState::NoCard;
        } else if (output) {
            if (!readPlace(*output)) return;
            place = placeCompletion(*output);
            detail = output->detail;
            timing = &lookup.readTiming();
        } else if (search) {
            place.state = PlaceState::DataError;
        } else {
            StorageIndexLease workspace(storage.code_images_.map,storage.screen_resources_);
            if (workspace) {
                configureDataset();
                lookup.prepareInto(prepared,workspace.work()->available());
                place.dataset = prepared.dataset;
                place.state = prepared.dataset.state;
            }
        }

        if (place.state != PlaceState::NoCard && datasetUnavailable(place.state)) {
            releaseDataset(place.state);
            place.dataset = lookup.datasetInfo();
        }
        if (search && storage.screen_resources_.retainedMapBytes())
            reportMapHeap("place-done-retained",job_request_id_,storage.screen_resources_.retainedMapBytes());
        if (!search && place.state == PlaceState::Ready && !state_.settings.wordbook_language[0])
            std::snprintf(state_.settings.wordbook_language,sizeof(state_.settings.wordbook_language),"%s",
                          lookup.selectedLanguage().data());
    }
    if (output) {
        output->request = place.request;
        output->state = place.state;
        output->dataset = place.dataset;
    }

    const bool ok = place.state == PlaceState::Unselected || place.state == PlaceState::Ready || place.state == PlaceState::NotFound;
    publishJobCompletion(kind,ok,&place);
    reportPlaceJob(place,detail,timing);
}

bool GpsStorageTask::readPlace(PlaceResult& result) {
    auto& storage = gpsState();
    const auto& request = storage.place_request_;
    auto& lookup = storage.place_lookup_;
    auto& bytes = placeReaderMemory(request);
    BorrowedReadBuffer work(bytes.data(),bytes.size());
    if (job_kind_ != JobKind::ReadPlaceName) {
        if (!lookup.searchRegionInto(request,result,&work)) return true;
        if (request.alarm_sample) {
            // The result stays in the loan while the region notification is delivered.
            auto& event = replies_.beginCompletion();
            event.kind = MessageKind::AlarmRegionReady;
            event.source = TaskId::Storage;
            event.request_id = job_request_id_;
            event.sequence = ++sequence_;
            event.sent_at_ms = taskTimeMs();
            new (&event.payload.alarm_region) alarm::Observation(result.alarm);
            notify();
            if (replies_.completionPending()) {
                job_kind_ = JobKind::ReadPlaceName;
                return false;
            }
        }
    }
    lookup.finishNameInto(result,&work,placeWordBookMemory(request));
    return true;
}

void GpsStorageTask::publishJobCompletion(StorageReadKind kind,bool ok,const PlaceCompletion* place) {
    const bool read_job = kind != StorageReadKind::None;
    state_.busy = has_read_;
    state_.operation = job_.operation;
    state_.operation_ok = ok;
    ++state_.revision;
    auto& completion = replies_.beginCompletion();
    completion.kind = !ok ? (read_job ? MessageKind::ReadFailed : MessageKind::StorageError) :
                       read_job ? MessageKind::ReadCompleted :
                       job_.operation == StorageOperation::SaveSettings ? MessageKind::SettingsWritten :
                       MessageKind::StorageOperationCompleted;
    completion.source = TaskId::Storage;
    completion.sequence = ++sequence_;
    completion.sent_at_ms = taskTimeMs();
    completion.request_id = job_request_id_;
    auto& result = completion.payload.storage_completion;
    result = {};
    result.request_id = job_request_id_;
    result.operation_id = job_.operation_id;
    state_.log = logSnapshot();
    result.snapshot = state_;
    result.read_kind = kind;
    // Readers/bindings have ended. Completion publishes ownership and metadata;
    // the text remains exclusively in the UI loan until App commits or discards.
    if (place) result.place = *place;

    job_kind_ = JobKind::None;
    if (kind == StorageReadKind::None || kind == StorageReadKind::Settings) {
        if constexpr (config::DetailedDiagnostics) {
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[STORAGE] op=");
                text.append(static_cast<unsigned>(state_.operation));
                text.append(" ok=");
                text.append(ok);
                text.append(" NVS=");
                text.append(static_cast<unsigned>(state_.settings_state));
                text.append(" SD=");
                text.append(cardStateName(state_.card_state));
                text.append(" error=");
                text.append(static_cast<long>(state_.error));
                text.append(" stack_free=");
                text.append(static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
            });
        } else if (!read_job && !ok) {
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[STORAGE] ERROR op=");
                text.append(static_cast<unsigned>(state_.operation));
                text.append(" code=");
                text.append(static_cast<long>(state_.error));
            });
        }
    }
}

void GpsStorageTask::reportPlaceJob(const PlaceCompletion& place,const char* detail,const PlaceReadTiming* timing) {
    if constexpr (config::DetailedDiagnostics) {
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[DATASET] chunks=");
            text.append(static_cast<unsigned long long>(place.dataset.chunks));
            text.append(" max=");
            text.append(static_cast<unsigned long>(place.dataset.limit));
            text.append(" state=");
            text.append(placeStateName(place.state));
        });
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[GIS] ");
            text.append(placeStateName(place.state));
            text.append(" code=");
            text.append(static_cast<long long>(place.region_code));
            text.append(" detail=");
            text.append(detail);
            text.append(" stack_free=");
            text.append(static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
            text.append(" heap=");
            text.append(ESP.getFreeHeap());
            text.append(" min_heap=");
            text.append(ESP.getMinFreeHeap());
            text.append(" largest=");
            text.append(static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
        });
        if (!timing) return;
        const auto& time = *timing;
        const auto cache = gpsState().place_lookup_.cacheStats();
        const auto wordbook = gpsState().place_lookup_.wordBookCacheStats();
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[CACHE] ");
            text.append(cacheLookupName(time.map_cache));
            text.append(" bytes=");
            text.append(static_cast<unsigned>(cache.bytes));
            text.append(" hit=");
            text.append(static_cast<unsigned long>(cache.hits));
            text.append(" miss=");
            text.append(static_cast<unsigned long>(cache.misses));
            text.append(" fill=");
            text.append(static_cast<unsigned long>(cache.fills));
            text.append(" valid=");
            text.append(cache.valid);
            text.append(" rect=");
            text.append(cache.bounds.x);
            text.append(",");
            text.append(cache.bounds.y);
            text.append(",");
            text.append(CachedMapReader::Side);
            text.append(",");
            text.append(CachedMapReader::Side);
            text.append(" elapsed_us=");
            text.append(static_cast<unsigned long long>(time.map_us));
        });
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[WORDBOOK] ");
            text.append(cacheLookupName(time.wordbook_cache));
            text.append(" entries=");
            text.append(static_cast<unsigned>(wordbook.entries));
            text.append(" bytes=");
            text.append(static_cast<unsigned>(wordbook.bytes));
            text.append("/");
            text.append(static_cast<unsigned>(WordBookCache<config::GpsWordBookCacheBytes>::DataCapacity));
            text.append(" hit=");
            text.append(static_cast<unsigned long>(wordbook.hits));
            text.append(" miss=");
            text.append(static_cast<unsigned long>(wordbook.misses));
        });
        if (mounted_ && state_.card_state == CardState::Mounted) {
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[READ-TIME] total_us=");
                text.append(static_cast<unsigned long long>(time.total_us));
                text.append(" open_us=");
                text.append(static_cast<unsigned long long>(time.open_us));
                text.append(" map_us=");
                text.append(static_cast<unsigned long long>(time.map_us));
                text.append(" rect_us=");
                text.append(static_cast<unsigned long long>(time.rect_us));
                text.append(" wordbook_us=");
                text.append(static_cast<unsigned long long>(time.wordbook_us));
            });
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[READ-IO] map_us=");
                text.append(static_cast<unsigned long long>(time.map_io.elapsed_us));
                text.append(" map_bytes=");
                text.append(static_cast<unsigned long long>(time.map_io.bytes));
                text.append(" map_reads=");
                text.append(static_cast<unsigned long>(time.map_io.reads));
                text.append(" map_seeks=");
                text.append(static_cast<unsigned long>(time.map_io.seeks));
                text.append(" map_opens=");
                text.append(static_cast<unsigned long>(time.map_io.opens));
                text.append(" map_closes=");
                text.append(static_cast<unsigned long>(time.map_io.closes));
                text.append(" book_us=");
                text.append(static_cast<unsigned long long>(time.wordbook_io.elapsed_us));
                text.append(" book_bytes=");
                text.append(static_cast<unsigned long long>(time.wordbook_io.bytes));
                text.append(" book_reads=");
                text.append(static_cast<unsigned long>(time.wordbook_io.reads));
                text.append(" book_seeks=");
                text.append(static_cast<unsigned long>(time.wordbook_io.seeks));
                text.append(" book_opens=");
                text.append(static_cast<unsigned long>(time.wordbook_io.opens));
                text.append(" book_closes=");
                text.append(static_cast<unsigned long>(time.wordbook_io.closes));
            });
            auto print_io_time = [](const char* name, const FileIoTiming& io) {
                writeCdcDiagnostic([&](ConsoleText& text) {
                    text.append("[");
                    text.append(name);
                    text.append("-IO-TIME] read_us=");
                    text.append(static_cast<unsigned long long>(io.read_us));
                    text.append(" seek_us=");
                    text.append(static_cast<unsigned long long>(io.seek_us));
                    text.append(" open_us=");
                    text.append(static_cast<unsigned long long>(io.open_us));
                    text.append(" close_us=");
                    text.append(static_cast<unsigned long long>(io.close_us));
                    text.append(" stat_us=");
                    text.append(static_cast<unsigned long long>(io.stat_us));
                });
            };
            print_io_time("MAP", time.map_io);
            print_io_time("BOOK", time.wordbook_io);
            print_io_time("INDEX", time.index_io);
            writeCdcDiagnostic([&](ConsoleText& text) {
                text.append("[INDEX-IO] bytes=");
                text.append(static_cast<unsigned long long>(time.index_io.bytes));
                text.append(" reads=");
                text.append(static_cast<unsigned long>(time.index_io.reads));
                text.append(" seeks=");
                text.append(static_cast<unsigned long>(time.index_io.seeks));
                text.append(" opens=");
                text.append(static_cast<unsigned long>(time.index_io.opens));
                text.append(" closes=");
                text.append(static_cast<unsigned long>(time.index_io.closes));
            });
        }
    } else if (datasetUnavailable(place.state)) {
        writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[GIS] ERROR ");
            text.append(placeStateName(place.state));
            text.append(": ");
            text.append(detail);
        });
    }
}

void GpsStorageTask::stepExport() {
    auto& exporter=gpsState().code_images_.map.exporter();
    {
        SdAccessScope access(this);
        exporter.step();
    }
    const auto progress=exporter.snapshot();
    const auto now=taskTimeMs();
    if(exporter.running()) {
        if(now-statistics_progress_at_>=config::ExportProgressIntervalMs) {
            AppNotification event{};event.kind=MessageKind::LogExportProgress;
            event.source=TaskId::Storage;event.request_id=job_request_id_;
            event.payload.export_job=progress;
            if(sendSpeculative(notifications_,event)==SpeculativeResult::Queued)statistics_progress_at_=now;
        }
        return;
    }
    if(!gpsState().screen_resources_.endExport(gpsState().code_images_.map))return;
    state_.busy=false;++state_.revision;
    auto& completion=replies_.beginCompletion();
    completion.kind=MessageKind::LogExportCompleted;
    completion.source=TaskId::Storage;completion.request_id=job_request_id_;
    completion.sequence=++sequence_;completion.sent_at_ms=now;
    auto& result=completion.payload.storage_completion;
    result={};result.request_id=job_request_id_;result.snapshot=state_;
    result.read_kind=StorageReadKind::Export;result.export_job=progress;
    job_kind_=JobKind::None;
}

void GpsStorageTask::notify() {
    replies_.notifyCompletion(notifications_);
}

void GpsStorageTask::sdBegin() {
    beginSdAccess(true);
}
void GpsStorageTask::beginSdAccess(bool publish) {
    if (sd_depth_++) return;
    ++state_.sd.access_id;
    if (!++state_.sd.revision) ++state_.sd.revision;
    state_.sd.active = true; sd_dirty_ = true;
    if (publish) notifyActivity();
}
void GpsStorageTask::sdEnd() {
    if (!sd_depth_ || --sd_depth_) return;
    if (!++state_.sd.revision) ++state_.sd.revision;
    state_.sd.active = false; sd_dirty_ = true;
    notifyActivity();
}
void GpsStorageTask::cacheState(RgCacheState cache, bool new_dataset) {
    if (!new_dataset && cache == state_.rg.state) return;
    if (new_dataset) ++state_.rg.dataset_generation;
    state_.rg.state = cache;
    if (!++state_.rg.revision) ++state_.rg.revision;
    rg_dirty_ = true;
    notifyActivity();
}
void GpsStorageTask::indexProgress(void* pointer,const IndexProgress& progress) {
    auto& self=*static_cast<GpsStorageTask*>(pointer);self.gpsState().index_progress_=progress;
    self.gpsState().index_progress_.token=self.gpsState().dataset_request_.token;
    self.gpsState().index_progress_.elapsed_ms=taskTimeMs()-self.gpsState().index_started_at_;
    self.gpsState().index_progress_dirty_=true;self.notifyActivity();
}
void GpsStorageTask::notifyActivity() {
    if(gpsState().index_progress_dirty_ && taskTimeMs()-gpsState().index_progress_at_>=200) {
        AppNotification progress{};progress.kind=MessageKind::DatasetProgress;progress.source=TaskId::Storage;
        progress.payload.index_progress=gpsState().index_progress_;
        if(sendSpeculative(notifications_,progress)==SpeculativeResult::Queued) {gpsState().index_progress_dirty_=false;gpsState().index_progress_at_=taskTimeMs();}
    }
    AppNotification event{};
    event.source = TaskId::Storage; event.sent_at_ms = taskTimeMs();
    if (rg_dirty_) {
        event.kind = MessageKind::RgCacheStateChanged;
        event.payload.rg = state_.rg;
        if (sendSpeculative(notifications_, event) == SpeculativeResult::Queued) rg_dirty_ = false;
    }
    if (sd_dirty_) {
        event.kind = MessageKind::SdAccessChanged;
        event.payload.sd = state_.sd;
        if (sendSpeculative(notifications_, event) == SpeculativeResult::Queued) sd_dirty_ = false;
    }
}
void GpsStorageTask::indexIoCheckpoint(void* context) {
    static_cast<GpsStorageTask*>(context)->flushLog(false, false);
}

void GpsStorageTask::flushLog(bool force,bool publish) {
    if (!card_activated_.load(std::memory_order_acquire)) return;
    const auto log = logSnapshot();
    if (!publish && !force) {
        // Leave half the ring available while Storage is in a synchronous index job.
        force = log.buffered >= LogBufferCount / 2;
        if (!force && log.error == LogError::None) return;
    }
    const auto now = taskTimeMs();
    const auto result = gpsState().log_.flush(log, now, FlushIntervals[state_.settings.flush_interval] * 1000u, force);
    if (result == StorageLogSession::FlushResult::Idle) return;
    const bool ok = result == StorageLogSession::FlushResult::Saved;
    state_.log = logSnapshot();
    state_.log_result = ok ? LogError::None : state_.log.error;
    ++state_.revision;
    // The dataset completion carries this same Storage snapshot to App.
    if (!publish) return;
    auto& completion = replies_.beginCompletion();
    completion.kind = ok ? MessageKind::LogWritten : MessageKind::StorageError;
    completion.source = TaskId::Storage;
    completion.sent_at_ms = now;
    completion.payload.storage_completion.snapshot = state_;
    completion.payload.storage_completion.read_kind = StorageReadKind::Log;

    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[LOG] saved=");
        text.append(static_cast<unsigned long>(state_.log.saved));
        text.append(" buffered=");
        text.append(state_.log.buffered);
        text.append(" closing=");
        text.append(state_.log.closing);
        text.append(" error=");
        text.append(static_cast<unsigned>(state_.log.error));
    });
}

void GpsStorageTask::stepLogRead() {
    if(!read_prepared_ && !work().logs().done()) {
        const auto log=logSnapshot();
        if(state_.card_state!=CardState::Mounted) work().logs().fail(LogReadError::NoCard);
        else if(work().logs().result().request.kind!=LogReadKind::Delete && log.session_id==read_barrier_session_ && log.saved<read_barrier_) {
            if(log.error!=LogError::None && !gpsState().log_.retryDue(taskTimeMs()))
                work().logs().fail(LogReadError::SaveFailed);
            else { flushLog(true); return; }
        } else read_prepared_=true;
    }
    auto& reader=work().logs();
    const bool statistics=reader.result().request.kind==LogReadKind::Statistics;
    const auto start=monotonicMicros();
    for(unsigned n=0;!reader.done();++n) {
        reader.step(&gpsState().log_.writer());
        if(!statistics || n+1>=config::LogStatisticsStepsPerLoop || monotonicMicros()-start>=config::LogStatisticsBudgetUs)break;
    }
    if(!reader.done()) {
        if(statistics && taskTimeMs()-statistics_progress_at_>=config::LogStatisticsProgressMs) {
            AppNotification progress{};progress.source=TaskId::Storage;progress.kind=MessageKind::LogStatisticsProgress;
            progress.payload.log_progress=reader.progress();
            if(sendSpeculative(notifications_,progress)==SpeculativeResult::Queued)statistics_progress_at_=taskTimeMs();
        }
        return;
    }
    has_read_=false; state_.busy=false; ++state_.revision;
    state_.log=logSnapshot();
    auto& completion = replies_.beginCompletion(); completion.source=TaskId::Storage; completion.request_id=read_request_id_;
    completion.sequence=++sequence_; completion.sent_at_ms=taskTimeMs();
    const auto& read=work().logs().result();
    completion.kind=read.error==LogReadError::None?MessageKind::ReadCompleted:MessageKind::ReadFailed;
    auto& result=completion.payload.storage_completion;
    result.request_id=read_request_id_; result.snapshot=state_; result.read_kind=StorageReadKind::LogBrowse;
    // App keeps the read token pending until it consumes this result. No new
    // log read or map request can reuse the reader's workspace until then.
    // Cancelling a finished read or closing its file does not clear the result.
    result.logs=&read;
    if constexpr (config::DetailedDiagnostics) writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[BROWSE] kind=");
        text.append(static_cast<unsigned>(read.request.kind));
        text.append(" token=");
        text.append(static_cast<unsigned long>(read.request.token));
        text.append(" error=");
        text.append(static_cast<unsigned>(read.error));
        text.append(" count=");
        text.append(read.count);
        text.append(" records=");
        text.append(static_cast<unsigned long>(read.summary.records));
        text.append(" start=");
        text.append(static_cast<unsigned long>(read.request.start));
        text.append(" stack_free=");
        text.append(static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    });
}

void GpsStorageTask::stepMap() {
    auto* map=work().activeMap();
    if(!map)return;
    if(map->reading()) {
        const auto request=map->info().request;
        const auto started=config::DetailedDiagnostics ? taskTimeMs() : 0;
        reportMapHeap("read-begin",request.token);
        map->loaded(readBoundaryMap(gpsState().selected_dataset_,request,drive_,this,
            std::move(gpsState().screen_resources_.session(request.session)),map->readBuffer(),map->readFile()));
        if constexpr (config::DetailedDiagnostics) writeCdcDiagnostic([&](ConsoleText& text) {
            text.append("[MAP] read token=");
            text.append(static_cast<unsigned long>(request.token));
            text.append(" error=");
            text.append(static_cast<unsigned>(map->info().error));
            text.append(" elapsed_ms=");
            text.append(static_cast<unsigned long>(taskTimeMs()-started));
            text.append(" heap=");
            text.append(ESP.getFreeHeap());
        });
        reportMapHeap("render-begin",request.token);
    } else {
        const bool was_complete=map->complete();
        map->step();
        if(!was_complete && map->complete())reportMapHeap("render-done-retained",map->info().request.token,
            gpsState().screen_resources_.session(map->info().request.session).bytes());
    }
    if(map->notificationPending()) {
        AppNotification event{};event.kind=MessageKind::MapCompleted;event.source=TaskId::Storage;
        event.request_id=map->info().request.token;event.payload.map=map->info();
        if(sendSpeculative(notifications_,event)==SpeculativeResult::Queued)map->notificationSent();
    }
}

void GpsStorageTask::initializeCardHardware() {initializeCardSpi(spi_);}

void GpsStorageTask::run() {

    for (;;) {
        sendReturn();
        notify();
        StorageRequest request{};
        // Keep the one accepted operation/result until delivered. An incoming
        // read notification must never be consumed and silently discarded.
        if (!replies_.returnPending() && !hasJob() && !replies_.completionPending() && inbox().receive(request)) { handle(request); sendReturn(); }
        if(browse_release_generation_ && !has_read_ && !hasJob() && !replies_.returnPending() && !replies_.completionPending() && work().releaseLogs(browse_release_generation_))browse_release_generation_=0;
        // An accepted place job resumes its name read after its region result is queued.
        if (replies_.idle() && hasJob()) completeJob();
        if (!replies_.returnPending() && !hasJob() && !replies_.completionPending()) flushLog();
        if (!replies_.returnPending() && !hasJob() && !replies_.completionPending() && has_read_) {

            stepLogRead();
        }
        if(!replies_.returnPending() && !hasJob() && !replies_.completionPending() && !has_read_) stepMap();

        notifyActivity();
        notify();
        const bool statistics=has_read_ && work().logs().result().request.kind==LogReadKind::Statistics;
        vTaskDelay(pdMS_TO_TICKS(statistics?1:5));
    }
}

}  // namespace geoputer
