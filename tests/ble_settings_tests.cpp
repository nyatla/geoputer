#include "apps/ble/BleUi.h"
#include <cassert>
#include <string_view>
#include <Preferences.h>
using namespace geoputer;
namespace geoputer {
bool systemClockUtcNow(uint64_t&) { return false; }
}
int main() {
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
