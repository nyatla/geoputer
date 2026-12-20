#pragma once
#include "../../wifi/WifiTypes.h"
#include "../../task/storage/StorageActivity.h"
#include "../common/PanelChannels.h"
#include "../common/ModeClockTypes.h"
namespace geoputer {
struct ScreenshotWrite;
struct WifiState {uint32_t revision=0;WifiView wifi{};SdAccessSnapshot sd{};CardState card_state=CardState::Unknown;};
struct WifiUiData {WifiState storage{};PanelSettings settings{};ModeClockView clock{};};
enum class WifiActionKind:uint8_t {None,Exit,Regenerate,Clock};
struct WifiAction {WifiActionKind kind=WifiActionKind::None;uint32_t id=0;ModeClockAction clock{};};
struct WifiCommand {
    WifiActionKind action=WifiActionKind::None;
    // Each synchronous message borrows only its own argument.
    union {
        const Settings* startup_settings=nullptr;
        ScreenshotWrite* screenshot;
    };
    const DatasetId* selected_dataset=nullptr;
};
using WifiChannels=PanelChannels<WifiUiData,WifiAction,WifiCommand,WifiState>;
}
