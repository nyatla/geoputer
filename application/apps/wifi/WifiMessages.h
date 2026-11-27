#pragma once
#include "../../wifi/WifiTypes.h"
#include "../../task/storage/StorageActivity.h"
#include "../common/PanelChannels.h"
#include "../common/ModeClockTypes.h"
namespace geoputer {
struct WifiState {uint32_t revision=0;PanelSettings settings{};WifiView wifi{};SdAccessSnapshot sd{};CardState card_state=CardState::Unknown;};
struct WifiUiData {WifiState storage{};PanelSettings settings{};ModeClockView clock{};char message[40]{};};
enum class WifiActionKind:uint8_t {None,Exit,Regenerate,SetClock};
struct WifiAction {WifiActionKind kind=WifiActionKind::None;uint32_t id=0;ModeClockAction clock{};};
struct WifiCommand {WifiActionKind action=WifiActionKind::None;};
using WifiChannels=PanelChannels<WifiUiData,WifiAction,WifiCommand,WifiState>;
}
