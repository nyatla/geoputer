#pragma once
#include "GpsUiTypes.h"
#include "../../utils/UiTextClip.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace geoputer {
enum DatasetChoiceRow : uint8_t { DatasetInformation, DatasetWordbook, DatasetCacheMenu, DatasetApply, DatasetChoiceRows };
inline constexpr unsigned DatasetCacheRows=2;
inline constexpr unsigned DatasetListWordbookColumns=9;

inline bool datasetInUse(const UiData& data,const DatasetId& id) {
    return data.settings.dataset && id && id==data.storage.selected_dataset;
}
inline bool datasetWordbookEditable(const UiData& data) {
    const auto& view=data.datasets();
    return view.detail && datasetInUse(data,view.id) && view.info.language_count>1;
}
inline const char* datasetWordbookType(const DatasetView& view,unsigned index) {
    return index<view.info.language_count ? view.info.wordbook_types[index] : view.info.language;
}
inline bool datasetWordbookChanged(const UiData& data,unsigned index) {
    const auto& view=data.datasets();
    if(!datasetWordbookEditable(data))return false;
    const char* applied=data.settings.wordbook_language;
    return std::strcmp(datasetWordbookType(view,index),applied[0]?applied:view.info.language)!=0;
}

inline const char* datasetCacheLabel(unsigned row,bool ja) {
    return row==0 ? (ja?"再生成":"Rebuild") : (ja?"検証":"Verify");
}
inline DatasetError datasetMutationBlock(const UiData& data,bool requires_card,bool applying_selection = false) {
    if(data.storage.busy || data.datasets().loading || data.datasets().applying) return DatasetError::Busy;
    if (!datasetLogStopped(data.recording,data.storage.log) &&
        !(applying_selection && datasetApplyDuringRecording(data.recording,data.storage.log))) return DatasetError::NotStopped;
    if(requires_card && data.storage.card_state!=CardState::Mounted) return DatasetError::CardUnavailable;
    return DatasetError::None;
}
inline DatasetError datasetSelectionBlock(const UiData& data,bool requires_card,bool applying_selection = false) {
    const auto reason=datasetMutationBlock(data,requires_card,applying_selection);
    return reason!=DatasetError::None?reason:data.storage.settings_state==SettingsState::Unavailable?DatasetError::SettingsUnavailable:DatasetError::None;
}
inline DatasetError datasetCacheBlock(const UiData& data) {
    if (!data.datasets().id) return DatasetError::Missing;
    return datasetMutationBlock(data,true);
}
inline DatasetError datasetRowBlock(const UiData& data,unsigned row) {
    if(row>=data.datasets().count) return DatasetError::Missing;
    const auto& entry=data.datasets().rows[row];
    if(!entry.id) {
        const auto reason=datasetSelectionBlock(data,false);
        return reason!=DatasetError::None?reason:!data.settings.dataset?DatasetError::AlreadyUnselected:DatasetError::None;
    }
    if(entry.error!=DatasetError::None) return entry.error;
    if(data.storage.busy || data.datasets().loading) return DatasetError::Busy;
    return data.storage.card_state==CardState::Mounted?DatasetError::None:DatasetError::CardUnavailable;
}
inline bool datasetViewReady(const UiData& data) {
    const auto& view=data.datasets();
    return !view.loading && !view.applying && view.error==DatasetError::None;
}
inline DatasetError datasetChoiceApplyBlock(const UiData& data) {
    const auto error = data.datasets().error;
    if (!data.datasets().detail || !data.datasets().info.language_count) return error==DatasetError::None ? DatasetError::Metadata : error;
    return datasetRecoverable(error) ? datasetSelectionBlock(data, true, true) : error;
}
inline bool datasetChoiceCanApply(const UiData& data,unsigned index) {
    return datasetChoiceApplyBlock(data)==DatasetError::None &&
        (!datasetInUse(data,data.datasets().id) || datasetWordbookChanged(data,index));
}
inline const char* indexPhaseText(IndexPhase phase,bool ja) {
    switch(phase) {
        case IndexPhase::Preparing:return ja?"準備中":"Preparing";
        case IndexPhase::Map:return ja?"地図索引":"Map index";
        case IndexPhase::Measure:return ja?"地図を走査中":"Scanning map";
        case IndexPhase::TI:return ja?"辞書の枝":"Wordbook roots";
        case IndexPhase::TT:return ja?"辞書の文字列":"Wordbook texts";
        case IndexPhase::TM:return ja?"辞書の断片":"Wordbook tokens";
        case IndexPhase::Structure:return ja?"構造とCRC":"Structure / CRC";
        case IndexPhase::Publish:return ja?"保存中":"Publishing";
        case IndexPhase::Complete:return ja?"完了":"Complete";
        case IndexPhase::Failed:return ja?"失敗":"Failed";
        default:return ja?"受付待ち":"Waiting";
    }
}

inline void datasetSingleLine(const char* text,bool ja,char* out,size_t capacity,unsigned max_pixels=216) {
    clipUiText(text,ja,out,capacity,max_pixels);
}
} // namespace geoputer
