#include "GpsUiModel.h"
#include "GpsUiScreens.h"
#include "AlarmText.h"
#include "PlacePresentation.h"
#include "LicenseText.h"
#include "SettingsLayout.h"
#include "ScreenNavigation.h"
#include "GpsControls.h"
#include "DatasetPresentation.h"
#include "SettingsAvailability.h"
#include "../storage/dataset/DatasetReadMemory.h"
#include <cstring>
#include <cmath>
#include <algorithm>

namespace geoputer {

static bool switchingMode(const UiData& data) {
    return data.storage.busy && (data.storage.operation == StorageOperation::EnterUsbMode ||
                                 data.storage.operation == StorageOperation::EnterWifiMode);
}

OperationStatus GpsUiModel::setScreen(const SetUiScreen& command) {
    if (!command.data.state) return OperationStatus::InvalidRequest;
    if (command.screen != ScreenId::LivePlace && command.screen != ScreenId::Settings && command.screen != ScreenId::Boot && command.screen != ScreenId::Menu && command.screen != ScreenId::Map && command.screen != ScreenId::GpsLogger && !isLogBrowser(command.screen)) {
        return OperationStatus::InvalidRequest;
    }
    if (command.generation <= generation_) return OperationStatus::StaleContent;
    // Switching screens cannot silently erase an unprocessed confirmed action.
    if (action_.kind != ActionKind::None && (command.processed_action_id != action_.action_id || command.action_result == ActionResult::None)) {
        return OperationStatus::InvalidRequest;
    }
    acknowledge(command.processed_action_id, command.action_result);
    if (screen_ == ScreenId::Boot || command.screen == ScreenId::Boot) last_input_ms_ = 0;
    dataset_owned_=dataset_publishable_=false;
    screen_resources_.enter(screenGroup(command.screen));
    screen_ = command.screen;
    mode_ = command.mode;
    generation_ = command.generation;
    copyData(command.data);
    screen_resources_.settings.clock_gate=command.clock_required;
    if (command.screen==ScreenId::Settings && command.clock_required) {
        if (data_.settings.clock_mode==SystemClockMode::Manual) openClockInput(ClockInputSource::Startup);
        else screen_resources_.settings.page=SettingsPage::ClockWait;
    }
    selection_ = command.screen==ScreenId::Logs ? command.data.browse().selected : 0;
    dialog_.close();
    redraw_ = true;
    if (early_maintenance_key_) {
        early_maintenance_key_ = false;
        if (screen_ == ScreenId::Boot) action(ActionKind::Maintenance, ScreenId::Settings);
    }
    updateScreenName();
    return OperationStatus::Ok;
}

OperationStatus GpsUiModel::updateContent(const UpdateUiContent& command) {
    if (!command.data.state) return OperationStatus::InvalidRequest;
    if (command.generation != generation_ || command.data.state->revision < data_.revision) {
        return OperationStatus::StaleContent;
    }
    const bool gps_clock_applied=screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::Clock &&
        data_.clock_acquire==ClockAcquireState::Waiting && command.data.state->clock_acquire==ClockAcquireState::Applied;
    copyData(command.data);
    if(gps_clock_applied && !screen_resources_.settings.clock_gate) {
        screen_resources_.settings.page=SettingsPage::Operation;
        screen_resources_.settings.clock_prompt=false;
        selection_=OperationRowCount-1;
    }
    mode_ = command.mode;
    acknowledge(command.processed_action_id, command.action_result);
    redraw_ = true;
    updateScreenName();
    return OperationStatus::Ok;
}

void GpsUiModel::copyData(const UiFrame& frame) {
    const auto& data = *frame.state;
    const auto previous_sd = data_.storage.sd;
    const auto previous_rg = data_.storage.rg;
    if (newerRevision(data.storage.sd.revision, previous_sd.revision) && (!sd_seen_ || data.storage.sd.access_id != previous_sd.access_id)) {
        access_started_ms_ = last_tick_ms_; sd_seen_ = true;
    }
    if(data.storage.dataset_failure.revision!=data_.storage.dataset_failure.revision)
        dataset_notice_started_ms_=last_tick_ms_;
    const auto old_browse=data_.browse().revision;
    const auto old_dataset_revision=data_.datasets().revision;

    // Invalidate the visible image while keeping any loan until Storage returns it.
    if(data.dataset.generation!=data_.dataset.generation ||
       (data_.dataset.state==PlaceState::Ready && data.dataset.state!=PlaceState::Ready) ||
       (showingMap(screen_,data_) && viewingLogPoint(screen_) && !frame.browse().map_mode))screen_resources_.map.clear();
    static_cast<UiState&>(data_) = data;
    if (frame.place_text) {
        static_cast<UiPlaceText&>(data_) = *frame.place_text;
        for (auto& line : data_.place) line[sizeof(line) - 1] = '\0';
        data_.place_has_text = hasPlace(data_);
    } else if (!data.place_has_text) {
        for (auto& line : data_.place) line[0] = '\0';
    }
    if (!dataset_owned_ || screen_!=ScreenId::Settings || !data_.hasDatasets()) {
        if (frame.logs) data_.editBrowse() = *frame.logs;
        else if (frame.datasets && screen_==ScreenId::Settings) data_.editDatasets() = *frame.datasets;
        else data_.clearPage();
    }
    clock_.setOffsetHours(data_.settings.utc_offset_hours);
    updateMapCursor();
    // Activity is global; an older job snapshot cannot roll it back.
    if (newerRevision(previous_sd.revision, data_.storage.sd.revision)) data_.storage.sd = previous_sd;
    if (newerRevision(previous_rg.revision, data_.storage.rg.revision)) data_.storage.rg = previous_rg;
    if (data_.hasBrowse()) {
        auto& browse=data_.editBrowse();
        for(auto& name:browse.names) name[LogNameBytes-1]='\0';
        browse.name[LogNameBytes-1]='\0';
    }

    if(screen_==ScreenId::Logs && !data_.browse().loading && data_.browse().revision!=old_browse) {
        selection_=data_.browse().selected;
        dialog_.close(); // A refreshed list invalidates the previously shown target.
    }
    if(old_dataset_revision!=data_.datasets().revision && !data_.datasets().loading)datasetChanged();
    if(screen_==ScreenId::Boot) {
        const auto prompt=data_.boot.setup_prompt;
        const auto expected=prompt==BootSetupPrompt::Format?DialogKind::BootFormat:
                            prompt==BootSetupPrompt::Directories?DialogKind::BootDirectories:DialogKind::None;
        if(expected==DialogKind::None && (dialog_.kind()==DialogKind::BootFormat || dialog_.kind()==DialogKind::BootDirectories))dialog_.close();
        else if(expected!=DialogKind::None && dialog_.kind()!=expected)dialog_.open(expected);
    }
    updateDialogState();
    data_.message[sizeof(data_.message) - 1] = '\0';
}

void GpsUiModel::updateDialogState() {
    if (dialog_.kind() == DialogKind::DeleteLog)
        dialog_.setActionEnabled(canDeleteLog());
    if (dialog_.kind() == DialogKind::EnterUsbMode || dialog_.kind()==DialogKind::EnterWifiMode) dialog_.setActionEnabled(screen_resources_.settings.usb_mode && usbEntryAllowed(data_));
    if (dialog_.kind() == DialogKind::ClearDataset || dialog_.kind() == DialogKind::RebuildIndex || dialog_.kind() == DialogKind::VerifyIndex)
        dialog_.setActionEnabled(data_.datasets().purpose==screen_resources_.settings.dataset.purpose && selection_<data_.datasets().count &&
            data_.datasets().rows[selection_].id==screen_resources_.settings.dataset.dialog_id && datasetRowBlock(data_,selection_)==DatasetError::None);
    if (dialog_.kind() == DialogKind::GpsControl) {
        if (gps_dialog_state_ != data_.recording.state) dialog_.close();
        else for (unsigned i = 0; i < dialog_.choices(); ++i)
            dialog_.setChoiceEnabled(i, gpsControlAllowed(data_, gpsControlAction(gps_dialog_state_, i)));
    }
}

void GpsUiModel::acknowledge(uint32_t action_id, ActionResult result) {
    if (action_.kind != ActionKind::None && action_id == action_.action_id && result != ActionResult::None) {
        if (action_.kind==ActionKind::AcquireGpsClock && result==ActionResult::Rejected)
            screen_resources_.settings.clock_attempted=false;
        if (action_.kind==ActionKind::SetClock && result==ActionResult::Applied &&
            screen_resources_.settings.page==SettingsPage::Clock &&
            !screen_resources_.settings.clock_gate) {
            screen_resources_.settings.page=SettingsPage::Operation;
            selection_=OperationRowCount-1;
            changed();
        }
        if (action_.kind==ActionKind::CancelGpsClock && result==ActionResult::Applied &&
            screen_resources_.settings.page==SettingsPage::Clock) {
            auto& edit=screen_resources_.settings;
            edit.page=edit.clock_gps_fallback?SettingsPage::ClockWait:
                edit.clock_gate?SettingsPage::Clock:edit.clock_prompt?SettingsPage::Root:SettingsPage::Operation;
            edit.clock_prompt=false;
            selection_=edit.page==SettingsPage::Clock?3:
                edit.page==SettingsPage::Root?0:OperationRowCount-1;
            changed();
        }
        action_ = {};
    }
}

void GpsUiModel::changed() {
    updateScreenName();
    ++revision_;
    notification_pending_ = true;
    redraw_ = true;
}

UiKeyGuide GpsUiModel::keyGuide() const {
    UiKeyGuide guide;
    guide.accepting=action_.kind==ActionKind::None && !switchingMode(data_) &&
        !(isLogBrowser(screen_) && data_.browse().deleting);

    guide.root=!data_.boot.maintenance && isScreenRoot(screen_,screen_resources_.settings.page) && !screen_resources_.settings.editing && !screen_resources_.settings.card_info &&
        !(screen_==ScreenId::Settings && screen_resources_.settings.clock_gate && !clock_.known());
    guide.system=!data_.boot.maintenance && screen_!=ScreenId::LogExport &&
        !(screen_==ScreenId::Settings && screen_resources_.settings.clock_gate);
    const bool dataset_page=screen_==ScreenId::Settings && isDatasetSettingsPage(screen_resources_.settings.page);
    const bool dataset_wait=dataset_page && data_.datasets().applying;
    if(dataset_wait)guide.system=false;
    guide.back=guide.accepting && !dataset_wait &&
        !(screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::DatasetIndex && data_.storage.busy);
    if(screen_==ScreenId::Settings && screen_resources_.settings.clock_gate &&
       screen_resources_.settings.page==SettingsPage::Clock &&
       !screen_resources_.settings.clock_gps_fallback)guide.back=false;
    switch (screen_) {
        case ScreenId::LogExport: LogExportScreen::guide(*this, guide); break;
        case ScreenId::Logs: LogListScreen::guide(*this, guide); break;
        case ScreenId::Menu: MenuScreen::guide(*this, guide); break;
        case ScreenId::Map: MapScreen::guide(*this, guide); break;
        case ScreenId::Settings: SettingsScreen::guide(*this, guide); break;
        default: break;
    }
    if (!guide.accepting) guide.up=guide.down=guide.left=guide.right=guide.remove=guide.zoom_in=guide.zoom_out=false;
    return guide;
}

UiKey GpsUiModel::nextNumericKey(const UiKeyGuide& guide) const {
    if (mode_ != DisplayMode::View || dialog_.active() || !guide.accepting || !guide.system || !guide.root)
        return UiKey::Other;
    for (unsigned i = 0; i < MenuCount; ++i)
        if (MenuScreens[i].screen == screen_) return MenuScreens[(i + 1) % MenuCount].key;
    return MenuScreens[0].key; // MENU itself is not a numeric destination.
}

UiShortcutGuide GpsUiModel::shortcutGuide() const {
    UiShortcutGuide row;
    if(mode_==DisplayMode::Background)return row;
    const auto guide=keyGuide();
    const auto active=guide.accepting;
    if(dialog_.active()) {
        row.key(UiKey::Escape,active);row.group();
        row.key(UiKey::Enter, active && dialog_.choiceEnabled(dialog_.choice()));
        bool left=false,right=false;
        for(unsigned i=0;i<dialog_.choices();++i)if(dialog_.choiceEnabled(i)) {
            left|=i<dialog_.choice();right|=i>dialog_.choice();
        }
        row.key(UiKey::Left,active && left);row.key(UiKey::Right,active && right);return row;
    }
    if (screen_ == ScreenId::Boot) {
        BootScreen::appendShortcuts(*this, row, active);
        return row;
    }
    if(screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::ClockWait) {
        row.key(UiKey::Escape,active);return row;
    }
    if(screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::Clock &&
       data_.clock_acquire==ClockAcquireState::Waiting) {row.key(UiKey::Escape,active);return row;}


    // Global shortcuts always precede numeric destinations and local operations.
    row.key(UiKey::Escape,guide.back);
    if(guide.system) {
        row.key(UiKey::ScreenOff,active);
        if(!(screen_==ScreenId::Settings &&
             (screen_resources_.settings.page==SettingsPage::Clock ||
              (screen_resources_.settings.clock_gate && !clock_.known()))))
            row.key(UiKey::GpsControl,active);
    }
    if (guide.root) {
        row.group();
        for (const auto& item : MenuScreens) row.key(item.key, active, item.screen == screen_);
    }
    if (isLogViewScreen(screen_)) {
        logViewKeys().appendTo(row, active);
        return row;
    }
    switch (screen_) {
        case ScreenId::Logs: LogListScreen::appendShortcuts(*this, row, guide); break;
        case ScreenId::LogExport: LogExportScreen::appendShortcuts(*this, row, active); break;
        case ScreenId::Settings:
            row.group();
            SettingsScreen::appendEnter(*this, row, active);
            break;
        case ScreenId::Map:
            row.group();
            row.key(UiKey::ZoomIn, guide.zoom_in);
            row.key(UiKey::ZoomOut, guide.zoom_out);
            break;
        case ScreenId::GpsLogger:
        case ScreenId::Menu:
            row.group();
            row.key(UiKey::Enter, active);
            break;
        default: break;
    }
    if(guide.horizontal) {row.key(UiKey::Left,guide.left);row.key(UiKey::Right,guide.right);}
    if(guide.vertical) {row.key(UiKey::Up,guide.up);row.key(UiKey::Down,guide.down);}
    return row;
}

void GpsUiModel::keyPressed(UiKey key, uint32_t now_ms) {
    last_input_ms_ = now_ms;
    // Physical Del remains Back/Cancel, but cannot select maintenance.
    const bool maintenance_key = key == UiKey::Escape;
    if (key == UiKey::Back) key = UiKey::Escape;
    if(screen_==ScreenId::LogExport && data_.browse().export_job.phase==ExportPhase::Running)return;
    if (generation_ == 0) {
        if (maintenance_key) early_maintenance_key_ = true;
        return;
    }
    if (action_.kind != ActionKind::None || switchingMode(data_)) return;
    if(screen_==ScreenId::Settings && isDatasetSettingsPage(screen_resources_.settings.page) &&
       data_.datasets().applying)return;
    if (screen_ == ScreenId::Boot) {
        BootScreen::keyPressed(*this, key, maintenance_key);
        return;
    }
    if(screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::ClockWait) {
        GpsClockScreen::keyPressed(*this, key);
        return;
    }
    if (mode_ == DisplayMode::Background) { action(ActionKind::Wake); return; }
    if (dialog_.active()) {
        updateDialogState();
        if (!dialog_.active()) { changed(); return; }
        const auto kind = dialog_.kind();
        const auto choice = dialog_.choice();
        const auto result = dialog_.keyPressed(key);
        if (kind == DialogKind::GpsControl && result == DialogInput::Accepted) {
            const auto operation = gpsControlAction(gps_dialog_state_, choice);
            if (gps_dialog_state_ == data_.recording.state && gpsControlAllowed(data_, operation)) {
                action(ActionKind::Logging); action_.log_action = operation; action_.confirmed = true;
            } else changed();
            return;
        }
        if (result == DialogInput::Accepted) acceptDialog(kind);
        else if (result != DialogInput::Ignored) changed();
        return; // A modal owns all keys, including screen shortcuts.
    }
    if(screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::Clock &&
       data_.clock_acquire==ClockAcquireState::Waiting) {
        GpsClockScreen::keyPressed(*this, key);
        return;
    }

    if(screen_==ScreenId::Settings && key==UiKey::GpsControl &&
       (screen_resources_.settings.page==SettingsPage::Clock ||
        (screen_resources_.settings.clock_gate && !clock_.known())))return;
    if(screen_==ScreenId::Settings && screen_resources_.settings.clock_gate &&
       key==UiKey::ScreenOff)return;


    if (isLogBrowser(screen_) && data_.browse().deleting) return;
    if (!data_.boot.maintenance) {
        if (key == UiKey::ScreenOff && screen_!=ScreenId::LogExport) { action(ActionKind::Sleep); return; }
        if (key == UiKey::GpsControl && screen_!=ScreenId::LogExport) {
            if(viewingLogPoint(screen_) && data_.browse().playing) {
                data_.editBrowse().playing=false;browseAction(BrowseAction::PausePlayback);
            }
            openGpsControls(); return; }
    }
    if (isLogViewScreen(screen_)) {
        if (key == UiKey::Tab && data_.boot.maintenance) return;
        const auto command = logScreenKey(logViewKeys(), key);
        switch (command.action) {
            case ActionKind::Browse: browseAction(command.browse, command.argument); break;
            case ActionKind::ChangeScreen: action(command.action, static_cast<ScreenId>(command.argument)); break;
            case ActionKind::MapScale:
                action(command.action);
                action_.map_scale = static_cast<uint8_t>(command.argument);
                break;
            default: break;
        }
        return;
    }
    const auto guide = keyGuide();
    if (key == UiKey::Tab) {
        key = nextNumericKey(guide);
        if (key == UiKey::Other) return;
    }
    if (!guide.allowsKey(key)) return;
    if (!data_.boot.maintenance && isScreenRoot(screen_, screen_resources_.settings.page) && !screen_resources_.settings.editing && !screen_resources_.settings.card_info) {
        if (screen_ == ScreenId::Menu && MenuScreen::keyPressed(*this, key)) return;
        if(key==UiKey::Escape) {
            if(screen_==ScreenId::Settings && screen_resources_.settings.clock_gate && !clock_.known()) {
                if(data_.settings.clock_mode==SystemClockMode::Manual)openClockInput(ClockInputSource::Startup);
                else {screen_resources_.settings.page=SettingsPage::ClockWait;selection_=0;changed();}
                return;
            }
            // Only LIVE opens the selector. Del has no Back destination on LIVE.
            if(screen_!=ScreenId::LivePlace || maintenance_key)
                action(ActionKind::ChangeScreen,screen_==ScreenId::LivePlace?ScreenId::Menu:ScreenId::LivePlace);
            return;
        }
        ScreenId target;
        if(screenShortcut(key,target)) {
            if(screen_==ScreenId::Settings && screen_resources_.settings.clock_gate && !clock_.known())return;
            if(target!=screen_)action(ActionKind::ChangeScreen,target);
            return;
        }
    }
    switch (screen_) {
        case ScreenId::Map: MapScreen::keyPressed(*this, key); break;
        case ScreenId::GpsLogger: GpsLoggerScreen::keyPressed(*this, key); break;
        case ScreenId::Logs: LogListScreen::keyPressed(*this, key); break;
        case ScreenId::LogExport: LogExportScreen::keyPressed(*this, key); break;
        case ScreenId::Settings: SettingsScreen::keyPressed(*this, key); break;
        default: break;
    }
}

void GpsUiModel::acceptDialog(DialogKind kind) {
    switch (kind) {
    case DialogKind::RegenerateWifi: case DialogKind::ExitUsbMode: case DialogKind::ExitWifiMode: case DialogKind::DisconnectUsbForExport: break;
        case DialogKind::RestartLogger:
            action(ActionKind::RestartLogger); action_.confirmed = true; break;
        case DialogKind::DeleteLog:
            browseAction(BrowseAction::Delete, selection_);
            break;
        case DialogKind::FormatSd:
            action(ActionKind::Storage); action_.storage_operation = StorageOperation::Format;
            break;
        case DialogKind::ResetSettings:
            action(ActionKind::ResetSettings); action_.settings = defaultSettings();
            break;
        case DialogKind::EnterWifiMode:
            action(ActionKind::Storage);
            action_.storage_operation=StorageOperation::EnterWifiMode;
            break;
        case DialogKind::EnterUsbMode:
            action(ActionKind::Storage);
            action_.storage_operation = StorageOperation::EnterUsbMode;
            break;
        case DialogKind::ClearDataset:
            datasetAction(DatasetAction::Clear);break;
        case DialogKind::RebuildIndex:case DialogKind::VerifyIndex:
            datasetAction(kind==DialogKind::RebuildIndex?DatasetAction::RebuildIndex:DatasetAction::VerifyIndex,selection_);
            screen_resources_.settings.page=SettingsPage::DatasetIndex;changed();break;
        case DialogKind::GpsControl: case DialogKind::BootFormat: case DialogKind::BootDirectories:
        case DialogKind::None: return;
    }
    action_.confirmed = true;
}

void GpsUiModel::action(ActionKind kind, ScreenId target) {
    if (++next_action_id_ == 0) ++next_action_id_;
    action_ = {};
    action_.kind = kind; action_.action_id = next_action_id_;
    action_.screen_generation = generation_; action_.target = target;
    changed();
}

void GpsUiModel::updateScreenName() {
    if(!generation_)return;
    const uint16_t key=uint16_t(screen_);
    if(key==screen_name_key_)return;
    screen_name_key_=key;screen_name_started_ms_=last_tick_ms_;
    screen_name_active_=hasScreenName(screen_) && mode_==DisplayMode::View;
    redraw_=true;
}

void GpsUiModel::setClockUtc(bool known, uint64_t utc_epoch_ms) {
    const auto previous_second = clock_.secondsLocal();
    clock_.setUtc(known, utc_epoch_ms);
    if (hasRuntimeHeader(screen_) && mode_ == DisplayMode::View && clock_.secondsLocal() != previous_second) redraw_ = true;
}

void GpsUiModel::tick(uint32_t now_ms) {
    updateScreenName();
    const bool was_screen_name=screenNameVisible();
    const bool was_lit = sdAccessLit();
    const bool was_dataset_notice=datasetFailureVisible();
    last_tick_ms_ = now_ms;
    if(screen_name_active_ && now_ms-screen_name_started_ms_>=ScreenNameMs)screen_name_active_=false;
    if(was_screen_name!=screenNameVisible())redraw_=true;
    // Start the visible interval when Live Place can actually show the notice.
    if(screen_!=ScreenId::LivePlace || mode_==DisplayMode::Background) dataset_notice_started_ms_=now_ms;
    if(was_dataset_notice!=datasetFailureVisible())redraw_=true;
    if (sdAccessLit() != was_lit) redraw_ = true;
    // Keep a requested scan visible; the inactivity interval starts at completion.
    // Explicit S still enters Background through the normal key handler.
    if((screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::ClockWait) ||
       (screen_==ScreenId::Settings && screen_resources_.settings.page==SettingsPage::Clock &&
        data_.clock_acquire==ClockAcquireState::Waiting) ||
       (screen_==ScreenId::LogStatistics && data_.browse().loading) ||
       (screen_==ScreenId::LogExport && data_.browse().export_job.phase==ExportPhase::Running)) {last_input_ms_=now_ms;return;}
    if (screen_ == ScreenId::Boot || switchingMode(data_) || data_.datasets().applying || (screen_==ScreenId::Logs && data_.browse().deleting)) return;
    if (data_.message[0] && now_ms - data_.message_at_ms >= 3000u) {
        data_.message[0] = '\0';
        redraw_ = true;  // Local toast expiry does not notify App.
    }
    if (!last_input_ms_) last_input_ms_ = now_ms;
    if (data_.boot.maintenance || mode_ != DisplayMode::View || generation_ == 0 || action_.kind != ActionKind::None || !validSettings(data_.settings)) return;
    const auto timeout = ScreenTimeouts[data_.settings.screen_timeout];
    if (timeout && now_ms - last_input_ms_ >= timeout * 1000u) {
        screen_resources_.settings.editing = false; dialog_.close();
        action(ActionKind::Sleep);
    }
}

UiSnapshot GpsUiModel::snapshot() const {
    return {screen_, generation_, revision_, last_input_ms_, selection_, action_, screen_resources_.settings.page};
}

bool GpsUiModel::takeRedraw() {
    updateScreenName();
    const bool value = redraw_;
    redraw_ = false;
    return value;
}

}  // namespace geoputer
