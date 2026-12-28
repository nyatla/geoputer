#include "apps/ble/BleUi.h"
#include <cassert>
#include <string_view>
#include <Preferences.h>
using namespace geoputer;
namespace geoputer {
bool systemClockUtcNow(uint64_t&) { return false; }
}
namespace {
bool hasShortcut(const BleUiModel& model, UiKey key) {
    const auto guide = model.shortcutGuide();
    for (unsigned i = 0; i < guide.size(); ++i)
        if (guide[i].key == key && guide[i].tone != ShortcutTone::Disabled) return true;
    return false;
}

void testConnectionScreen() {
    using Phase = ble::BleStack::Phase;
    using Pairing = BleUiModel::PairingView;
    BleUiModel model;
    BleUiData data;
    data.clock.phase = StartupPhase::Running;
    data.recording.state = RecordingState::Recording;
    data.recording.can_restart = false;

    data.ble.phase = Phase::Advertising;
    model.update(data,0,ActionResult::None);
    assert(model.canPair() && hasShortcut(model,UiKey::Enter));
    model.takeRedraw();
    model.setTransferActive(true);
    assert(model.takeRedraw());
    model.key(UiKey::Enter);
    model.key(UiKey::OpenSettings);
    assert(!model.pending() && model.page() == BleUiModel::Page::Status);
    model.setTransferActive(false);
    assert(model.takeRedraw());
    model.key(UiKey::Enter);
    auto action = model.action();
    assert(action.kind == BleActionKind::StartPairing);
    data.ble.pairing_seconds = 60;
    model.update(data,action.id,ActionResult::Applied);
    assert(model.pairingView() == Pairing::Waiting && !model.keepScreenOn());
    assert(hasShortcut(model,UiKey::Escape) && !hasShortcut(model,UiKey::OpenSettings));
    model.key(UiKey::Enter);
    model.key(UiKey::OpenSettings);
    assert(model.page() == BleUiModel::Page::Status && !model.pending());

    data.ble.phase = Phase::Pairing;
    data.ble.connected = true;
    data.ble.generation = 1;
    model.update(data,0,ActionResult::None);
    assert(model.pairingView() == Pairing::Authenticating && !model.keepScreenOn());
    assert(!hasShortcut(model,UiKey::DeleteLog));
    data.ble.passkey = 123456;
    model.update(data,0,ActionResult::None);
    assert(model.pairingView() == Pairing::Pin && model.keepScreenOn() && model.shortcutGuide().size() == 1);
    model.key(UiKey::Back);
    action = model.action();
    assert(action.kind == BleActionKind::CancelPairing);
    data.ble = {};
    data.ble.phase = Phase::Advertising;
    model.update(data,action.id,ActionResult::Applied);
    assert(model.canPair() && !model.pairingMode() && !model.resultError());

    data.bonds = {1,2,3};
    model.update(data,0,ActionResult::None);
    assert(!model.canPair() && !hasShortcut(model,UiKey::Enter));
    model.key(UiKey::Enter);
    assert(!model.pending() && !model.confirming());
    data.bonds = {1,2,0};
    model.update(data,0,ActionResult::None);
    assert(model.canPair());

    data.ble.connected = true;
    data.ble.phase = Phase::Pairing;
    data.ble.generation = 2;
    model.update(data,0,ActionResult::None);
    assert(model.canDisconnect() && hasShortcut(model,UiKey::DeleteLog) && !hasShortcut(model,UiKey::Enter));
    model.key(UiKey::Enter);
    assert(!model.confirming() && !model.pending());
    model.key(UiKey::DeleteLog);
    assert(model.dialog().kind() == DialogKind::DisconnectBle && model.dialog().choice() == 0);
    model.key(UiKey::Enter);
    assert(!model.pending() && !model.confirming());
    model.key(UiKey::DeleteLog);
    model.key(UiKey::Right);
    data.ble.generation = 3;
    data.ble.phase = Phase::Connected;
    model.update(data,0,ActionResult::None);
    assert(!model.confirming() && !model.pending());
    model.key(UiKey::DeleteLog);
    model.key(UiKey::Right);
    model.key(UiKey::Enter);
    action = model.action();
    assert(action.kind == BleActionKind::Disconnect && action.connection == 3);
    data.ble.connected = false;
    data.ble.disconnecting = true;
    model.update(data,action.id,ActionResult::Applied);
    assert(!model.canPair() && !model.canDisconnect() && !model.resultError());
    assert(model.data().recording.state == RecordingState::Recording && model.data().bondCount() == 2);
}

void testPairingNotifications() {
    using Phase = ble::BleStack::Phase;
    using Pairing = BleUiModel::PairingView;
    BleUiModel model;
    BleUiData data;
    data.clock.phase = StartupPhase::Running;
    data.ble.phase = Phase::Failed;
    model.update(data,0,ActionResult::None);
    assert(model.resultError() && model.resultTone() == ResultTone::Error);
    model.key(UiKey::Other);
    model.update(data,0,ActionResult::None);
    assert(!model.resultError());

    data.ble.phase = Phase::Advertising;
    data.ble.pairing_seconds = 1;
    model.update(data,0,ActionResult::None);
    data.ble.pairing_seconds = 0;
    data.ble.pairing_timed_out = true;
    model.update(data,0,ActionResult::None);
    assert(model.pairingView() == Pairing::None && model.resultTone() == ResultTone::Information);
    assert(std::string_view(model.resultError()) == "受付時間が終了しました");
    assert(model.shortcutGuide().size() == 0);
    model.key(UiKey::Other);
    model.update(data,0,ActionResult::None);
    assert(!model.resultError());

    data.ble.pairing_timed_out = false;
    data.ble.pairing_seconds = 20;
    data.ble.phase = Phase::Pairing;
    data.ble.connected = true;
    data.ble.passkey = 123456;
    data.recording.error = LogError::Io;
    model.update(data,0,ActionResult::None);
    assert(model.pairingView() == Pairing::Pin && !model.resultError());
    model.key(UiKey::Escape);
    const auto action = model.action();
    assert(action.kind == BleActionKind::CancelPairing);
    data.ble = {};
    data.ble.phase = Phase::Advertising;
    model.update(data,action.id,ActionResult::Applied);
    assert(std::string_view(model.resultError()) == "ログを保存できません");
    model.key(UiKey::Other);

    data.ble.phase = Phase::Pairing;
    data.ble.connected = true;
    data.ble.pairing_seconds = 18;
    data.ble.passkey = 123456;
    model.update(data,0,ActionResult::None);
    data.ble.phase = Phase::Connected;
    data.ble.pairing_seconds = 0;
    data.ble.passkey = ble::NoPasskey;
    model.update(data,0,ActionResult::None);
    assert(model.pairingView() == Pairing::None && !model.resultError() && hasShortcut(model,UiKey::DeleteLog));

}
}

