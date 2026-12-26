#pragma once

#include <cstdint>
#include "UiPrimitives.h"
#include <cstring>
#include <new>
#include <type_traits>
#include "../../Config.h"
#include "../gps/GpsTypes.h"
#include "../storage/StorageTypes.h"
#include "../../BootStatus.h"
#include "../../map/MapTypes.h"

namespace geoputer {

inline bool isLogBrowser(ScreenId screen) { return screen==ScreenId::Logs || screen==ScreenId::LogPoint || screen==ScreenId::LogProperties || screen==ScreenId::LogStatistics || screen==ScreenId::LogExport; }

inline constexpr bool remoteDatasetScreen(ScreenId screen) {
    return screen == ScreenId::LivePlace || screen == ScreenId::Map ||
           screen == ScreenId::GpsLogger || screen == ScreenId::Menu;
}

enum class ActionKind : uint8_t { None, ChangeScreen, SaveSettings, ResetSettings, Storage, Sleep, Wake, Logging, Browse, Dataset, Maintenance, RestartLogger, RestartSystem, SaveBootMode, SaveBlePhy, MapScale, PreviewAlarm, BootSetup, SetClock, AcquireGpsClock, CancelGpsClock, BootClock };
enum class BrowseAction : uint8_t { OpenFile, Older, Newer, Reload, Point, Delete, Playback, PausePlayback, OpenPoint, Text, Map, Statistics, Recalculate, ReplayFaster, ReplaySlower, ReplayForward, ReplayReverse, Export, StartExport };
enum class SettingsPage : uint8_t { Root, Operation, Storage, Reset, Licenses, DatasetList, DatasetChoice, DatasetDetail, About, DatasetIndex, DatasetCache, System, Alarm, Clock };
inline constexpr bool isDatasetBrowserPage(SettingsPage page) {
    return page == SettingsPage::DatasetList || page == SettingsPage::DatasetChoice ||
        page == SettingsPage::DatasetDetail;
}
inline constexpr bool isDatasetSettingsPage(SettingsPage page) {
    return isDatasetBrowserPage(page) || page == SettingsPage::DatasetCache ||
        page == SettingsPage::DatasetIndex;
}
// Menu commands are separate from persisted settings and page identifiers.
enum class SettingsRootItem : uint8_t { Operation, System, Alarm, Dataset, Storage, About, Licenses, Count };
constexpr unsigned settingsRootIndex(SettingsRootItem item) { return static_cast<unsigned>(item); }
constexpr unsigned SettingsRootCount = settingsRootIndex(SettingsRootItem::Count);
constexpr unsigned SettingsSystemRow = settingsRootIndex(SettingsRootItem::System);
enum SystemSettingsRow : uint8_t {
    SystemBootModeRow, SystemGpsSourceRow, SystemBlePhyRow, SystemRestartRow, SettingsSystemResetRow, SettingsSystemCount
};
inline constexpr unsigned systemSettingChoices(unsigned row) {
    return row == SystemBootModeRow ? static_cast<unsigned>(BootMode::BleRemote)+1 :
           row == SystemBlePhyRow ? static_cast<unsigned>(BlePhy::TwoM)+1 : 0;
}
constexpr unsigned SettingsStorageCount = 4;

struct UiAction {
    ActionKind kind;
    uint32_t action_id;
    uint32_t screen_generation;
    ScreenId target;
    Settings settings;
    StorageOperation storage_operation;
    bool confirmed;
    LogAction log_action;
    BrowseAction browse_action;
    DatasetAction dataset_action;
    DatasetPurpose dataset_purpose;
    DatasetId dataset_id{};
    uint16_t dataset_page=0;
    uint32_t browse_index, browse_revision;
    uint8_t map_scale;
    uint8_t system_value=0;
    ManualClockInput clock_input{};
    int8_t clock_offset_hours=9;
    bool clock_gps_fallback=false;
};

struct UiState {
    uint32_t revision;
    map::ViewState map;
    BootStatus boot;
    PlaceState place_state;
    bool place_has_text = false;
    ResultTone result_tone = ResultTone::Error;
    DatasetInfo dataset;
    GpsFix place_fix;
    map::RegionCode place_region=0;
    GpsSnapshot gps;
    Settings settings;
    BootMode boot_mode = BootMode::GpsLogger;
    BlePhy ble_phy = BlePhy::OneM;
    bool restarting = false;
    ClockAcquireState clock_acquire=ClockAcquireState::Idle;
    StorageSnapshot storage;
    RecordingSnapshot recording;
    char message[40];
    uint32_t message_at_ms;
    const char* result_notice = nullptr; // Static result text, shared within this firmware.
    uint32_t result_notice_revision = 0;
};

inline constexpr LogBrowserView EmptyBrowse{};
inline constexpr DatasetView EmptyDatasets{};

struct UiPlaceText {
    char place[2][config::PlaceCachedLineBytes]{};
};

// UI owns the place text and keeps its dataset page in the log page's slot.
struct NoUiDisplayData {};
template<bool IsUi>
struct UiPageState : UiState, std::conditional_t<IsUi, UiPlaceText, NoUiDisplayData> {
    void clearPage() { page_kind_ = PageKind::None; }
    StartupFile* beginStartupFile() {
        if constexpr (IsUi) {
            if (page_kind_ != PageKind::None) return nullptr;
            new (&page_.startup) StartupFile{};
            page_kind_ = PageKind::Startup;
            return &page_.startup;
        }
        return nullptr;
    }
    const StartupFile* startupFile() const {
        if constexpr (IsUi) {
            if (page_kind_ == PageKind::Startup && boot.file_ready) return &page_.startup;
        }
        return nullptr;
    }
    bool hasBrowse() const { return page_kind_ == PageKind::Browse; }
    bool hasDatasets() const { return IsUi && page_kind_ == PageKind::Datasets; }
    const LogBrowserView& browse() const { return hasBrowse() ? page_.browse : EmptyBrowse; }
    const DatasetView& datasets() const {
        if constexpr (IsUi) {
            if (hasDatasets()) return page_.datasets;
        }
        return EmptyDatasets;
    }
    LogBrowserView& editBrowse() {
        if (!hasBrowse()) {
            new (&page_.browse) LogBrowserView{};
            page_kind_ = PageKind::Browse;
        }
        return page_.browse;
    }
    DatasetView& editDatasets() {
        static_assert(IsUi, "Dataset display data belongs to UI");
        if (!hasDatasets()) {
            new (&page_.datasets) DatasetView{};
            page_kind_ = PageKind::Datasets;
        }
        return page_.datasets;
    }

private:
    enum class PageKind : uint8_t { None, Browse, Datasets, Startup };
    struct NoDatasetPage {};
    union PageData {
        LogBrowserView browse;
        std::conditional_t<IsUi, DatasetView, NoDatasetPage> datasets;
        std::conditional_t<IsUi, StartupFile, NoDatasetPage> startup;
        constexpr PageData() : browse{} {}
    } page_{};
    PageKind page_kind_ = PageKind::None;
};

using UiData = UiPageState<true>;
using AppUiData = UiPageState<false>;

// App publishes a const snapshot on its stack. UI takes its copy before
// returning the synchronous reply and never retains these pointers.
struct UiFrame {
    const UiState* state = nullptr;
    const LogBrowserView* logs = nullptr;
    const DatasetView* datasets = nullptr;
    const UiPlaceText* place_text = nullptr;

