#pragma once

#include "BleStack.h"
#include "BleLogTypes.h"
#include "../../BootMode.h"
#include "../common/PanelChannels.h"
#include "../common/PanelModel.h"
#include "../../task/gps/GpsTypes.h"
#include "../../task/ui/GpsUiTypes.h"
#include "../../task/ui/UiFrameBuffer.h"
#include "../../utils/Task.h"

namespace geoputer {

inline constexpr uint8_t BleClockRow = OperationRowCount - 1;
constexpr SettingId bleSetting(unsigned row) { return OperationSettings[row]; }
constexpr bool bleSettingSupported(unsigned row) { return row < BleClockRow && bleSetting(row) != SettingId::PowerSaving; }

struct BleRecordingUi {
    uint32_t session = 0;
    RecordingState state = RecordingState::Stopped;
    uint8_t actions = 0;
    LogError error = LogError::None;
    bool can_restart = true;
    bool stopping = false;
    bool allowed(LogAction action) const { return actions & (1u << unsigned(action)); }
};

struct BleUiState {
    ble::BleStack::Phase phase = ble::BleStack::Phase::Starting;
    GpsReception gps = GpsReception::Waiting;
    uint32_t passkey = ble::NoPasskey;
    bool subscribed = false;
};
struct BleUiData {
    struct { SdAccessSnapshot sd{}; CardState card = CardState::Unknown; } storage;
    PanelSettings settings{};
    ModeClockView clock{};
    BleUiState ble{};
    BleRecordingUi recording{};
    uint8_t choices[BleClockRow]{};
};
enum class BleActionKind : uint8_t { None, Exit, Clock, SaveSetting, Logging };
struct BleAction {
    BleActionKind kind = BleActionKind::None;
    BootMode mode = BootMode::GpsLogger;
    uint8_t setting_row = 0;
    uint8_t choice = 0;
    uint32_t id = 0;
    ModeClockAction clock{};
    LogAction log_action = LogAction::Start;
    uint32_t log_session = 0;
};
using BleChannels = PanelChannels<BleUiData,BleAction,BleAction,BleUiState>;

class BleUiModel final : public PanelModel<BleUiData,BleAction> {
public:
    enum class Page : uint8_t { Status, Settings, Clock };
    void update(const BleUiData& data, uint32_t processed, ActionResult result);
    void tick(uint32_t now);
    void key(UiKey key);
    void setBattery(int percent, bool charging, bool known);
    BatteryStatus batterySample();
    bool needsBatteryWhileScreenOff() const { return data_.ble.phase == ble::BleStack::Phase::Connected; }
    bool showingPasskey() const {
        return data_.ble.phase == ble::BleStack::Phase::Pairing && data_.ble.passkey != ble::NoPasskey;
    }
    bool handleScreenPower(bool any_key, bool screen_off_pressed) {
        return PanelModel::handleScreenPower(any_key, screen_off_pressed && !showingPasskey());
    }
    bool canAutoDim() const { return data_.ble.phase == ble::BleStack::Phase::Advertising; }
    uint8_t brightness() const { return data_.settings.brightness; }
    const ClockEntryModel& clockEntry() const { return boot_clock_; }
    Page page() const { return page_; }
    uint8_t row() const { return row_; }
    SettingsPage settingsPage() const { return settings_page_; }
    uint32_t licenseOffset() const { return license_offset_; }
    unsigned rows() const;
    bool rowEnabled(unsigned row) const;
    bool editing(unsigned row) const { return editing_ && row == row_; }
    uint8_t choice(unsigned row) const { return editing(row) ? choice_ : data_.choices[row]; }
    BootMode mode() const { return mode_; }
    BootMode shownMode() const { return editing(0) ? static_cast<BootMode>(choice_) : mode_; }
    const ClockEditor& editor() const { return editor_; }
    UiShortcutGuide shortcutGuide() const;
private:
    void settingsKey(UiKey key);
    void clockKeyPressed(UiKey key);
    void openClock();
    void closeClock();
    void clockAction(ModeClockCommand command);
    void updateLogDialog();

    ClockEntryModel boot_clock_{};
    ClockEditor editor_{}, initial_clock_{};
    Page page_ = Page::Status;
    SettingsPage settings_page_ = SettingsPage::Root;
    BootMode mode_ = BootMode::BleRemote;
    RecordingState log_dialog_state_ = RecordingState::Stopped;
    uint32_t license_offset_ = 0, log_dialog_session_ = 0;
    uint8_t row_ = 0, choice_ = 0, saved_row_ = 0;
    bool editing_ = false;
    ShortLock battery_lock_;
    BatteryStatus battery_sample_{};
};

class BleUiTask final : public Task<BleChannels::UiRequest,1> {
public:
    using Channels = BleChannels;
    BleUiTask(Channels::Events& events, Channels::Results& results, UiFrameBuffer& frame) : events_(events), results_(results), frame_buffer_(frame) {}
    void handle(const Channels::UiRequest& request, bool ready);
    UiFrameBuffer& frameBuffer() { return frame_buffer_; }
    BatteryStatus batterySample() { return model_.batterySample(); }
    void notify();
    void render(class PanelRenderer& renderer, const StartupDisplay& startup);
protected:
    void run() override;
private:
    template<class T> friend void panelUiLoop(T&, BootMode);
    Channels::Events& events_;
    Channels::Results& results_;
    UiFrameBuffer& frame_buffer_;
    BleUiModel model_;
    Channels::Returned reply_{};
    bool reply_pending_ = false;
    uint32_t notified_ = 0;
};

} // namespace geoputer
