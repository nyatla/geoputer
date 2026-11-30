#include "LogStatisticsScreen.h"
#include "LogPresentation.h"
#include "LogScreenKeys.h"
#include "SettingsLayout.h"
#include <cstdio>

namespace geoputer {

ScreenKeys LogStatisticsScreen::keys() const {
    auto keys = logScreenKeys(log_, map_available_, BrowseAction::Statistics);
    keys.add({0, UiKey::Recalculate, ActionKind::Browse, BrowseAction::Recalculate,
              log_.loading ? ShortcutTone::Disabled : ShortcutTone::Normal});
    const auto previous = log_.statistics_from_point ? ScreenId::LogPoint : ScreenId::LogProperties;
    keys.add({static_cast<uint32_t>(previous), UiKey::Escape, ActionKind::ChangeScreen,
              BrowseAction::Point, ShortcutTone::Normal});
    return keys;
}

} // namespace geoputer
