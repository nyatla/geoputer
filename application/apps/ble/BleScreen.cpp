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
    if (page == SettingsPage::About) drawSettingsAbout(painter);
    else if (page == SettingsPage::Licenses) drawSettingsLicenses(painter,model.licenseOffset());
    else drawCommonSettingsRows(painter,page,model.data().settings.language,model.row(),static_cast<uint8_t>(model.shownMode()),
                                model.editing(model.row()),[&](unsigned row){ return model.rowEnabled(row); },
                                [&](unsigned row){ return model.choice(row); });

}

} // namespace

void BleScreen::draw(ScreenPainter& painter, const BleUiModel& model) {
    using Phase = ble::BleStack::Phase;
    const auto& state = model.data().ble;
    if (model.page() != BleUiModel::Page::Status) {
        const bool settings = model.page() == BleUiModel::Page::Settings;
        if (settings) drawSettings(painter, model);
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

    const auto row = [&](int y, const char* label, const char* value, uint16_t color = TFT_WHITE) {
        painter.text(8, y + 4, label, TFT_LIGHTGREY);
        painter.drawText(88, y, value, TextRole::Ascii8x16, color);
    };

    const char* status = "STARTING";
    uint16_t color = TFT_LIGHTGREY;
    switch (state.phase) {
        case Phase::Starting: break;
        case Phase::Advertising: status = "ADVERTISING"; color = TFT_CYAN; break;
        case Phase::Pairing: status = "PAIRING"; color = TFT_YELLOW; break;
        case Phase::Connected: status = state.subscribed ? "SENDING LOCATION" : "CONNECTED"; color = TFT_GREEN; break;
        case Phase::Failed: status = "BLE INIT ERROR"; color = TFT_RED; break;
        case Phase::ResumingAdvertising: status = "ADV RESTART"; color = TFT_YELLOW; break;
    }

    constexpr auto first = SettingsLayout::FirstRowY;
    constexpr auto step = SettingsLayout::RowStep;
    row(first, "DEVICE", ble::DeviceName);
    row(first + step, "STATUS", status, color);
    row(first + 2 * step, "GPS", gpsReceptionName(state.gps),
        state.gps == GpsReception::Fix ? TFT_GREEN :
        state.gps == GpsReception::Unavailable ? TFT_RED : TFT_LIGHTGREY);
    const auto& log = model.data().recording;
    row(first+3*step,"LOGGER",log.stopping?"STOPPING":
             log.state==RecordingState::Recording?"REC":
             log.state==RecordingState::Starting?"WAIT FIX":log.state==RecordingState::Paused?"PAUSE":"STOP",
             log.state==RecordingState::Recording ? TFT_GREEN : TFT_LIGHTGREY);
}

} // namespace geoputer
