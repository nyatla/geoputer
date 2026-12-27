#include "GpsApplication.h"
#include <cstring>
#include <cstdio>

namespace geoputer {
bool GpsApplication::datasetChangeReady() const {
    return datasetLogStopped(data_.recording,data_.storage.log) && !gpsState().recorder_.control().id && !gpsState().recorder_.accepting();
}
bool GpsApplication::datasetOperationReady(DatasetAction action) const {
    if (datasetChangeReady()) return true;
    const auto& recorder = gpsState().recorder_;
    return action == DatasetAction::Apply && !recorder.control().id && recorder.accepting() &&
           datasetApplyDuringRecording(data_.recording, data_.storage.log);
}
bool GpsApplication::datasetUiCommand(MessageKind kind,const DatasetCompletion& completion,map::BufferLease* buffer,const IndexProgress* progress) {
    UiRequest command{};command.kind=kind;
    if(progress)command.payload.dataset_progress=*progress;else command.payload.dataset=completion;
    SyncReturn result{};
    if(!callUi(command,result) || result.status!=OperationStatus::Ok)return false;
    if(buffer)*buffer=result.map_buffer;
    return true;
}
bool GpsApplication::remoteDatasetActive() const {
    const auto& state = gpsState();
    return state.dataset_borrow_.remote || (state.dataset_pending_ && state.dataset_next_.remote);
}

bool GpsApplication::requestDataset(DatasetRequest request) {
    if (request.remote) {
        auto& state = gpsState();
        if (request.action != DatasetAction::Apply || !request.id.valid() || !validDatasetLanguage(request.language) ||
            !mode_started_ || !data_.boot.complete || data_.boot.maintenance || restart_pending_ ||
            !remoteDatasetScreen(screen_) || mode_ != DisplayMode::View || !storage_started_ ||
            !datasetOperationReady(request.action) || storage_operation_id_ || state.dataset_pending_ ||
            state.dataset_borrow_.token || browse_waiting_ || browse_release_generation_ ||
            (data_.storage.busy && !state.map_request_.token && !state.place_request_.token)) return false;
        request.screen_generation = generation_;
        if (!datasetUiCommand(MessageKind::BeginRemoteDataset, {request, DatasetError::None})) return false;
        state.dataset_next_ = request;
        state.dataset_pending_ = state.dataset_applying_ = true;
        return true;
    }
    if(screen_!=ScreenId::Settings || request.purpose>DatasetPurpose::Verify || request.action>DatasetAction::MeasureRegions || !request.id.valid(true))return false;
    if(gpsState().dataset_applying_ || storage_operation_id_) {message("STORAGE BUSY");return false;}
    request.screen_generation=generation_;request.token=0;request.buffer={};
    if(!storage_started_) {
        datasetUiCommand(MessageKind::DatasetReadError,{request,DatasetError::CardUnavailable});return false;
    }
    if(datasetExclusive(request.action) && !datasetOperationReady(request.action)) {
        datasetUiCommand(MessageKind::DatasetReadError,{request,DatasetError::NotStopped});return false;
    }
    // Only control information is queued. A newer read supersedes the old
    // publication, but cannot revoke Storage's outstanding write loan.
    gpsState().dataset_next_=request;gpsState().dataset_pending_=true;
    if(gpsState().dataset_borrow_.token)gpsState().dataset_discard_=true;
    else gpsState().dataset_applying_=datasetExclusive(request.action);
    processDataset();return true;
}
bool GpsApplication::operateDataset(const UiAction& action) {
    DatasetRequest request{};
    request.action = action.dataset_action;
    request.purpose = action.dataset_purpose;
    request.id=action.dataset_id;request.page=action.dataset_page;
    if(request.purpose>DatasetPurpose::Verify || !request.id.valid(true))return false;
    switch(request.action) {
        case DatasetAction::Open:case DatasetAction::Older:case DatasetAction::Newer:break;
        case DatasetAction::Detail:
        case DatasetAction::MeasureRegions:
            if(!request.id || request.purpose!=DatasetPurpose::Select)return false;
            break;
        case DatasetAction::Clear:
            if(!action.confirmed || !data_.settings.dataset || request.purpose!=DatasetPurpose::Select)return false;
            break;
        case DatasetAction::RebuildIndex:case DatasetAction::VerifyIndex:
            if(!action.confirmed || !request.id || request.purpose!=(request.action==DatasetAction::RebuildIndex?DatasetPurpose::Rebuild:DatasetPurpose::Verify))return false;
            break;
        case DatasetAction::Apply:
            if(!request.id || !validDatasetLanguage(action.settings.wordbook_language))return false;
            break;
        default:return false;
    }
    std::memcpy(request.language,action.settings.wordbook_language,sizeof(request.language));
    request.language[sizeof(request.language)-1]=0;
    return requestDataset(request);
}
void GpsApplication::completeDataset(const DatasetCompletion& completion) {
    if(!gpsState().dataset_queued_ || !sameDatasetRequest(gpsState().dataset_borrow_,completion.request))return;
    // No UI synchronous call here: notifications are also drained inside a sync wait.
    gpsState().dataset_error_=completion.error;gpsState().dataset_ready_=true;
}
void GpsApplication::processDataset() {
    if(gpsState().dataset_progress_dirty_) {
        if(gpsState().dataset_borrow_.token && gpsState().dataset_borrow_.screen_generation==generation_ && (gpsState().dataset_borrow_.remote || screen_==ScreenId::Settings))
            datasetUiCommand(MessageKind::UpdateDatasetProgress,{},nullptr,&gpsState().dataset_progress_);
        gpsState().dataset_progress_dirty_=false;
    }
    if(gpsState().dataset_borrow_.token && gpsState().dataset_ready_) {
        const DatasetCompletion completion{gpsState().dataset_borrow_,gpsState().dataset_error_};
        const bool publish_local = !completion.request.remote && !gpsState().dataset_discard_ &&
            gpsState().dataset_queued_ && completion.request.screen_generation == generation_ && screen_ == ScreenId::Settings;
        // Publish the persisted pair while the applying screen or overlay is still active.
        if ((publish_local || completion.request.remote) && completion.request.action == DatasetAction::Apply &&
            completion.error == DatasetError::None && ui_data_dirty_ && !publishUiContent()) return;
        const bool published = publish_local && datasetUiCommand(MessageKind::CommitDatasetRead, completion);
        if(!published && !datasetUiCommand(MessageKind::DiscardDatasetRead,completion)) {gpsState().dataset_discard_=true;return;}
        if(gpsState().dataset_queued_ && gpsState().dataset_error_==DatasetError::None &&
           datasetMutation(gpsState().dataset_borrow_.action)) {
            const auto action=gpsState().dataset_borrow_.action;
            if(action==DatasetAction::Apply || action==DatasetAction::Clear) {
                gpsState().dataset_check_needed_=true;
                refreshPlace();
            } else if(data_.settings.dataset)gpsState().dataset_check_needed_=true;
        }
        gpsState().dataset_borrow_={};gpsState().dataset_waiting_=0;gpsState().dataset_ready_=gpsState().dataset_queued_=gpsState().dataset_discard_=false;
        gpsState().dataset_applying_=gpsState().dataset_pending_ && datasetExclusive(gpsState().dataset_next_.action);
        if (completion.request.remote) cdc_commands_.completeDataset(completion.error,taskTimeMs());
    }
    if(gpsState().dataset_borrow_.token || !gpsState().dataset_pending_)return;
    DatasetRequest request=gpsState().dataset_next_;
    if ((!request.remote && screen_!=ScreenId::Settings) || request.screen_generation!=generation_) {
        gpsState().dataset_pending_=gpsState().dataset_applying_=false;
        if (request.remote) cdc_commands_.completeDataset(DatasetError::Busy,taskTimeMs());
        return;
    }
    if(mode_!=DisplayMode::View || data_.storage.busy || gpsState().map_request_.token ||
       (request.remote && gpsState().map_session_.token) || gpsState().place_request_.token || browse_waiting_)return;
    const auto rejected = request.remote && data_.storage.card_state != CardState::Mounted ? DatasetError::CardUnavailable :
        datasetExclusive(request.action) && !datasetOperationReady(request.action) ? DatasetError::NotStopped : DatasetError::None;
    if (rejected != DatasetError::None) {
        if (datasetUiCommand(MessageKind::DatasetReadError,{request,rejected}) || !request.remote) {
            gpsState().dataset_pending_=gpsState().dataset_applying_=false;
            if (request.remote) cdc_commands_.completeDataset(rejected,taskTimeMs());
        }
        return;
    }
    if(++gpsState().dataset_token_==0)++gpsState().dataset_token_;
    request.token=gpsState().dataset_token_;
    if(!datasetUiCommand(MessageKind::BeginDatasetRead,{request,DatasetError::None},&request.buffer)) {
        if (request.remote) {
            if (datasetUiCommand(MessageKind::DatasetReadError,{request,DatasetError::Busy})) {
                gpsState().dataset_pending_=gpsState().dataset_applying_=false;
                cdc_commands_.completeDataset(DatasetError::Busy,taskTimeMs());
            }
        } else if(request.action==DatasetAction::MeasureRegions) {
            gpsState().dataset_pending_=gpsState().dataset_applying_=false;
            datasetUiCommand(MessageKind::DatasetReadError,{request,DatasetError::Busy});
        }
        return;
    }
    gpsState().dataset_pending_=false;gpsState().dataset_borrow_=request;gpsState().dataset_waiting_=request.token;
    gpsState().dataset_applying_=datasetExclusive(request.action);
    gpsState().dataset_ready_=gpsState().dataset_discard_=false;gpsState().dataset_queued_=true;gpsState().dataset_error_=DatasetError::None;
    StorageRequest command{};command.kind=MessageKind::DatasetOperation;command.payload.dataset=request;
    SyncReturn result{};
    if(!callTask(TaskId::Storage,storage_.inbox(),command,result) || result.status!=OperationStatus::Ok) {
        // Rejected before writing: return the loan. Local browsing retries; CDC reports busy.
        gpsState().dataset_queued_=false;gpsState().dataset_ready_=gpsState().dataset_discard_=true;
        if (request.remote) gpsState().dataset_error_=DatasetError::Busy;
        else {
            gpsState().dataset_next_=request;
            gpsState().dataset_next_.buffer={};gpsState().dataset_next_.token=0;gpsState().dataset_pending_=true;
        }
        return;
    }
    applyStorage(result.storage);
}
} // namespace geoputer
