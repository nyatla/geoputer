#include "BleUi.h"
#include "../../utils/SystemClock.h"
#include "../../task/ui/SettingsNavigation.h"
#include "../../task/ui/GpsControls.h"

namespace geoputer {
namespace {
constexpr unsigned ClockModeChoice = BleClockRow - 1;
static_assert(bleSetting(ClockModeChoice) == SettingId::ClockMode);

bool sameClockInput(const ClockEditor& a, const ClockEditor& b) {
    return a.offset_hours == b.offset_hours && a.time.year == b.time.year &&
           a.time.month == b.time.month && a.time.day == b.time.day &&
           a.time.hour == b.time.hour && a.time.minute == b.time.minute;
}

}

void BleUiModel::update(const BleUiData& data, uint32_t processed, ActionResult result) {
    const bool acknowledged = pending() && action_.id == processed;
    const bool rejected = acknowledged && result == ActionResult::Rejected;
    if (data.recording.error == LogError::Io && data_.recording.error != LogError::Io && !resultError())
        showResultError("ログを保存できません","Could not save log",data.settings.language);
    if (data.clock.required || data.clock.phase != StartupPhase::Running) {
        updateClock(boot_clock_, data, rejected);
    } else if (acknowledged && action_.kind == BleActionKind::SaveSetting) {
        editing_ = false;
        if (rejected) showResultError("設定を保存できません", "Could not save settings", data.settings.language);
        else row_ = saved_row_;
    } else if (rejected && action_.kind == BleActionKind::Exit) {
        showResultError("再起動の設定を保存できません", "Could not save restart settings", data.settings.language);
    } else if (rejected && action_.kind == BleActionKind::Logging) {
        showResultError("記録操作を実行できません","Logger operation unavailable",data.settings.language);
    } else if (page_ == Page::Clock) {
        const auto language = data.settings.language;
        if (!data.recording.can_restart) {
            closeClock();
        } else if (rejected) {
            showResultError("時刻設定に失敗しました", "Could not set the clock", language);
        } else if (acknowledged && action_.clock.command == ModeClockCommand::SetLocal) {
            closeClock();
        } else if (data.clock.acquisition != data_.clock.acquisition) {
            switch (data.clock.acquisition) {
                case ClockAcquireState::Applied:
                    closeClock();
                    showResult("時刻を設定しました", "Clock set", language, ResultTone::Information);
                    break;
                case ClockAcquireState::TimedOut:
                    showResultError("GPS時刻を取得できません", "GPS time not received", language);
                    break;
                case ClockAcquireState::Unavailable:
                    showResultError("GPSを利用できません", "GPS unavailable", language);
                    break;
                case ClockAcquireState::TimeZoneError:
                    showResultError("タイムゾーンを保存できません", "Could not save time zone", language);
                    break;
                default: break;
            }
        }
    }
    updateData(data, processed);
    updateLogDialog();
}

void BleUiModel::tick(uint32_t now) {
    PanelModel::tick(now);
    if (data_.clock.required && boot_clock_.tick(now)) changed();
}

void BleUiModel::setBattery(int percent, bool charging, bool known) {
    PanelModel::setBattery(percent, charging, known);
    ShortLock::Guard guard(battery_lock_);
    battery_sample_ = battery();
}

BatteryStatus BleUiModel::batterySample() {
    ShortLock::Guard guard(battery_lock_);
    return battery_sample_;
}

unsigned BleUiModel::rows() const {
    switch (settings_page_) {
        case SettingsPage::Root: return SettingsRootCount;
        case SettingsPage::System: return SettingsSystemCount;
        case SettingsPage::Operation: return OperationRowCount;
        default: return 0;
    }
}

bool BleUiModel::rowEnabled(unsigned row) const {
    if (settings_page_ == SettingsPage::Root)
        return row == settingsRootIndex(SettingsRootItem::Operation) || row == settingsRootIndex(SettingsRootItem::System) ||
               row == settingsRootIndex(SettingsRootItem::About) || row == settingsRootIndex(SettingsRootItem::Licenses);
    if (settings_page_ == SettingsPage::System)
        return row == 0 || (row == 2 && mode_ != BootMode::BleRemote && data_.recording.can_restart);
    return settings_page_ == SettingsPage::Operation &&
        (row == BleClockRow ? data_.recording.can_restart &&
         data_.choices[ClockModeChoice] == static_cast<uint8_t>(SystemClockMode::Manual) : bleSettingSupported(row));
}

void BleUiModel::updateLogDialog() {
    if (dialog_.kind() == DialogKind::ExitBleMode) {
        dialog_.setActionEnabled(data_.recording.can_restart);
    } else if (dialog_.kind() == DialogKind::GpsControl) {
        const auto& log = data_.recording;
        if (log.state != log_dialog_state_ || log.session != log_dialog_session_) { dialog_.close(); return; }
        for (unsigned i=0; i<dialog_.choices(); ++i)
            dialog_.setChoiceEnabled(i, log.allowed(gpsControlAction(log_dialog_state_,i)));
    }
}

void BleUiModel::key(UiKey key) {
    if (showingPasskey() || dismissResultError() || pending()) return;
    if (key == UiKey::Back) key = UiKey::Escape;
    if (data_.clock.phase == StartupPhase::Hardware) return;
    if (data_.clock.required) {
        const auto command = clockKey(boot_clock_, key);
        if (command != ModeClockCommand::None) {
            beginAction();
            action_.kind = BleActionKind::Clock;
            action_.clock = boot_clock_.action(command);
        } else requestRedraw();
        return;
    }
    if (data_.clock.phase != StartupPhase::Running) return;
    if (confirming()) {
        const auto kind = dialog_.kind();
        const auto choice = dialog_.choice();
        const auto input = dialog_.keyPressed(key);
        if (input == DialogInput::Accepted) {
            beginAction();
            if (kind == DialogKind::GpsControl) {
                action_.kind = BleActionKind::Logging;
                action_.log_action = gpsControlAction(log_dialog_state_,choice);
                action_.log_session = action_.log_action == LogAction::Start ? 0 : log_dialog_session_;
            } else {
                action_.kind = BleActionKind::Exit;
                action_.mode = page_ == Page::Settings ? mode_ : BootMode::GpsLogger;
            }
        } else if (input != DialogInput::Ignored) requestRedraw();
    } else if (key == UiKey::GpsControl && page_ != Page::Clock && !data_.recording.stopping) {
        log_dialog_state_ = data_.recording.state;
        log_dialog_session_ = data_.recording.session;
        dialog_.openActions(DialogKind::GpsControl,gpsControlChoices(log_dialog_state_),gpsControlDefault(log_dialog_state_));
        updateLogDialog();
        requestRedraw();
    } else if (page_ == Page::Clock) {
        clockKeyPressed(key);
    } else if (page_ == Page::Settings) {
        settingsKey(key);
    } else if (key == UiKey::OpenSettings) {
        page_ = Page::Settings;
        settings_page_ = SettingsPage::Root;
        mode_ = BootMode::BleRemote;
        row_ = 0;
        requestRedraw();
    } else if (key == UiKey::Escape) {
        dialog_.open(DialogKind::ExitBleMode,data_.recording.can_restart);
        requestRedraw();
    }
}

void BleUiModel::settingsKey(UiKey key) {
    if (settings_page_ == SettingsPage::Licenses && key != UiKey::Escape) {
        license_offset_ = settingsLicenseTarget(license_offset_,key);
        requestRedraw();
        return;
    }
    const bool system = settings_page_ == SettingsPage::System;
    const bool operation = settings_page_ == SettingsPage::Operation;
    const bool direction = key == UiKey::Left || key == UiKey::Right;
    auto next_row = row_;
    if (key == UiKey::Up && row_ > 0) --next_row;
    if (key == UiKey::Down && row_ + 1u < rows()) ++next_row;
    if (direction && rowEnabled(row_) && ((operation && row_ < BleClockRow) || (system && row_ == 0))) {
        const auto original = system ? static_cast<uint8_t>(mode_) : data_.choices[row_];
        const auto count = system ? static_cast<unsigned>(BootMode::BleRemote)+1 : settingChoices(operationSettingIndex(row_));
        choice_ = nextSettingChoice(editing_ ? choice_ : original,count,key);
        editing_ = choice_ != original;
    } else if (key == UiKey::Escape) {
        if (editing_) editing_ = false;
        else if (settings_page_ == SettingsPage::Root) page_ = Page::Status;
        else {
            row_ = settings_page_ == SettingsPage::System ? settingsRootIndex(SettingsRootItem::System) :
                   settings_page_ == SettingsPage::About ? settingsRootIndex(SettingsRootItem::About) :
                   settings_page_ == SettingsPage::Licenses ? settingsRootIndex(SettingsRootItem::Licenses) : 0;
            settings_page_ = SettingsPage::Root;
        }
    } else if (next_row != row_ || key == UiKey::Enter) {
        if (editing_) {
            if (system) {
                mode_ = static_cast<BootMode>(choice_);
                editing_ = false;
                row_ = next_row;
            } else {
                beginAction();
                action_.kind = BleActionKind::SaveSetting;
                action_.setting_row = row_;
                action_.choice = choice_;
                saved_row_ = next_row;
            }
        } else if (next_row != row_) {
            row_ = next_row;
        } else if (rowEnabled(row_)) {
            if (settings_page_ == SettingsPage::Root) {
                switch (static_cast<SettingsRootItem>(row_)) {
                    case SettingsRootItem::Operation: settings_page_ = SettingsPage::Operation; break;
                    case SettingsRootItem::System: settings_page_ = SettingsPage::System; mode_ = BootMode::BleRemote; break;
                    case SettingsRootItem::About: settings_page_ = SettingsPage::About; break;
                    case SettingsRootItem::Licenses: settings_page_ = SettingsPage::Licenses; license_offset_ = 0; break;
                    default: break;
                }
                row_ = 0;
            } else if (operation && row_ == BleClockRow) openClock();
            else if (system && row_ == 2) dialog_.open(DialogKind::ExitBleMode);
        }
    }
    requestRedraw();
}

void BleUiModel::openClock() {
    editor_ = {};
    uint64_t utc = 0;
    LocalDateTime local{};
    editor_.offset_hours = data_.clock.offset_hours;
    if (data_.clock.hint_valid) {
        editor_.time = data_.clock.hint;
    } else if (systemClockUtcNow(utc) && localDateTime(utc, editor_.offset_hours, local) &&
               local.year >= 1980 && local.year <= 2107) {
        editor_.time = {static_cast<uint16_t>(local.year), static_cast<uint8_t>(local.month),
                        static_cast<uint8_t>(local.day), static_cast<uint8_t>(local.hour),
                        static_cast<uint8_t>(local.minute)};
    } else {
        editor_.time = ClockEditor::buildDate();
    }
    initial_clock_ = editor_;
    page_ = Page::Clock;
    row_ = ClockEditor::TimeZoneRow;
}

void BleUiModel::closeClock() {
    page_ = Page::Settings;
    row_ = BleClockRow;
    requestRedraw();
}

void BleUiModel::clockAction(ModeClockCommand command) {
    beginAction();
    action_.kind = BleActionKind::Clock;
    action_.clock = {editor_.time, editor_.offset_hours, command};
}

void BleUiModel::clockKeyPressed(UiKey key) {
    if (data_.clock.acquisition == ClockAcquireState::Waiting) {
        if (key == UiKey::Escape) clockAction(ModeClockCommand::CancelGps);
        return;
    }
    if (key == UiKey::Escape) {
        if (sameClockInput(editor_, initial_clock_)) closeClock();
        else clockAction(ModeClockCommand::SetLocal);
        return;
    }
    switch (editor_.key(key, row_, data_.clock.gps_choice, false)) {
        case ClockEditResult::Changed: requestRedraw(); break;
        case ClockEditResult::GetGpsTime: clockAction(ModeClockCommand::AcquireGps); break;
        default: break;
    }
}

UiShortcutGuide BleUiModel::shortcutGuide() const {
    if (showingPasskey() || resultError() || data_.clock.phase == StartupPhase::Hardware) return {};
    if (data_.clock.required) return boot_clock_.guide(!pending());
    if (data_.clock.phase != StartupPhase::Running) return {};
    if (confirming()) return dialog_.shortcutGuide(!pending());
    UiShortcutGuide guide;
    guide.key(UiKey::Escape, !pending());
    const bool clock = page_ == Page::Clock;
    if (clock && data_.clock.acquisition == ClockAcquireState::Waiting) return guide;
    guide.key(UiKey::ScreenOff, screenOffAvailable());
    if (!clock) guide.key(UiKey::GpsControl, !pending() && !data_.recording.stopping);
    if (page_ == Page::Status) {
        guide.group();
        guide.key(UiKey::OpenSettings, !pending());
        return guide;
    }
    if (!clock && settings_page_ == SettingsPage::About) return guide;
    guide.group();
    if (!clock && settings_page_ == SettingsPage::Licenses) {
        for (const auto key : {UiKey::Up,UiKey::Down,UiKey::Left,UiKey::Right})
            guide.key(key,settingsLicenseTarget(license_offset_,key) != license_offset_);
        return guide;
    }
    const unsigned count = clock ? ClockEditor::rowCount(data_.clock.gps_choice, false) : rows();
    guide.key(UiKey::Up, !pending() && row_ > 0);
    guide.key(UiKey::Down, !pending() && row_ + 1u < count);
    if (clock ? ClockEditor::editable(row_) :
        rowEnabled(row_) && ((settings_page_ == SettingsPage::Operation && row_ < BleClockRow) ||
                             (settings_page_ == SettingsPage::System && row_ == 0))) {
        guide.key(UiKey::Left, !pending());
        guide.key(UiKey::Right, !pending());
    }
    if (clock || editing_ || settings_page_ == SettingsPage::Root ||
        (settings_page_ == SettingsPage::Operation && row_ == BleClockRow) ||
        (settings_page_ == SettingsPage::System && row_ == 2)) {
        const bool enter = clock ? row_ + 1u < count ||
                                   (data_.clock.gps_choice && row_ == ClockEditor::GpsRow) ||
                                   (row_ == ClockEditor::TimeRow && editor_.field == 0) : rowEnabled(row_);
        guide.key(UiKey::Enter, !pending() && enter);
    }
    return guide;
}

} // namespace geoputer
