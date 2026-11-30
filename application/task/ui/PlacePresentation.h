#pragma once

#include <cstring>
#include <cstdio>
#include "GpsUiTypes.h"

namespace geoputer {

inline TextRole placeRole(PlaceTextMode mode) {
    return mode == PlaceTextMode::Japanese16 ? TextRole::Place : TextRole::Ascii8x16;
}

inline const char* mainError(const UiState& data) {
    if (data.storage.log.error != LogError::None) return logErrorName(data.storage.log.error);
    if (data.storage.log_result == LogError::Io || data.storage.log_result == LogError::BufferFull || data.storage.log_result == LogError::Capacity)
        return logErrorName(data.storage.log_result);
    if (data.storage.dataset_failure.save_failed) return "DATASET CLEAR SAVE FAILED";
    if (data.storage.card_state == CardState::NeedsSetup) return "GEOPUTER SETUP REQUIRED";
    if (data.storage.card_state == CardState::Unsupported) return "SD FAT32 REQUIRED";
    if (data.storage.card_state != CardState::Mounted) return "SD NOT READY";
    if (data.gps.reception == GpsReception::Unavailable) return "GPS UNAVAILABLE";
    if (data.gps.reception == GpsReception::NoData) return "GPS SIGNAL LOST";
    if (!data.gps.fix.valid) return "GPS WAITING FOR FIX";
    return nullptr;
}
inline const char* datasetFailureLabel(PlaceState state) {
    switch(state) {
        case PlaceState::NoCard:return "NO SD";
        case PlaceState::DatasetMissing:return "MISSING";
        case PlaceState::MetadataError:return "CONFIG";
        case PlaceState::VersionError:return "VERSION";
        case PlaceState::EncodingError:return "ENCODING";
        case PlaceState::TooManyChunks:return "TOO LARGE";
        case PlaceState::OutOfMemory:return "NO MEMORY";
        default:return "READ ERROR";
    }
}
inline void formatDatasetRelease(const DatasetFailure& failure,char* out,size_t size) {
    std::snprintf(out,size,"DATASET %s -> NONE",datasetFailureLabel(failure.reason));
}
struct DatasetIssueText { const char* first; const char* second; };
inline DatasetIssueText datasetIssueText(PlaceState state, bool ja) {
    switch (state) {
        case PlaceState::Unselected: return ja ? DatasetIssueText{"データセット", "未選択"} : DatasetIssueText{"DATASET", "UNSELECTED"};
        case PlaceState::NoCard: return ja ? DatasetIssueText{"SDカードが","利用できません"} : DatasetIssueText{"SD CARD","NOT READY"};
        case PlaceState::DatasetMissing: return ja ? DatasetIssueText{"データセットが","見つかりません"} : DatasetIssueText{"DATASET","NOT FOUND"};
        case PlaceState::MetadataError:
            return ja ? DatasetIssueText{"データセットの","構成が不正です"} : DatasetIssueText{"DATASET","CONFIG ERROR"};
        case PlaceState::VersionError: return ja ? DatasetIssueText{"データセットの","形式に未対応です"} : DatasetIssueText{"DATASET","BAD VERSION"};
        case PlaceState::EncodingError: return ja ? DatasetIssueText{"データセットの","文字コードが未対応です"} : DatasetIssueText{"WORDBOOK","BAD ENCODING"};
        case PlaceState::TooManyChunks: return ja ? DatasetIssueText{"チャンク数が","上限を超えています"} : DatasetIssueText{"MAP CHUNKS","OVER LIMIT"};
        case PlaceState::OutOfMemory: return ja ? DatasetIssueText{"地図読込用の","メモリが不足しています"} : DatasetIssueText{"MAP MEMORY","NOT ENOUGH"};
        default: return ja ? DatasetIssueText{"地図データを","読み込めません"} : DatasetIssueText{"MAP DATA","READ ERROR"};
    }
}
inline PlaceState placeIssue(const UiState& data) {
    if (data.dataset.state == PlaceState::Unselected) return PlaceState::Unselected;
    if (data.storage.card_state != CardState::Mounted) return PlaceState::NoCard;
    if (datasetInactive(data.dataset.state)) return data.dataset.state;
    if (datasetInactive(data.place_state)) return data.place_state;
    // Non-dataset errors still offer ESC without being rendered in the name area.
    return mainError(data) ? PlaceState::NoFix : PlaceState::Ready;
}
inline bool applyDatasetInfo(DatasetInfo& current, const DatasetInfo& incoming) {
    if (current.generation && static_cast<int32_t>(incoming.generation - current.generation) < 0) return false;
    if (current.generation == incoming.generation && datasetInactive(current.state) && !datasetInactive(incoming.state)) return false;
    current = incoming;
    return true;
}

inline bool hasPlace(const UiData& data) {
    return data.place[0][0] || data.place[1][0];
}

inline void beginPlacePresentation(UiState& data, const PlaceRequest& request) {
    // Keep the last completed display, including a code-zero result, until the
    // next lookup completes. The in-flight request is tracked by PlaceSearchFlow.
    if (!data.place_has_text && data.place_state != PlaceState::NotFound) data.place_fix = request.fix;
    if (data.place_state != PlaceState::NotFound) data.place_state = PlaceState::Searching;
}

inline void applyPlaceState(UiState& data, const PlaceCompletion& result, bool has_text) {
    if (datasetInactive(result.state)) {
        data.place_has_text = false;
        data.place_fix = {};
        data.place_region = 0;
        data.place_state = result.state;
        return;
    }
    // The place rows and their font mode must become visible in the same frame.
    data.dataset.place_text_mode = result.dataset.place_text_mode;
    data.place_has_text = has_text;
    data.place_fix = result.request.fix;
    data.place_region=result.region_code>=0 && uint64_t(result.region_code)<=UINT32_MAX?map::RegionCode(result.region_code):0;
    data.place_state = result.state;
}

inline void completePlacePresentation(UiData& data, const PlaceResult& result) {
    applyPlaceState(data, placeCompletion(result), result.lines[0][0] || result.lines[1][0]);
    if (!data.place_has_text) {
        for (auto& line : data.place) line[0] = '\0';
        return;
    }
    for (unsigned row=0;row<2;++row) {
        std::memcpy(data.place[row],result.lines[row],sizeof(data.place[row]));
        data.place[row][sizeof(data.place[row]) - 1] = '\0';
    }
}

inline void clearPlacePresentation(UiState& data, PlaceState state) {
    data.place_has_text = false;
    data.place_fix = {};data.place_region=0;
    data.place_state = state;
}

inline void clearPlacePresentation(UiData& data, PlaceState state) {
    clearPlacePresentation(static_cast<UiState&>(data), state);
    for (auto& line : data.place) line[0] = '\0';
}

}  // namespace geoputer