    UiFrame() = default;
    template<bool IsUi>
    UiFrame(const UiPageState<IsUi>& data)
        : state(&data), logs(data.hasBrowse() ? &data.browse() : nullptr) {
        if constexpr (IsUi) {
            if (data.hasDatasets()) datasets = &data.datasets();
            place_text = &data;
        }
    }
    template<bool IsUi>
    UiFrame(UiPageState<IsUi>&&) = delete;
    const LogBrowserView& browse() const { return logs ? *logs : EmptyBrowse; }
};

inline bool viewingLogPoint(ScreenId screen) { return screen==ScreenId::LogPoint; }
template<bool OwnsDataset>
inline bool showingMap(ScreenId screen,const UiPageState<OwnsDataset>& data) {
    return screen==ScreenId::Map || (viewingLogPoint(screen) && data.browse().map_mode);
}
template<bool OwnsDataset>
inline const GpsFix& displayedFix(ScreenId screen,const UiPageState<OwnsDataset>& data) {
    return viewingLogPoint(screen)?data.browse().point:data.gps.fix;
}
inline bool logMapAvailable(const UiState& data) {
    return data.storage.card_state==CardState::Mounted && data.settings.dataset && data.dataset.state==PlaceState::Ready;
}
template<bool OwnsDataset>
inline bool systemRestartAllowed(const UiPageState<OwnsDataset>& data) {
    return loggerStopped(data.recording, data.storage.log) && !data.restarting && !data.storage.busy &&
        !data.datasets().loading && !data.datasets().applying;
}

struct UiSnapshot {
    ScreenId screen;
    uint32_t screen_generation;
    uint32_t content_revision;
    uint32_t last_input_ms;
    uint8_t selected_setting;
    UiAction action;
    SettingsPage page;
};

struct SetUiScreen {
    ScreenId screen;
    DisplayMode mode;
    uint32_t generation;
    UiFrame data;
    uint32_t processed_action_id;
    ActionResult action_result;
    bool clock_required=false; // App's boot-time decision; independent of UI clock update timing.
};

struct UpdateUiContent {
    DisplayMode mode;
    uint32_t generation;
    UiFrame data;
    uint32_t processed_action_id;
    ActionResult action_result;
};

}  // namespace geoputer
