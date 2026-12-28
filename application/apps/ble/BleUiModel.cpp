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
    if (data.recording.error == LogError::Io && data_.recording.error != LogError::Io && !PanelModel::resultError())
        showResultError("ログを保存できません","Could not save log",data.settings.language);
    if (data.clock.required || data.clock.phase != StartupPhase::Running) {
        updateClock(boot_clock_, data, rejected);
    } else if (acknowledged && (action_.kind == BleActionKind::SaveSetting ||
               action_.kind == BleActionKind::SaveBootMode || action_.kind == BleActionKind::SavePhy)) {
        editing_ = false;
        if (rejected) {
            showResultError("設定を保存できません", "Could not save settings", data.settings.language);
        } else {
            row_ = saved_row_;
            const bool mode_changed = action_.kind == BleActionKind::SaveBootMode &&
                                      data.boot_mode != data_.boot_mode && data.boot_mode != BootMode::BleRemote;
            const bool phy_changed = action_.kind == BleActionKind::SavePhy &&
                                     data.phy != data_.phy && data.phy != data.active_phy;
            if (mode_changed || phy_changed)
                showResult("再起動後に有効になります", "Takes effect after restart", data.settings.language,
                           ResultTone::Information);
        }
    } else if (rejected && action_.kind == BleActionKind::Exit) {
        showResultError("再起動の設定を保存できません", "Could not save restart settings", data.settings.language);
    } else if (rejected && action_.kind == BleActionKind::Restart) {
        showResultError("再起動できません", "Cannot restart", data.settings.language);
    } else if (rejected && action_.kind == BleActionKind::Logging) {
        showResultError("記録操作を実行できません","Logger operation unavailable",data.settings.language);
    } else if (rejected && action_.kind == BleActionKind::StartPairing) {
        showResultError("ペアリングを開始できません","Could not start pairing",data.settings.language);
    } else if (rejected && (action_.kind == BleActionKind::CancelPairing || action_.kind == BleActionKind::Disconnect)) {
        showResultError("接続を切断できません","Could not disconnect",data.settings.language);
    } else if (acknowledged && action_.kind == BleActionKind::ForgetPeer) {
        if (rejected) showResultError("登録を解除できません", "Could not remove pairing", data.settings.language);
        if (page_ == Page::Bonds && row_ && row_ >= data.bondCount())
            row_ = data.bondCount() ? data.bondCount()-1 : 0;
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
    if (data.clock.phase == StartupPhase::Running && !PanelModel::resultError()) {
        using Phase = ble::BleStack::Phase;
        if (data.ble.phase == Phase::Failed && data_.ble.phase != Phase::Failed) {
            showResultError("BLEを初期化できません", "Could not initialize BLE", data.settings.language);
        } else if (data.ble.pairing_timed_out && !data_.ble.pairing_timed_out) {
            showResult("受付時間が終了しました", "Pairing window ended", data.settings.language, ResultTone::Information);
        }
    }
    updateData(data, processed);
    updateDialogState();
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
    if (page_ == Page::Bluetooth) return BluetoothRows;
    if (page_ == Page::Bonds) return data_.bondCount();
    switch (settings_page_) {
        case SettingsPage::Root: return SettingsRootCount+1;
        case SettingsPage::System: return SettingsSystemCount;
        case SettingsPage::Operation: return OperationRowCount;
        default: return 0;
    }
}

bool BleUiModel::rowEnabled(unsigned row) const {
    if (page_ == Page::Bluetooth) {
        if (row == BluetoothForgetPeer)
            return data_.ble.connected && data_.ble.phase == ble::BleStack::Phase::Connected &&
                   data_.hasBond(data_.ble.peer);
        if (row == BluetoothBonds) return data_.bondCount() != 0;
        return false;
    }
    if (page_ == Page::Bonds) return row < data_.bondCount();
    if (settings_page_ == SettingsPage::Root) {
        if (row == BluetoothRootRow) return data_.ble.phase != ble::BleStack::Phase::Failed;
        const auto item = static_cast<SettingsRootItem>(row > BluetoothRootRow ? row-1 : row);
        return item == SettingsRootItem::Operation || item == SettingsRootItem::System ||
               item == SettingsRootItem::About || item == SettingsRootItem::Licenses;
    }
    if (settings_page_ == SettingsPage::System)
        return systemSettingChoices(row) || (row == SystemRestartRow && data_.recording.can_restart);
    return settings_page_ == SettingsPage::Operation &&
        (row == BleClockRow ? data_.recording.can_restart &&
         data_.choices[ClockModeChoice] == static_cast<uint8_t>(SystemClockMode::Manual) : bleSettingSupported(row));
}

