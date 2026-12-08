#include "GpsUiScreens.h"
#include "ScreenNavigation.h"
#include "GpsControls.h"

namespace geoputer {

bool GpsUiModel::canDeleteLog() const {
    return selection_ < data_.browse().count && !(data_.browse().active_mask & (1u << selection_));
}

bool GpsUiModel::canExportLog() const {
    const auto& view=data_.browse();
    if(view.loading || view.error!=LogReadError::None || data_.storage.card_state!=CardState::Mounted ||
       !loggerStopped(data_.recording,data_.storage.log))return false;
    if(screen_==ScreenId::Logs)return selection_<view.count && view.list_records[selection_]>0 && !(view.active_mask&(1u<<selection_));
    return screen_==ScreenId::LogProperties && view.summary.records>0 && view.name[0];
}

void GpsUiModel::openGpsControls() {
    gps_dialog_state_ = data_.recording.state;
    dialog_.openActions(DialogKind::GpsControl, gpsControlChoices(gps_dialog_state_), gpsControlDefault(gps_dialog_state_));
    updateDialogState();
    changed();
}

void LogListScreen::guide(const GpsUiModel& model, UiKeyGuide& guide) {
    const auto& view = model.data_.browse();
    guide.vertical = true;
    guide.up = !view.loading && (model.selection_ > 0 || view.has_newer);
    guide.down = !view.loading && (model.selection_ + 1u < view.count || view.has_older);
    guide.remove = !view.loading && model.canDeleteLog();
}

void LogListScreen::appendShortcuts(const GpsUiModel& model, UiShortcutGuide& row, const UiKeyGuide& guide) {
    row.group();
    row.key(UiKey::Enter, guide.accepting && !model.data_.browse().loading);
    row.key(UiKey::DeleteLog, guide.remove);
    row.key(UiKey::ExportLog, guide.accepting && model.canExportLog());
}

void LogListScreen::keyPressed(GpsUiModel& model, UiKey key) {
    const auto& view = model.data_.browse();
    if (view.loading) return;
    auto& selected = model.selection_;
    if (key == UiKey::ExportLog && model.canExportLog()) {
        model.browseAction(BrowseAction::Export, selected);
    } else if (key == UiKey::DeleteLog && selected < view.count) {
        model.dialog_.open(DialogKind::DeleteLog, model.canDeleteLog());
        model.changed();
    } else if (key == UiKey::Up) {
        if (selected) { --selected; model.changed(); }
        else if (view.has_newer) model.browseAction(BrowseAction::Newer);
    } else if (key == UiKey::Down) {
        if (selected + 1 < view.count) { ++selected; model.changed(); }
        else if (view.has_older) model.browseAction(BrowseAction::Older);
    } else if (key == UiKey::Enter) {
        if (view.count) model.browseAction(BrowseAction::OpenFile, selected);
        else model.browseAction(BrowseAction::Reload);
    }
}

ScreenKeys LogPropertiesScreen::keys(const GpsUiModel& model) {
    const auto& view = model.data_.browse();
    auto keys = logScreenKeys(view, logMapAvailable(model.data_));
    const bool can_open = !view.loading && view.error == LogReadError::None && view.summary.records;
    keys.add({0, UiKey::Enter, ActionKind::Browse, BrowseAction::OpenPoint,
              can_open ? ShortcutTone::Normal : ShortcutTone::Disabled});
    keys.add({0, UiKey::ExportLog, ActionKind::Browse, BrowseAction::Export,
              model.canExportLog() ? ShortcutTone::Normal : ShortcutTone::Disabled});
    keys.add({static_cast<uint32_t>(ScreenId::Logs), UiKey::Escape, ActionKind::ChangeScreen,
              BrowseAction::Point, ShortcutTone::Normal});
    return keys;
}

ScreenKeys GpsUiModel::logViewKeys() const {
    switch (screen_) {
        case ScreenId::LogProperties: return LogPropertiesScreen::keys(*this);
        case ScreenId::LogPoint: return LogPointScreen{*this}.keys();
        case ScreenId::LogStatistics: return LogStatisticsScreen{data_.browse(), logMapAvailable(data_)}.keys();
        default: return {};
    }
}

void LogExportScreen::guide(const GpsUiModel& model, UiKeyGuide& guide) {
    guide.back = guide.back && model.data_.browse().export_job.phase != ExportPhase::Running;
    if (model.data_.browse().export_job.phase != ExportPhase::Selecting) return;
    guide.vertical = true;
    guide.up = model.selection_ > 0;
    guide.down = model.selection_ < 2;
}

void LogExportScreen::appendShortcuts(const GpsUiModel& model, UiShortcutGuide& row, bool accepting) {
    if (model.data_.browse().export_job.phase == ExportPhase::Selecting) {
        row.group();
        row.key(UiKey::Enter, accepting);
    }
}

void LogExportScreen::keyPressed(GpsUiModel& model, UiKey key) {
    const auto& view = model.data_.browse();
    if (key == UiKey::Escape) {
        if (view.export_job.phase != ExportPhase::Running)
            model.action(ActionKind::ChangeScreen, view.export_from_properties ? ScreenId::LogProperties : ScreenId::Logs);
        return;
    }
    if (view.export_job.phase != ExportPhase::Selecting) return;
    auto& selected = model.selection_;
    if (key == UiKey::Up && selected) { --selected; model.changed(); }
    else if (key == UiKey::Down && selected < 2) { ++selected; model.changed(); }
    else if (key == UiKey::Enter) model.browseAction(BrowseAction::StartExport, selected);
}

void GpsUiModel::browseAction(BrowseAction kind,uint32_t index) {
    action(ActionKind::Browse);
    action_.browse_action=kind; action_.browse_index=index; action_.browse_revision=data_.browse().revision;
}

}  // namespace geoputer
