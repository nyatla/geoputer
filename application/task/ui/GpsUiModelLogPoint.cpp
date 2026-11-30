#include "GpsUiModel.h"
#include "LogPointScreen.h"
#include "LogScreenKeys.h"
#include "LogPresentation.h"
#include "PlacePresentation.h"
#include "GpsHeaderLayout.h"
#include "SettingsLayout.h"
#include "../../LogReplay.h"
#include <algorithm>
#include <cstdio>

namespace geoputer {

LogPointScreen::LogPointScreen(const GpsUiModel& model)
    : log_(model.data().browse()),
      settings_(model.data().settings),
      map_{model.mapFrame(), model.mapCursor(), model.data().map,
           {model.data().place, model.data().place_state, model.data().dataset.place_text_mode,
            settings_.language == UiLanguage::Japanese},
           model.data().place_state, log_.point.valid, true, log_.index + 1},
      map_available_(logMapAvailable(model.data())), confirming_(model.confirming()) {}

ScreenKeys LogPointScreen::keys() const {
    auto keys = logScreenKeys(log_, map_available_, log_.map_mode ? BrowseAction::Map : BrowseAction::Text);
    const auto browse = [&](UiKey key, BrowseAction action, bool enabled, uint32_t i = 0) {
        keys.add({i, key, ActionKind::Browse, action, enabled ? ShortcutTone::Normal : ShortcutTone::Disabled});
    };
    const bool points = log_.summary.records != 0;
    const auto last = points ? log_.summary.records - 1 : 0;
    const bool before = points && log_.target > 0;
    const bool after = log_.target < last;
    const bool playing = log_.map_mode && log_.playing;
    // A jump to the same point can still pause playback or retry a failed read.
    const bool can_repeat_jump = points && (playing || log_.error != LogReadError::None);
    browse(UiKey::FirstPoint, BrowseAction::Point, before || can_repeat_jump, 0);
    browse(UiKey::LastPoint, BrowseAction::Point, after || can_repeat_jump, last);
    if (log_.map_mode) {
        const auto scale = map_.state.scale;
        const bool supported = map::supportedScale(scale);
        keys.add({scale / 2u, UiKey::ZoomIn, ActionKind::MapScale, BrowseAction::Point,
                  supported && scale > 1 ? ShortcutTone::Normal : ShortcutTone::Disabled});
        keys.add({scale * 2u, UiKey::ZoomOut, ActionKind::MapScale, BrowseAction::Point,
                  supported && scale < 4 ? ShortcutTone::Normal : ShortcutTone::Disabled});
        browse(UiKey::Playback, BrowseAction::Playback, points && log_.error == LogReadError::None);
    }
    if (playing) {
        const auto speed = replay::speed(log_);
        browse(UiKey::Left, BrowseAction::ReplayReverse, points && !log_.replay_reverse);
        browse(UiKey::Right, BrowseAction::ReplayForward, points && log_.replay_reverse);
        browse(UiKey::Up, BrowseAction::ReplayFaster, points && speed + 1 < replay::SpeedCount);
        browse(UiKey::Down, BrowseAction::ReplaySlower, points && speed > 0);
    } else {
        browse(UiKey::Left, BrowseAction::Point, before, before ? log_.target - 1 : 0);
        browse(UiKey::Right, BrowseAction::Point, after, after ? log_.target + 1 : last);
        browse(UiKey::Up, BrowseAction::Point, before, log_.target > 10 ? log_.target - 10 : 0);
        browse(UiKey::Down, BrowseAction::Point, after, static_cast<uint32_t>(std::min(uint64_t(log_.target) + 10, uint64_t(last))));
    }
    keys.add({static_cast<uint32_t>(ScreenId::LogProperties), UiKey::Escape, ActionKind::ChangeScreen, BrowseAction::Point, ShortcutTone::Normal});
    return keys;
}

} // namespace geoputer
