#include "GpsUiModel.h"
#include "PlacePresentation.h"
#include "DatasetDetailLayout.h"
#include "ScreenNavigation.h"
#include "../storage/dataset/DatasetReadMemory.h"
#include <cmath>
#include <cstring>

namespace geoputer {

OperationStatus GpsUiModel::beginRemoteDataset(const DatasetRequest& request) {
    if (request.screen_generation != generation_) return OperationStatus::StaleContent;
    if (!data_.boot.complete || mode_ != DisplayMode::View || !remoteDatasetScreen(screen_) ||
        data_.boot.maintenance || data_.restarting || confirming() || resultNotice() ||
        remote_dataset_ || actionPending()) return OperationStatus::Unavailable;
    remote_percent_ = 0;
    remote_dataset_ = redraw_ = true;
    return OperationStatus::Ok;
}

void GpsUiModel::finishRemoteDataset() {
    remote_dataset_ = false;
    last_input_ms_ = last_tick_ms_;
    redraw_ = true;
}

void GpsUiModel::suppressDatasetResult() {
    if (dataset_borrow_.token) dataset_publishable_ = false;
}

OperationStatus GpsUiModel::beginDatasetRead(const DatasetRequest& request,map::BufferLease& buffer) {
    const bool owner = request.remote ? remoteDatasetActive() && remoteDatasetScreen(screen_)
                                      : screen_ == ScreenId::Settings;
    if(!request.token || request.screen_generation!=generation_ || !owner || mode_!=DisplayMode::View)
        return OperationStatus::StaleContent;
    if(!request.id.valid(true) || request.purpose>DatasetPurpose::Verify || request.action>DatasetAction::MeasureRegions || request.buffer.data || request.buffer.capacity || request.buffer.id)return OperationStatus::InvalidRequest;
    if(request.action==DatasetAction::MeasureRegions &&
       (screen_resources_.settings.page!=SettingsPage::DatasetDetail ||
        !data_.datasets().detail || data_.datasets().id!=request.id))return OperationStatus::StaleContent;
    if(dataset_borrow_.token || !screen_resources_.map.frame.beginWork(request.token,buffer))return OperationStatus::Unavailable;
    dataset_borrow_=request;dataset_borrow_.buffer=buffer;
    if(!validDatasetMemory(dataset_borrow_)) {
        screen_resources_.map.frame.returnWork(request.token,buffer);dataset_borrow_={};return OperationStatus::Unavailable;
    }
    *beginDatasetMemory(dataset_borrow_)={};
    if (request.remote) return OperationStatus::Ok;
    dataset_owned_=dataset_publishable_=true;
    auto& view=data_.editDatasets();
    const bool maintenance=request.action==DatasetAction::RebuildIndex || request.action==DatasetAction::VerifyIndex;
    const bool listing=datasetListing(request.action);
    const bool detail=!maintenance && request.action!=DatasetAction::Clear && !listing;
    if(detail && !view.detail)view.info={};
    view.detail=detail;view.purpose=request.purpose;
    if(maintenance)view.id=request.id;
    view.loading=true;view.applying=datasetExclusive(request.action);view.error=DatasetError::None;
    if(view.applying){
        view.progress={};view.progress.verifying=request.action==DatasetAction::VerifyIndex;
        if(request.action==DatasetAction::MeasureRegions)view.progress.phase=IndexPhase::Measure;
    }
    ++view.revision;redraw_=true;return OperationStatus::Ok;
}
OperationStatus GpsUiModel::discardDatasetRead(const DatasetCompletion& completion) {
    const auto& request=completion.request;
    if(!dataset_borrow_.token || !sameDatasetRequest(dataset_borrow_,request))return OperationStatus::StaleContent;
    // Storage has completed (or rejected submission). A changed screen still returns the loan.
    endDatasetMemory(dataset_borrow_);
    if(!screen_resources_.map.frame.returnWork(request.token,request.buffer))return OperationStatus::InvalidRequest;
    dataset_borrow_={};dataset_publishable_=false;
    if (request.remote) {
        finishRemoteDataset();
        return OperationStatus::Ok;
    }
    if(request.screen_generation==generation_ && screen_==ScreenId::Settings && dataset_owned_) {
        auto& view=data_.editDatasets();view.loading=view.applying=false;
        if(completion.error!=DatasetError::None) {
            if(request.action==DatasetAction::MeasureRegions)view.info.regions={0,completion.error,false};
            else view.error=completion.error;
        }
        redraw_=true;updateDialogState();
    }
    return OperationStatus::Ok;
}
OperationStatus GpsUiModel::commitDatasetRead(const DatasetCompletion& completion) {
    const auto& request=completion.request;
    if(!dataset_borrow_.token || !sameDatasetRequest(dataset_borrow_,request))return OperationStatus::StaleContent;
    if(!dataset_publishable_ || request.screen_generation!=generation_ || screen_!=ScreenId::Settings || !dataset_owned_)return OperationStatus::StaleContent;
    const auto& incoming=*datasetResultMemory(dataset_borrow_);
    if(incoming.revision!=request.token || incoming.error!=completion.error)return OperationStatus::InvalidRequest;
    auto& view=data_.editDatasets();const auto revision=view.revision+1;
    if(request.action==DatasetAction::MeasureRegions) {
        view.info.regions=incoming.error==DatasetError::None ?
            incoming.info.regions : DatasetRegionStats{0,incoming.error,false};
        view.progress=incoming.progress;
        view.loading=view.applying=false;
    } else if(datasetMutation(request.action)) {
        view.error=incoming.error;view.progress=incoming.progress;view.loading=view.applying=false;
        if(request.action==DatasetAction::Apply && completion.error==DatasetError::None) {
            std::memcpy(view.info.language,request.language,sizeof(view.info.language));
            view.info.language_index=screen_resources_.settings.dataset.wordbook_index;
            view.info.has_index=incoming.info.has_index;
            view.info.index_bytes=incoming.info.index_bytes;
        }
    } else view=incoming;
    if (request.action==DatasetAction::Detail && screen_resources_.settings.page==SettingsPage::DatasetCache) {
        auto& index=screen_resources_.settings.dataset.wordbook_index;
        if(index>=view.info.language_count)index=static_cast<uint8_t>(view.info.language_index);
    }
    if(datasetListing(request.action))screen_resources_.settings.dataset.list_loaded=completion.error==DatasetError::None;
    view.revision=revision;datasetChanged();updateDialogState();redraw_=true;
    if (completion.error!=DatasetError::None)
        showResult(datasetErrorText(completion.error,data_.settings.language==UiLanguage::Japanese));
    else {
        const bool ja=data_.settings.language==UiLanguage::Japanese;
        switch (request.action) {
            case DatasetAction::Apply:
                showResult(ja?"データセットを適用しました":"Dataset applied",ResultTone::Information);break;
            case DatasetAction::Clear:
                if (request.reset_settings)
                    showResult(ja?"設定を初期化しました":"Settings reset",ResultTone::Information);
                else
                    showResult(ja?"データセットの選択を解除しました":"Dataset selection cleared",ResultTone::Information);
                break;
            case DatasetAction::RebuildIndex:
                showResult(ja?"キャッシュを再生成しました":"Cache rebuilt",ResultTone::Information);break;
            case DatasetAction::VerifyIndex:
                showResult(ja?"キャッシュを検証しました":"Cache verified",ResultTone::Information);break;
            default:break;
        }
    }
    return discardDatasetRead(completion);
}
OperationStatus GpsUiModel::datasetReadError(const DatasetCompletion& completion) {
    if (completion.request.screen_generation != generation_) return OperationStatus::StaleContent;
    if (completion.request.remote) {
        if (!remoteDatasetActive() || dataset_borrow_.token) return OperationStatus::StaleContent;
        finishRemoteDataset();
        return OperationStatus::Ok;
    }
    if (screen_ != ScreenId::Settings) return OperationStatus::StaleContent;
    const bool measuring=completion.request.action==DatasetAction::MeasureRegions;
    if(measuring && (screen_resources_.settings.page!=SettingsPage::DatasetDetail ||
                     !data_.datasets().detail || data_.datasets().id!=completion.request.id))return OperationStatus::StaleContent;
    dataset_owned_=true;auto& view=data_.editDatasets();
    if(measuring)view.info.regions={0,completion.error,false};
    else view.error=completion.error;
    view.loading=view.applying=false;
    if (completion.error!=DatasetError::None)
        showResult(datasetErrorText(completion.error,data_.settings.language==UiLanguage::Japanese));
    ++view.revision;redraw_=true;updateDialogState();return OperationStatus::Ok;
}
OperationStatus GpsUiModel::updateDatasetProgress(const IndexProgress& progress) {
    if (!dataset_borrow_.token || progress.token != dataset_borrow_.token ||
        dataset_borrow_.screen_generation != generation_) return OperationStatus::StaleContent;
    if (dataset_borrow_.remote && remoteDatasetActive()) {
        remote_percent_ = progress.percent;
        redraw_ = true;
        return OperationStatus::Ok;
    }
    if (!dataset_publishable_ || !dataset_owned_) return OperationStatus::StaleContent;
    auto& view=data_.editDatasets();view.progress=progress;redraw_=true;return OperationStatus::Ok;
}

OperationStatus GpsUiModel::beginPlaceSearch(const PlaceRequest& request,map::BufferLease& buffer) {
    if(!request.token || request.screen_generation!=generation_ || request.dataset_generation!=data_.dataset.generation)
        return OperationStatus::StaleContent;
    if(request.include_name) {
        if(mode_!=DisplayMode::View || (screen_!=ScreenId::LivePlace && screen_!=ScreenId::Map && !viewingLogPoint(screen_)))
            return OperationStatus::StaleContent;
    } else {
        if(!request.alarm_sample)return OperationStatus::InvalidRequest;
        if(data_.boot.maintenance || screen_==ScreenId::Boot)return OperationStatus::StaleContent;
    }
    if(request.buffer.data || request.buffer.id || request.buffer.capacity || request.work_bytes!=config::IndexReadBufferBytes)return OperationStatus::InvalidRequest;
    if(place_borrow_.token || !screen_resources_.map.frame.beginWork(request.token,buffer))return OperationStatus::Unavailable;
    place_borrow_=request;place_borrow_.buffer=buffer;
    if(!validPlaceMemory(place_borrow_)) {
        screen_resources_.map.frame.returnWork(request.token,buffer);place_borrow_={};return OperationStatus::Unavailable;
    }
    auto* output=beginPlaceMemory(place_borrow_);
    output->request=place_borrow_;
    return OperationStatus::Ok;
}
OperationStatus GpsUiModel::discardPlaceSearch(const PlaceRequest& request) {
    if(!place_borrow_.token || !samePlaceRequest(place_borrow_,request))return OperationStatus::StaleContent;
    // App has already observed Storage's completion (or never submitted it).
    endPlaceMemory(place_borrow_);
    if(!screen_resources_.map.frame.returnWork(request.token,request.buffer))return OperationStatus::InvalidRequest;
    place_borrow_={};return OperationStatus::Ok;
}
OperationStatus GpsUiModel::commitPlaceSearch(const PlaceRequest& request) {
    if(!request.include_name)return OperationStatus::InvalidRequest;
    if(!place_borrow_.token || !samePlaceRequest(place_borrow_,request))return OperationStatus::StaleContent;
    if(request.screen_generation!=generation_ || request.dataset_generation!=data_.dataset.generation || mode_!=DisplayMode::View || (screen_!=ScreenId::LivePlace && screen_!=ScreenId::Map && !viewingLogPoint(screen_)) || (viewingLogPoint(screen_) && (data_.browse().loading || request.sample_seq!=data_.browse().index+1)))
        return OperationStatus::StaleContent;
    const auto& result=*placeResultMemory(place_borrow_);
    if(!samePlaceRequest(result.request,request) || datasetInactive(result.state))return OperationStatus::InvalidRequest;
    completePlacePresentation(data_,result);redraw_=true;
    return discardPlaceSearch(request);
}

bool GpsUiModel::acceptsMap(const map::Request& request) const {
    return request.token && showingMap(screen_,data_) && mode_==DisplayMode::View && request.screen_generation==generation_ &&
        request.session==(viewingLogPoint(screen_)?map::SessionId::Log:map::SessionId::Live) &&
        request.dataset_generation==data_.dataset.generation && request.scale==data_.map.scale &&
        map::supportedScale(request.scale);
}
bool GpsUiModel::acceptsMap(const map::FrameInfo& info) const {
    return acceptsMap(info.request) && info.width==map::MaxWidth && info.height==map::MaxHeight &&
        std::isfinite(info.meters_per_pixel) && info.meters_per_pixel>0;
}
OperationStatus GpsUiModel::beginMapFrame(const map::Request& request,map::BufferLease& buffer) {
    if(!acceptsMap(request))return OperationStatus::StaleContent;
    return screen_resources_.map.frame.begin(request,buffer)?OperationStatus::Ok:OperationStatus::Unavailable;
}
OperationStatus GpsUiModel::discardMapFrame(const map::Request& request) {
    // Returning a lease is independent of the currently visible screen/mode.
    return screen_resources_.map.frame.discard(request)?OperationStatus::Ok:OperationStatus::StaleContent;
}
OperationStatus GpsUiModel::commitMapFrame(const map::FrameInfo& info) {
    if(!acceptsMap(info))return OperationStatus::StaleContent;
    if(!screen_resources_.map.frame.commit(info))return OperationStatus::InvalidRequest;
    screen_resources_.map.cursor={0,0,true};updateMapCursor();
    redraw_=true;return OperationStatus::Ok;
}

void GpsUiModel::updateMapCursor() {
    if(!screen_resources_.map.frame.image().bytes()) {screen_resources_.map.cursor={};return;}
    // Invalid GPS preserves the last known marker, drawn grey by the renderer.
    const auto& fix=displayedFix(screen_,data_);
    if(viewingLogPoint(screen_) && !fix.valid) {screen_resources_.map.cursor={};return;}
    if(!fix.valid || (!viewingLogPoint(screen_) && data_.gps.reception!=GpsReception::Fix))return;
    const auto& info=screen_resources_.map.frame.info();
    screen_resources_.map.cursor=map::cursorOffset({info.request,info.meters_per_pixel},fix.latitude,fix.longitude);
}

void GpsUiModel::datasetChanged() {
    if (screen_ == ScreenId::Settings && isDatasetBrowserPage(screen_resources_.settings.page)) {
        if (data_.datasets().detail) {
            if (screen_resources_.settings.page == SettingsPage::DatasetList) {
                selection_ = 0; screen_resources_.settings.editing = false;
                screen_resources_.settings.dataset.wordbook_index=
                    static_cast<uint8_t>(data_.datasets().info.language_index);
                screen_resources_.settings.page = SettingsPage::DatasetChoice;
            }
            if (screen_resources_.settings.page == SettingsPage::DatasetDetail) {
                auto& dataset=screen_resources_.settings.dataset;
                const DatasetDetailLayout layout(data_.datasets(),data_.settings.language==UiLanguage::Japanese);
                dataset.detail_first_row=std::min<unsigned>(dataset.detail_first_row,layout.lastFirstRow());
            }
        } else {
            screen_resources_.settings.page = SettingsPage::DatasetList; selection_ = data_.datasets().selected;
            screen_resources_.settings.editing = false;
            for(unsigned i=0;i<data_.datasets().count;++i)
                if(data_.datasets().rows[i].id==screen_resources_.settings.dataset.dialog_id){selection_=i;break;}
            if (data_.datasets().count) {
                screen_resources_.settings.dataset.list_start = data_.datasets().rows[0].id;
                screen_resources_.settings.dataset.page=data_.datasets().page;
            }
        }
    }
}

}  // namespace geoputer
