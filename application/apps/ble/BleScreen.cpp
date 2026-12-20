#include "BleScreen.h"
#include "BleUi.h"
#include "../../task/ui/CommonSettingsLayout.h"
#include "../../task/ui/ClockEntryLayout.h"
#include "../../task/ui/ScreenPainter.h"
#include "../../task/ui/SettingsLayout.h"
#include "../../task/ui/SettingsText.h"

namespace geoputer {
namespace {

void drawSettings(ScreenPainter& painter, const BleUiModel& model) {
    const auto page = model.settingsPage();
    const char* title = page == SettingsPage::Root ? "SETTINGS" : page == SettingsPage::Operation ? "OPERATION" :
                        page == SettingsPage::System ? "SYSTEM" : page == SettingsPage::About ? "ABOUT" : "LICENSES";
    painter.text(4,SettingsLayout::HeaderTextY,title,TFT_LIGHTGREY);
    const auto language = model.data().settings.language;
    if (page == SettingsPage::Root)
        drawSettingsRootRows(painter,model.row(),model.rows(),
            [&](unsigned row){ return model.rowEnabled(row); },[&](unsigned row) {
                if (row == BluetoothRootRow)
                    return language == UiLanguage::Japanese ? "Bluetooth接続" : "Bluetooth Connection";
                return settingsRootLabel(language,row > BluetoothRootRow ? row-1 : row);
            });
    else if (page == SettingsPage::About) drawSettingsAbout(painter);
    else if (page == SettingsPage::Licenses) drawSettingsLicenses(painter,model.licenseOffset());
    else drawCommonSettingsRows(painter,page,language,model.row(),
                                model.editing(model.row()),[&](unsigned row){ return model.rowEnabled(row); },
                                [&](unsigned row){
                                    return page == SettingsPage::System ? model.systemSettingValue(row) : model.choice(row);
                                });

}

void drawBluetooth(ScreenPainter& painter, const BleUiModel& model) {
    const auto& data = model.data();
    const bool ja = data.settings.language == UiLanguage::Japanese;
    constexpr auto first = SettingsLayout::FirstRowY;
    constexpr auto step = SettingsLayout::RowStep;
    constexpr auto x = SettingsLayout::LabelX;
    if (model.page() == BleUiModel::Page::Bluetooth) {
        constexpr auto role = TextRole::Ascii8x16;
        painter.text(4,SettingsLayout::HeaderTextY,"BLUETOOTH",TFT_LIGHTGREY);
        const char* labels[BluetoothRows] = {ja?"ペアリング解除":"Remove pairing",
            ja?"登録済み端末":"Paired devices"};
        for (unsigned row=0; row<model.rows(); ++row) {
            const int y = first + row * step;
            const bool selected = row == model.row();
            const auto ink = !model.rowEnabled(row) ? TFT_DARKGREY :
                             selected ? TFT_CYAN : TFT_WHITE;
            if (selected && model.rowEnabled(row)) painter.drawText(4,y,">",role,TFT_CYAN);
            painter.drawText(x,y,labels[row],role,ink);
            if (row == BluetoothBonds) painter.childMarker(y,ink);
        }
        return;
    }

    const auto role = ja ? TextRole::UiLarge : TextRole::Ascii8x16;
    painter.text(4,SettingsLayout::HeaderTextY,"PAIRED DEVICES",TFT_LIGHTGREY);
    if (!model.rows()) painter.drawText(x,first,ja?"登録済み端末なし":"No paired devices",role);
    for (unsigned row=0; row<model.rows(); ++row) {
        const auto peer = data.bonds[row];
        const bool selected = row == model.row();
        const int y = first + row*step;
        const auto ink = selected ? TFT_CYAN : TFT_WHITE;
        char address[18];
        std::snprintf(address,sizeof(address),"%02X:%02X:%02X:%02X:%02X:%02X",
            unsigned(peer>>40)&0xffu,unsigned(peer>>32)&0xffu,unsigned(peer>>24)&0xffu,
            unsigned(peer>>16)&0xffu,unsigned(peer>>8)&0xffu,unsigned(peer)&0xffu);
        if (selected) painter.drawText(4,y,">",TextRole::Ascii8x16,ink);
        painter.drawText(x,y,address,TextRole::Ascii8x16,ink);
        if (data.ble.connected && data.ble.peer == peer) {
            painter.drawText(164,y,ja?"接続中":"Active",role,TFT_GREEN);
        }
    }
}

} // namespace

void BleScreen::draw(ScreenPainter& painter, const BleUiModel& model) {
    using Phase = ble::BleStack::Phase;
    const auto& state = model.data().ble;
    if (model.page() != BleUiModel::Page::Status) {
        const bool settings = model.page() == BleUiModel::Page::Settings;
        if (settings) drawSettings(painter, model);
        else if (model.page() == BleUiModel::Page::Bluetooth || model.page() == BleUiModel::Page::Bonds)
            drawBluetooth(painter, model);
        else {
            painter.text(4, SettingsLayout::HeaderTextY, "SET CLOCK");
            const auto& clock = model.data().clock;
            const bool japanese = model.data().settings.language == UiLanguage::Japanese;
            drawClockEntry(painter, model.editor(), model.row(), japanese,
                           clock.gps_choice ? clockGpsLabel(japanese) : nullptr,
                           clockAcquisitionHint(clock.acquisition), false);
        }
        return;
    }
    painter.text(4, SettingsLayout::HeaderTextY, "BLE REMOTE");

    if (model.pairingMode() || model.dialog().kind() == DialogKind::DisconnectBle) return;

    constexpr int StateY = 28;
    constexpr int DetailY = 48;
    constexpr int ActionY = 76;
    constexpr int ActivityY = 105;
    constexpr auto ascii = TextRole::Ascii8x16;
    const auto& data = model.data();
    const bool ja = data.settings.language == UiLanguage::Japanese;
    const auto message = [&](int y, const char* value, uint16_t ink = TFT_WHITE) {
        painter.drawText(16, y, value, ascii, ink);
    };

    if (state.disconnecting) {
        message(StateY, ja ? "切断中" : "Disconnecting", TFT_YELLOW);
    } else {
        switch (state.phase) {
            case Phase::Advertising: message(StateY, ja ? "接続待ち" : "Waiting for connection"); break;
            case Phase::Pairing: message(StateY, ja ? "認証中" : "Authenticating", TFT_YELLOW); break;
            case Phase::Connected: message(StateY, ja ? "接続中" : "Connected", TFT_GREEN); break;
            case Phase::Failed: message(StateY, ja ? "BLE利用不可" : "BLE unavailable", TFT_LIGHTGREY); break;
            case Phase::Starting:
            case Phase::ResumingAdvertising:
                message(StateY, ja ? "準備中" : "Getting ready", TFT_LIGHTGREY);
                break;
        }
    }

    const auto count = data.bondCount();
    if (count) {
        char bonds[32];
        std::snprintf(bonds, sizeof(bonds), ja ? "登録済み %u/%u台" : "Paired devices %u/%u", unsigned(count), ble::MaxBonds);
        message(DetailY, bonds, TFT_LIGHTGREY);
    } else if (state.phase == Phase::Advertising) {
        message(DetailY, ja ? "登録済み端末なし" : "No paired devices", TFT_LIGHTGREY);
    }
    if (state.subscribed) painter.drawText(208, DetailY, "LNS", ascii, TFT_GREEN);

    auto& canvas = painter.canvas();
    if (state.phase == Phase::Advertising) {
        canvas.drawFastHLine(8,70,224,TFT_DARKGREY);
        const bool enabled = model.canPair();
        if (enabled) painter.drawText(8, ActionY, ">", ascii, TFT_CYAN);
        painter.drawText(24, ActionY, ja ? "新規ペアリング" : "New pairing", ascii,
                         enabled ? TFT_CYAN : TFT_DARKGREY);
    }

    const auto& log = data.recording;
    const char* logger = log.stopping ? "STOPPING" :
                         log.state == RecordingState::Recording ? "REC" :
                         log.state == RecordingState::Starting ? "WAIT FIX" :
                         log.state == RecordingState::Paused ? "PAUSE" : "STOP";
    canvas.drawFastHLine(8,98,224,TFT_DARKGREY);
    painter.text(8, ActivityY, "GPS", TFT_LIGHTGREY);
    painter.text(40, ActivityY, gpsReceptionName(state.gps),
                 state.gps == GpsReception::Fix ? TFT_GREEN :
                 state.gps == GpsReception::Unavailable ? TFT_RED : TFT_LIGHTGREY);
    painter.text(130, ActivityY, "LOG", TFT_LIGHTGREY);
    painter.text(162, ActivityY, logger, log.state == RecordingState::Recording ? TFT_GREEN : TFT_LIGHTGREY);
}

} // namespace geoputer
