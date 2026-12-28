#pragma once

#include "BleStack.h"
#include "BleLogTypes.h"
#include "../../BootMode.h"
#include "../common/PanelChannels.h"
#include "../common/PanelModel.h"
#include "../../task/gps/GpsTypes.h"
#include "../../task/ui/GpsUiTypes.h"
#include "../../task/ui/UiFrameBuffer.h"
#include "../../task/ui/UiCdcExchange.h"
#include "../../utils/Task.h"

namespace geoputer {

inline constexpr unsigned BluetoothRootRow = 2;
enum BluetoothRow : uint8_t { BluetoothForgetPeer, BluetoothBonds, BluetoothRows };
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
    bool connected = false;
    ble::PeerId peer = 0;
    uint32_t generation = 0;
    uint8_t pairing_seconds = 0;
    bool disconnecting = false;
    bool pairing_timed_out = false;
};
struct BleUiData {
    struct { SdAccessSnapshot sd{}; CardState card = CardState::Unknown; } storage;
    PanelSettings settings{};
    ModeClockView clock{};
    BleUiState ble{};
    ble::BondList bonds{};
    uint8_t bondCount() const {
        uint8_t count = 0;
        while (count < bonds.size() && bonds[count]) ++count;
        return count;
    }
    bool hasBond(ble::PeerId peer) const {
        if (!peer) return false;
        for (auto bond : bonds) if (bond == peer) return true;
        return false;
    }
    BleRecordingUi recording{};
    uint8_t choices[BleClockRow]{};
    BootMode boot_mode = BootMode::BleRemote;
    BlePhy phy = BlePhy::OneM;
    BlePhy active_phy = BlePhy::OneM;
};
enum class BleActionKind : uint8_t { None, Exit, Restart, Clock, SaveSetting, Logging, ForgetPeer, SaveBootMode, SavePhy, StartPairing, CancelPairing, Disconnect };
struct BleAction {
    BleActionKind kind = BleActionKind::None;
    BootMode mode = BootMode::GpsLogger;
    uint8_t setting_row = 0;
    uint8_t choice = 0;
    BlePhy phy = BlePhy::OneM;
    uint32_t id = 0;
    ModeClockAction clock{};
    LogAction log_action = LogAction::Start;
    uint32_t log_session = 0;
    ble::PeerId peer = 0;
    uint32_t connection = 0;
};
using BleChannels = PanelChannels<BleUiData,BleAction,BleAction,BleUiState>;

class BleUiModel final : public PanelModel<BleUiData,BleAction> {
public:
    enum class Page : uint8_t { Status, Settings, Clock, Bluetooth, Bonds };
    enum class PairingView : uint8_t { None, Waiting, Authenticating, Pin };
    void update(const BleUiData& data, uint32_t processed, ActionResult result);
    void tick(uint32_t now);
    void key(UiKey key);
    void setBattery(int percent, bool charging, bool known);
    BatteryStatus batterySample();
    bool needsBatteryWhileScreenOff() const { return data_.ble.connected; }
    bool showingPasskey() const {
        return pairingMode() && data_.ble.connected && data_.ble.passkey != ble::NoPasskey;
    }
    PairingView pairingView() const {
        if (!pairingMode()) return PairingView::None;
        if (showingPasskey()) return PairingView::Pin;
        return data_.ble.connected ? PairingView::Authenticating : PairingView::Waiting;
    }
    // A PIN must stay visible and cancellable even if a result arrived in the background.
    const char* resultError() const { return showingPasskey() ? nullptr : PanelModel::resultError(); }
    bool keepScreenOn() const { return showingPasskey(); }
    bool transferActive() const { return transfer_active_; }
    void setTransferActive(bool active) {
        if (transfer_active_ == active) return;
        transfer_active_ = active;
        requestRedraw();
    }
    bool pairingMode() const { return data_.ble.pairing_seconds != 0; }
    bool canPair() const {
        return !pairingMode() && !data_.ble.connected && !data_.ble.disconnecting &&
               data_.ble.phase == ble::BleStack::Phase::Advertising && data_.bondCount() < ble::MaxBonds;
    }
    bool canDisconnect() const { return data_.ble.connected && !pairingMode(); }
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
    uint8_t systemSettingValue(unsigned row) const {
        if (editing(row)) return choice_;
        return row == SystemBootModeRow ? static_cast<uint8_t>(data_.boot_mode) : static_cast<uint8_t>(data_.phy);
    }
    const ClockEditor& editor() const { return editor_; }
    UiShortcutGuide shortcutGuide() const;
private:
    void settingsKey(UiKey key);
    void bluetoothKey(UiKey key);
    void clockKeyPressed(UiKey key);
    void openClock();
    void closeClock();
    void clockAction(ModeClockCommand command);
    void updateDialogState();

    ClockEntryModel boot_clock_{};
    ClockEditor editor_{}, initial_clock_{};
    Page page_ = Page::Status;
    SettingsPage settings_page_ = SettingsPage::Root;
    RecordingState log_dialog_state_ = RecordingState::Stopped;
    uint32_t license_offset_ = 0, log_dialog_session_ = 0;
    uint8_t row_ = 0, choice_ = 0, saved_row_ = 0;
    bool editing_ = false, transfer_active_ = false;
    ble::PeerId confirmation_peer_ = 0;
    uint32_t confirmation_connection_ = 0;
    ShortLock battery_lock_;
    BatteryStatus battery_sample_{};
};

class BleUiTask final : public Task<BleChannels::UiRequest,1> {
public:
    using Channels = BleChannels;
    BleUiTask(Channels::Events& events, Channels::Results& results, UiFrameBuffer& frame) : events_(events), results_(results), frame_buffer_(frame) {}
    void handle(const Channels::UiRequest& request, bool ready);
    UiFrameBuffer& frameBuffer() { return frame_buffer_; }
    UiCdcExchange& cdcExchange() { return cdc_exchange_; }
    BatteryStatus batterySample() { return model_.batterySample(); }
    void notify();
    void render(class PanelRenderer& renderer, const StartupDisplay& startup);
protected:
    void run() override;
private:
    template<BootMode Mode, class T> friend void panelUiLoop(T&);
    Channels::Events& events_;
    Channels::Results& results_;
    UiFrameBuffer& frame_buffer_;
    BleUiModel model_;
    UiCdcExchange cdc_exchange_;
    Channels::Returned reply_{};
    bool reply_pending_ = false;
    uint32_t notified_ = 0;
};

} // namespace geoputer