int main() {
    testConnectionScreen();
    testPairingNotifications();
    BleUiModel model;
    BleUiData data;
    data.clock.phase = StartupPhase::Running;
    data.ble.phase = ble::BleStack::Phase::Advertising;
    data.recording.state = RecordingState::Recording;
    data.recording.can_restart = false;
    model.update(data,0,ActionResult::None);
    model.key(UiKey::OpenSettings);
    model.key(UiKey::Down);
    model.key(UiKey::Enter);
    assert(model.settingsPage() == SettingsPage::System && model.rows() == SettingsSystemCount);
    assert(!model.rowEnabled(SystemRestartRow));
    model.key(UiKey::Down);
    model.key(UiKey::Down);
    assert(model.row() == SystemBlePhyRow && model.rowEnabled(SystemBlePhyRow));
    model.key(UiKey::Right);
    assert(model.systemSettingValue(SystemBlePhyRow) == 1 && model.editing(SystemBlePhyRow) && !model.pending());
    model.key(UiKey::Back);
    assert(model.systemSettingValue(SystemBlePhyRow) == 0 && !model.editing(SystemBlePhyRow));
    model.key(UiKey::Right);
    model.key(UiKey::Down);
    auto action = model.action();
    assert(model.pending() && action.kind == BleActionKind::SavePhy && action.phy == BlePhy::TwoM);
    data.phy = BlePhy::TwoM;
    model.update(data,action.id,ActionResult::Applied);
    assert(!model.pending() && model.row() == SystemRestartRow);
    assert(model.resultTone() == ResultTone::Information && model.resultError());
    assert(std::string_view(model.resultError()) == "再起動後に有効になります");
    model.key(UiKey::Enter);
    model.key(UiKey::Enter);
    assert(!model.resultError() && !model.confirming());

    model.key(UiKey::Up);
    model.key(UiKey::Left);
    model.key(UiKey::Enter);
    action = model.action();
    assert(action.kind == BleActionKind::SavePhy && action.phy == BlePhy::OneM);
    model.update(data,action.id,ActionResult::Rejected);
    assert(model.systemSettingValue(SystemBlePhyRow) == 1 && model.resultTone() == ResultTone::Error);
    model.key(UiKey::Enter);
    model.key(UiKey::Left);
    model.key(UiKey::Enter);
    action = model.action();
    data.phy = BlePhy::OneM;
    model.update(data,action.id,ActionResult::Applied);
    assert(!model.pending() && !model.resultError());
    model.key(UiKey::Escape);
    model.key(UiKey::Down);
    assert(model.row() == BluetoothRootRow && model.rows() == SettingsRootCount+1);
    model.key(UiKey::Enter);
    assert(model.page() == BleUiModel::Page::Bluetooth && model.rows() == 2);
    assert(model.row() == BluetoothForgetPeer);
    assert(!model.rowEnabled(BluetoothForgetPeer) && !model.rowEnabled(BluetoothBonds));
    model.key(UiKey::Right);
    assert(!model.pending() && model.row() == BluetoothForgetPeer);

    data.bonds = {0x1234,0xabcd,0};
    data.ble.connected = true;
    data.ble.phase = ble::BleStack::Phase::Pairing;
    data.ble.peer = 0x1234;
    model.update(data,0,ActionResult::None);
    assert(model.rowEnabled(BluetoothBonds) && !model.rowEnabled(BluetoothForgetPeer));
    data.ble.phase = ble::BleStack::Phase::Connected;
    data.ble.peer = 0x5678;
    model.update(data,0,ActionResult::None);
    assert(!model.rowEnabled(BluetoothForgetPeer));
    data.ble.peer = 0x1234;
    model.update(data,0,ActionResult::None);
    assert(model.rowEnabled(BluetoothForgetPeer));
    model.key(UiKey::Enter);
    assert(model.confirming());
    model.key(UiKey::Right);
    data.ble.connected = false;
    data.ble.phase = ble::BleStack::Phase::Advertising;
    model.update(data,0,ActionResult::None);
    model.key(UiKey::Enter);
    assert(!model.confirming() && !model.pending());

    model.key(UiKey::Down);
    model.key(UiKey::Enter);
    assert(model.page() == BleUiModel::Page::Bonds && model.rows() == 2);
    model.key(UiKey::Down);
    model.key(UiKey::Enter);
    assert(model.confirming());
    model.key(UiKey::Enter);
    assert(!model.confirming() && !model.pending());
    model.key(UiKey::Enter);
    // A view refresh must not retarget the already selected address.
    data.bonds = {0xabcd,0x1234,0};
    model.update(data,0,ActionResult::None);
    model.key(UiKey::Right);
    model.key(UiKey::Enter);
    action = model.action();
    assert(action.kind == BleActionKind::ForgetPeer && action.peer == 0xabcd);
    data.bonds = {0x1234,0,0};
    model.update(data,action.id,ActionResult::Applied);
    assert(model.page() == BleUiModel::Page::Bonds && model.rows() == 1 && model.row() == 0);
    model.key(UiKey::Escape);
    model.key(UiKey::Up);

    data.ble.connected = true;
    data.ble.phase = ble::BleStack::Phase::Connected;
    model.update(data,0,ActionResult::None);
    model.key(UiKey::Enter);
    model.key(UiKey::Right);
    model.key(UiKey::Enter);
    action = model.action();
    assert(action.kind == BleActionKind::ForgetPeer && action.peer == 0x1234);
    data.bonds = {};
    model.update(data,action.id,ActionResult::Applied);
    assert(model.row() == BluetoothForgetPeer && !model.rowEnabled(BluetoothForgetPeer));
    assert(!model.rowEnabled(BluetoothBonds));

    model.key(UiKey::Escape);
    model.key(UiKey::Up);
    model.key(UiKey::Enter);
    model.key(UiKey::Left);
    model.key(UiKey::Enter);
    action = model.action();
    assert(action.kind == BleActionKind::SaveBootMode && action.mode == BootMode::WifiManagement);
    data.boot_mode = action.mode;
    model.update(data,action.id,ActionResult::Applied);
    assert(model.resultTone() == ResultTone::Information && model.resultError());
    model.key(UiKey::Enter);
    model.key(UiKey::Right);
    model.key(UiKey::Enter);
    action = model.action();
    assert(action.kind == BleActionKind::SaveBootMode && action.mode == BootMode::BleRemote);
    data.boot_mode = action.mode;
    model.update(data,action.id,ActionResult::Applied);
    assert(!model.resultError());
    data.recording = {};
    model.update(data,0,ActionResult::None);
    for (unsigned row=0; row<SystemRestartRow; ++row) model.key(UiKey::Down);
    model.key(UiKey::Enter);
    assert(model.dialog().kind() == DialogKind::RestartSystem);
    model.key(UiKey::Right);
    model.key(UiKey::Enter);
    assert(model.action().kind == BleActionKind::Restart);

    assert(loadBlePhy() == BlePhy::OneM);
    assert(saveBlePhy(BlePhy::TwoM) && loadBlePhy() == BlePhy::TwoM);
    assert(saveBlePhy(BlePhy::OneM) && loadBlePhy() == BlePhy::OneM);
    Preferences::records["geoputer/ble_phy"] = {0xff};
    assert(loadBlePhy() == BlePhy::OneM);
    Preferences::fail_write = true;
    assert(!saveBlePhy(BlePhy::TwoM));
}