void BleUiModel::updateDialogState() {
    if (dialog_.kind() == DialogKind::ExitBleMode || dialog_.kind() == DialogKind::RestartSystem) {
        dialog_.setActionEnabled(data_.recording.can_restart);
    } else if (dialog_.kind() == DialogKind::DisconnectBle) {
        if (!canDisconnect() || data_.ble.generation != confirmation_connection_) dialog_.close();
    } else if (dialog_.kind() == DialogKind::ForgetBlePeer) {
        const bool same_connected_peer = rowEnabled(BluetoothForgetPeer) && data_.ble.peer == confirmation_peer_;
        dialog_.setActionEnabled(page_ == Page::Bluetooth ? same_connected_peer : data_.hasBond(confirmation_peer_));
    } else if (dialog_.kind() == DialogKind::GpsControl) {
        const auto& log = data_.recording;
        if (log.state != log_dialog_state_ || log.session != log_dialog_session_) { dialog_.close(); return; }
        for (unsigned i=0; i<dialog_.choices(); ++i)
            dialog_.setChoiceEnabled(i, log.allowed(gpsControlAction(log_dialog_state_,i)));
    }
}

void BleUiModel::key(UiKey key) {
    if (transferActive() || pending()) return;
    if (!showingPasskey() && dismissResultError()) return;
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
    if (pairingMode() || showingPasskey()) {
        if (key == UiKey::Escape) {
            beginAction();
            action_.kind = BleActionKind::CancelPairing;
        }
        return;
    }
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
            } else if (kind == DialogKind::DisconnectBle) {
                action_.kind = BleActionKind::Disconnect;
                action_.connection = confirmation_connection_;
            } else if (kind == DialogKind::ForgetBlePeer) {
                action_.kind = BleActionKind::ForgetPeer;
                action_.peer = confirmation_peer_;
            } else {
                action_.kind = kind == DialogKind::RestartSystem ? BleActionKind::Restart : BleActionKind::Exit;
            }
        } else if (input != DialogInput::Ignored) requestRedraw();
    } else if (key == UiKey::GpsControl && page_ != Page::Clock && !data_.recording.stopping) {
        log_dialog_state_ = data_.recording.state;
        log_dialog_session_ = data_.recording.session;
        dialog_.openActions(DialogKind::GpsControl,gpsControlChoices(log_dialog_state_),gpsControlDefault(log_dialog_state_));
        updateDialogState();
        requestRedraw();
    } else if (page_ == Page::Clock) {
        clockKeyPressed(key);
    } else if (page_ == Page::Settings) {
        settingsKey(key);
    } else if (page_ == Page::Bluetooth || page_ == Page::Bonds) {
        bluetoothKey(key);
    } else if (key == UiKey::DeleteLog && canDisconnect()) {
        confirmation_connection_ = data_.ble.generation;
        dialog_.open(DialogKind::DisconnectBle);
        requestRedraw();
    } else if (key == UiKey::Enter && canPair()) {
        beginAction();
        action_.kind = BleActionKind::StartPairing;
    } else if (key == UiKey::OpenSettings) {
        page_ = Page::Settings;
        settings_page_ = SettingsPage::Root;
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
    const unsigned count = system ? systemSettingChoices(row_) :
                           operation && row_ < BleClockRow ? settingChoices(operationSettingIndex(row_)) : 0;
    if (direction && count > 1 && rowEnabled(row_)) {
        const auto original = !system ? data_.choices[row_] :
            row_ == SystemBootModeRow ? static_cast<uint8_t>(data_.boot_mode) : static_cast<uint8_t>(data_.phy);
        choice_ = nextSettingChoice(editing_ ? choice_ : original,count,key);
        editing_ = choice_ != original;
    } else if (key == UiKey::Escape) {
        if (editing_) editing_ = false;
        else if (settings_page_ == SettingsPage::Root) page_ = Page::Status;
        else {
            row_ = settings_page_ == SettingsPage::System ? settingsRootIndex(SettingsRootItem::System) :
                   settings_page_ == SettingsPage::About ? settingsRootIndex(SettingsRootItem::About)+1 :
                   settings_page_ == SettingsPage::Licenses ? settingsRootIndex(SettingsRootItem::Licenses)+1 : 0;
            settings_page_ = SettingsPage::Root;
        }
    } else if (next_row != row_ || key == UiKey::Enter) {
        if (editing_) {
            beginAction();
            if (!system) {
                action_.kind = BleActionKind::SaveSetting;
                action_.setting_row = row_;
                action_.choice = choice_;
            } else if (row_ == SystemBootModeRow) {
                action_.kind = BleActionKind::SaveBootMode;
                action_.mode = static_cast<BootMode>(choice_);
            } else {
                action_.kind = BleActionKind::SavePhy;
                action_.phy = static_cast<BlePhy>(choice_);
            }
            saved_row_ = next_row;
        } else if (next_row != row_) {
            row_ = next_row;
        } else if (rowEnabled(row_)) {
            if (settings_page_ == SettingsPage::Root) {
                if (row_ == BluetoothRootRow) {
                    page_ = Page::Bluetooth;
                    row_ = BluetoothForgetPeer;
                    requestRedraw();
                    return;
                }
                switch (static_cast<SettingsRootItem>(row_ > BluetoothRootRow ? row_-1 : row_)) {
                    case SettingsRootItem::Operation: settings_page_ = SettingsPage::Operation; break;
                    case SettingsRootItem::System: settings_page_ = SettingsPage::System; break;
                    case SettingsRootItem::About: settings_page_ = SettingsPage::About; break;
                    case SettingsRootItem::Licenses: settings_page_ = SettingsPage::Licenses; license_offset_ = 0; break;
                    default: break;
                }
                row_ = 0;
            } else if (operation && row_ == BleClockRow) openClock();
            else if (system && row_ == SystemRestartRow) dialog_.open(DialogKind::RestartSystem);
        }
    }
    requestRedraw();
}

