#include "GpsUiScreens.h"

namespace geoputer {

void BootScreen::keyPressed(GpsUiModel& model, UiKey key, bool physical_escape) {
    if (model.dialog_.kind()==DialogKind::BootFormat || model.dialog_.kind()==DialogKind::BootDirectories) {
        const auto result=model.dialog_.keyPressed(key);
        if(result==DialogInput::Accepted || result==DialogInput::Cancelled) {
            model.action(ActionKind::BootSetup);model.action_.confirmed=result==DialogInput::Accepted;
        } else if(result==DialogInput::Changed)model.changed();
        return;
    }
    if (physical_escape) model.action(ActionKind::Maintenance, ScreenId::Settings);
    else if (key==UiKey::Enter && model.data_.boot.clock_waiting) model.action(ActionKind::BootClock,ScreenId::Settings);
    else if (!model.data_.boot.maintenance && model.data_.boot.complete && key == UiKey::Enter) model.action(ActionKind::ChangeScreen, ScreenId::LivePlace);
}

void BootScreen::appendShortcuts(const GpsUiModel& model, UiShortcutGuide& row, bool accepting) {
    row.key(UiKey::Escape, accepting);
    if (model.data_.boot.clock_waiting || (!model.data_.boot.maintenance && model.data_.boot.complete)) {
        row.group();
        row.key(UiKey::Enter, accepting);
    }
}

void GpsLoggerScreen::keyPressed(GpsUiModel& model, UiKey key) {
    if (key == UiKey::Enter) model.openGpsControls();
}

void MapScreen::guide(const GpsUiModel& model, UiKeyGuide& guide) {
    const auto scale = model.data_.map.scale;
    guide.zoom_in = map::supportedScale(scale) && scale > 1;
    guide.zoom_out = map::supportedScale(scale) && scale < 4;
}

void MapScreen::keyPressed(GpsUiModel& model, UiKey key) {
    if (key == UiKey::ZoomIn || key == UiKey::ZoomOut) {
        model.action(ActionKind::MapScale);
        model.action_.map_scale = key == UiKey::ZoomIn ? model.data_.map.scale / 2 : model.data_.map.scale * 2;
    }
}

void MenuScreen::guide(const GpsUiModel& model, UiKeyGuide& guide) {
    guide.vertical = true;
    guide.up = model.selection_ > 0;
    guide.down = model.selection_ + 1u < MenuCount;
}

bool MenuScreen::keyPressed(GpsUiModel& model, UiKey key) {
    switch (key) {
        case UiKey::Up: --model.selection_; model.changed(); return true;
        case UiKey::Down: ++model.selection_; model.changed(); return true;
        case UiKey::Enter: model.action(ActionKind::ChangeScreen, MenuScreens[model.selection_].screen); return true;
        default: return false;
    }
}

} // namespace geoputer