void BleUiModel::bluetoothKey(UiKey key) {
    const bool bonds = page_ == Page::Bonds;
    auto next_row = row_;
    if (key == UiKey::Up && row_ > 0) --next_row;
    if (key == UiKey::Down && row_ + 1u < rows()) ++next_row;
    if (key == UiKey::Escape) {
        if (bonds) {
            page_ = Page::Bluetooth;
            row_ = BluetoothBonds;
        } else {
            page_ = Page::Settings;
            row_ = BluetoothRootRow;
        }
    } else if (next_row != row_) {
        row_ = next_row;
    } else if (key == UiKey::Enter && rowEnabled(row_)) {
        if (bonds || row_ == BluetoothForgetPeer) {
            confirmation_peer_ = bonds ? data_.bonds[row_] : data_.ble.peer;
            dialog_.open(DialogKind::ForgetBlePeer);
        } else if (row_ == BluetoothBonds) {
            page_ = Page::Bonds;
            row_ = 0;
        }
    } else return;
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
    if (resultError() || data_.clock.phase == StartupPhase::Hardware) return {};
    if (data_.clock.required) return boot_clock_.guide(!pending());
    if (data_.clock.phase != StartupPhase::Running) return {};
    UiShortcutGuide guide;
    if (pairingMode() || showingPasskey()) {
        if (!pending()) guide.key(UiKey::Escape);
        if (!showingPasskey()) guide.key(UiKey::ScreenOff);
        return guide;
    }
    if (confirming()) return dialog_.shortcutGuide(!pending(), screenOffAvailable());
    guide.key(UiKey::Escape, !pending());
    const bool clock = page_ == Page::Clock;
    if (clock && data_.clock.acquisition == ClockAcquireState::Waiting) return guide;
    guide.key(UiKey::ScreenOff, screenOffAvailable());
    if (!clock) guide.key(UiKey::GpsControl, !pending() && !data_.recording.stopping);
    if (page_ == Page::Status) {
        guide.group();
        guide.key(UiKey::OpenSettings, !pending());
        if (!pending() && (canPair() || canDisconnect())) {
            guide.group();
            guide.key(canDisconnect() ? UiKey::DeleteLog : UiKey::Enter);
        }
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
    if (page_ == Page::Bluetooth || page_ == Page::Bonds) {
        guide.key(UiKey::Enter, !pending() && rowEnabled(row_));
        return guide;
    }
    if (clock ? ClockEditor::editable(row_) :
        rowEnabled(row_) && ((settings_page_ == SettingsPage::Operation && row_ < BleClockRow) ||
                             (settings_page_ == SettingsPage::System && systemSettingChoices(row_)))) {
        guide.key(UiKey::Left, !pending());
        guide.key(UiKey::Right, !pending());
    }
    if (clock || editing_ || settings_page_ == SettingsPage::Root ||
        (settings_page_ == SettingsPage::Operation && row_ == BleClockRow) ||
        (settings_page_ == SettingsPage::System && row_ == SystemRestartRow)) {
        const bool enter = clock ? row_ + 1u < count ||
                                   (data_.clock.gps_choice && row_ == ClockEditor::GpsRow) ||
                                   (row_ == ClockEditor::TimeRow && editor_.field == 0) : rowEnabled(row_);
        guide.key(UiKey::Enter, !pending() && enter);
    }
    return guide;
}

} // namespace geoputer
