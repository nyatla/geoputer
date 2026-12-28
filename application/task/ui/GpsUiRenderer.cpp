#include "LogPresentation.h"
#include "GpsUiRenderer.h"
#include "GpsUiScreens.h"
#include "ScreenPainter.h"
#include "StatusHeader.h"
#include "UsbActivityIcon.h"
#include "ShortcutRenderer.h"
#include "ResultDialog.h"
#include "ScreenNavigation.h"
#include "GpsControlLayout.h"
#include "../../LogReplay.h"
#include "../../BuildInfo.h"
#include "LicenseText.h"
#include "SettingsLayout.h"
#include "SettingsText.h"
#include "AlarmText.h"
#include "AlarmBellIcon.h"
#include "GpsHeaderLayout.h"
#include "LivePlaceLayout.h"
#include "GpsPresentation.h"
#include "PlacePresentation.h"
#include "DatasetPresentation.h"
#include <algorithm>
#include <cstdio>

namespace geoputer {
namespace {
constexpr int ViewHeaderTextY = SettingsLayout::HeaderTextY;
}

bool GpsUiRenderer::begin(uint8_t color_depth, void* buffer, size_t capacity) {
    display_.setRotation(1);
    display_.setBrightness(102);
    return display_.width() == 240 && display_.height() == 135 &&
           frame_.begin(color_depth, buffer, capacity) && font_.begin();
}

void GpsUiRenderer::text(int x, int y, const char* value, uint16_t color) {
    ScreenPainter{frame_, font_}.text(x, y, value, color);
}

void ScreenPainter::paintProgress(int x, int y, int width, int height, uint32_t completed, uint32_t total) {
    canvas_.drawRect(x, y, width, height, TFT_DARKGREY);
    if (total && width > 2 && height > 2) {
        const int filled = uint64_t(width - 2) * std::min(completed, total) / total;
        canvas_.fillRect(x + 1, y + 1, filled, height - 2, TFT_CYAN);
    }
}

static const char* recordingName(RecordingState state) {
    switch (state) {
        case RecordingState::Stopped: return "STOP";
        case RecordingState::Starting: return "WAIT";
        case RecordingState::Recording: return "REC";
        case RecordingState::Paused: return "PAUSE";
    }
    return "ERROR";
}

void GpsUiRenderer::drawDialog(const GpsUiModel& model,const UiSnapshot& content,UiLanguage language) {
    const bool japanese = language == UiLanguage::Japanese;
    const auto role = japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    const auto& dialog = model.dialog();
    const char* title = "";
    const char* detail = "";
    const char* accept = "";
    auto detail_role = role;
    char target_detail[40]{};
    if (dialog.kind() == DialogKind::GpsControl) {
        ScreenPainter painter{frame_,font_};
        drawGpsControl(painter,dialog,model.data().recording.state,language);
        frame_.fillRect(0,121,240,14,TFT_BLACK);
        return;
    }
    switch (dialog.kind()) {
        case DialogKind::BootFormat:
            title = japanese ? "SDをFAT32にする?" : "Format SD as FAT32?";
            detail = japanese ? "M5Launcherも消去" : "Erases all SD files";
            accept = japanese ? "初期化" : "Format";
            break;
        case DialogKind::BootDirectories:
            title = japanese ? "Geoputerを準備?" : "Set up Geoputer?";
            detail = japanese ? "基本フォルダを作成" : "Create directories";
            accept = japanese ? "作成" : "Create";
            break;
        case DialogKind::RestartLogger:
            title = japanese ? "通常起動へ戻る？" : "Restart logger?";
            accept = japanese ? "再起動" : "Restart";
            break;
        case DialogKind::DeleteLog: {
            title = !dialog.actionEnabled() ? (japanese ? "記録中は削除不可" : "Log is in use") :
                (japanese ? "このログを削除？" : "Delete this log?");
            accept = japanese ? "削除" : "Delete";
            const auto selected = content.selected_setting;
            if (selected < model.data().browse().count) detail = model.data().browse().names[selected];
            detail_role = TextRole::UI;
            break;
        }
        case DialogKind::FormatSd:
            title = settingsLabel(language, SettingsLabel::FormatQuestion);
            detail = settingsLabel(language, SettingsLabel::FormatScope);
            accept = settingsLabel(language, SettingsLabel::Confirm);
            break;
        case DialogKind::ResetSettings:
            title = settingsLabel(language, SettingsLabel::ResetQuestion);
            detail = settingsLabel(language, SettingsLabel::KeepSd);
            accept = settingsLabel(language, SettingsLabel::Confirm);
            break;
        case DialogKind::RestartSystem:
            title = japanese ? "再起動しますか？" : "Restart?";
            if (!dialog.actionEnabled()) {
                const auto& data = model.data();
                detail = loggerStopped(data.recording,data.storage.log)
                    ? (japanese ? "処理中です" : "Storage busy")
                    : (japanese ? "先に記録を停止" : "Stop logger first");
            }
            accept = japanese ? "再起動" : "Restart";
            break;
        case DialogKind::ClearDataset:
            title=japanese?"選択を解除？":"Clear dataset?";
            detail=dialog.actionEnabled()?(japanese?"地名表示を停止":"Disable place lookup"):
                datasetErrorText(datasetRowBlock(model.data(),content.selected_setting),japanese);
            accept=japanese?"解除":"Clear";break;
        case DialogKind::DiscardDatasetEdits:
            title=japanese?"保存せずに終了しますか？":"Exit without saving?";
            accept="OK";break;
        case DialogKind::RebuildIndex:case DialogKind::VerifyIndex:
            title=dialog.kind()==DialogKind::RebuildIndex?(japanese?"キャッシュ再生成？":"Rebuild cache?"):(japanese?"キャッシュを検証？":"Verify cache?");
            std::snprintf(target_detail,sizeof(target_detail),"DATASET %s / ALL LANGUAGES",model.datasetDialogId().c_str());
            if(dialog.actionEnabled()) {detail=target_detail;detail_role=TextRole::UI;}
            else detail=datasetErrorText(datasetCacheBlock(model.data()),japanese);
            accept=japanese?"実行":"Run";break;
        case DialogKind::ExitUsbMode: case DialogKind::ExitWifiMode: case DialogKind::ExitBleMode: case DialogKind::ForgetBlePeer: case DialogKind::DisconnectBle: case DialogKind::RegenerateWifi: case DialogKind::DisconnectUsbForExport:
        case DialogKind::GpsControl: case DialogKind::None: return;
    }
    // Details are either a 16-dot scope message, or an ASCII filename wrapped
    // into 27-cell rows. Two rows cover the entire supported 47-byte filename.
    constexpr unsigned FilenameColumns = 27;
    const bool filename = detail_role == TextRole::UI;
    const bool second_line = filename && std::strlen(detail) > FilenameColumns;
    const int extra = filename ? (second_line ? 10 : 0) : (detail[0] ? 8 : 0);
    const int height = 65 + extra;
    const int top = (141 - height) / 2;
    const int choice_y = top + 42 + extra;
    frame_.fillRect(8, top, 224, height, TFT_BLACK);
    frame_.drawFastHLine(8, top, 224, TFT_WHITE);
    frame_.drawFastHLine(8, top + height - 1, 224, TFT_WHITE);
    font_.draw(frame_, (240 - PixelFont::width(title, role)) / 2, top + 6, title, role,
               dialog.actionEnabled() ? TFT_YELLOW : TFT_RED);
    if (filename) {
        char first[FilenameColumns + 1];
        std::snprintf(first, sizeof(first), "%.27s", detail);
        text((240 - PixelFont::width(first, TextRole::UI)) / 2, top + 26, first);
        if (second_line) {
            const auto* rest = detail + FilenameColumns;
            text((240 - PixelFont::width(rest, TextRole::UI)) / 2, top + 36, rest);
        }
    } else font_.draw(frame_, (240 - PixelFont::width(detail, role)) / 2, top + 26, detail, role, TFT_WHITE);
    const auto cancel_color = dialog.selected() ? TFT_WHITE : TFT_CYAN;
    const auto action_color = !dialog.actionEnabled() ? TFT_DARKGREY : dialog.selected() ? TFT_CYAN : TFT_WHITE;
    font_.draw(frame_, (dialog.selected() ? 152 : 56) - (japanese ? 24 : 16), choice_y, ">", role, TFT_CYAN);
    font_.draw(frame_, 56, choice_y, settingsLabel(language, SettingsLabel::Cancel), role, cancel_color);
    font_.draw(frame_, 152, choice_y, accept, role, action_color);
    frame_.fillRect(0, 121, 240, 14, TFT_BLACK);

}

void GpsUiRenderer::draw(const GpsUiModel& model, const StartupDisplay& startup, bool usb_active) {
    header_visible_ = false;
    const auto content = model.snapshot();
    const auto& data = model.data();
    if (model.mode() == DisplayMode::Background && !model.cdcTransferActive()) { display_.setBrightness(0); return; }
    header_visible_ = content.screen != ScreenId::Boot || model.cdcTransferActive();
    frame_usb_active_ = lcd_usb_active_ = usb_active;
    const Settings fallback = defaultSettings();
    const auto& settings = validSettings(data.settings) ? data.settings : fallback;
    display_.setBrightness(Brightnesses[settings.brightness] * 255 / 100);
    frame_.setDimmed(model.confirming() || model.resultNotice() || model.remoteDatasetActive() || model.cdcTransferActive());
    frame_.fillSprite(TFT_BLACK);
    const bool live = content.screen == ScreenId::LivePlace || showingMap(content.screen,data);
    frame_.drawFastHLine(0, SettingsLayout::HeaderBottom, 240, live ? TFT_WHITE : TFT_DARKGREY);
    frame_.drawFastHLine(0, live ? LivePlaceLayout::FooterTop : 118, 240, live ? TFT_WHITE : TFT_DARKGREY);


    drawBody(model, content, settings, startup);
    present(model, content, settings.language);
}

void GpsUiRenderer::drawBody(const GpsUiModel& model, const UiSnapshot& content, const Settings& settings, const StartupDisplay& startup) {
    ScreenPainter painter{frame_, font_};
    const auto& data = model.data();
    switch (content.screen) {
        case ScreenId::Boot: BootScreen::draw(painter, model, settings, startup); break;
        case ScreenId::LivePlace: LivePlaceScreen::draw(painter, model, settings); break;
        case ScreenId::Map: MapScreen::draw(painter, model); break;
        case ScreenId::GpsLogger: GpsLoggerScreen::draw(painter, model); break;
        case ScreenId::Menu: MenuScreen::draw(painter, content.selected_setting, settings.language); break;
        case ScreenId::Logs: LogListScreen::draw(painter, model, content.selected_setting); break;
        case ScreenId::LogProperties: LogPropertiesScreen::draw(painter, data.browse(), settings); break;
        case ScreenId::LogExport: LogExportScreen::draw(painter, data.browse(), content.selected_setting, settings.language); break;
        case ScreenId::LogPoint: LogPointScreen{model}.draw(painter); break;
        case ScreenId::LogStatistics: LogStatisticsScreen{data.browse(), logMapAvailable(data)}.draw(painter); break;
        case ScreenId::Settings: SettingsScreen::draw(painter, model, content, settings); break;
        case ScreenId::UsbStorage:
        case ScreenId::WifiManagement:
            break;
    }
}

// GPS screens share status icons; dialogs retain priority over transient names.
void GpsUiRenderer::present(const GpsUiModel& model,const UiSnapshot& content,UiLanguage language) {
    frame_.setDimmed(model.confirming() || model.resultNotice() || model.remoteDatasetActive() || model.cdcTransferActive());
    if(hasPlaybackHeader(content.screen,model.data()))drawPlaybackHeader(model);
    else if(hasRuntimeHeader(content.screen))drawRuntimeHeader(model);
    frame_.setDimmed(false);
    if (model.remoteDatasetActive() || model.cdcTransferActive()) {
        const bool ja = language == UiLanguage::Japanese;
        const auto role = ja ? TextRole::UiLarge : TextRole::Ascii8x16;
        const bool transferring = model.cdcTransferActive();
        const char* title = transferring ? (ja ? "転送中" : "Transferring") : (ja ? "リモート操作中" : "Remote operation");
        frame_.fillRect(8, 35, 224, 72, TFT_BLACK);
        frame_.drawFastHLine(8, 35, 224, TFT_WHITE);
        frame_.drawFastHLine(8, 106, 224, TFT_WHITE);
        font_.draw(frame_, (240 - PixelFont::width(title, role)) / 2, transferring ? 61 : 43, title, role, TFT_YELLOW);
        if (!transferring) {
            const char* status = ja ? "データセットを適用中" : "Applying dataset";
            font_.draw(frame_, (240 - PixelFont::width(status, role)) / 2, 64, status, role, TFT_WHITE);
            ScreenPainter{frame_,font_}.paintProgress(24, 89, 192, 7, model.remoteDatasetProgress(), 100);
        }
        frame_.fillRect(0, 121, 240, 14, TFT_BLACK);
    } else {
        if (model.screenNameVisible()) drawScreenName(model);
        if (const auto* notice = model.resultNotice())
            drawResult(frame_,font_,notice,language==UiLanguage::Japanese,model.resultTone());
        else if (model.confirming()) drawDialog(model,content,language);
    }
    drawShortcutGuide(frame_,font_,model.shortcutGuide());
    if (header_visible_) drawHeaderStatus(model);
    frame_.pushSprite(0,0);
}
void GpsUiRenderer::drawRuntimeHeader(const GpsUiModel& model) {
    frame_.fillRect(0,0,gps_header::IconsLeft,SettingsLayout::HeaderBottom,TFT_BLACK);
    const auto& data=model.data();const auto state=data.recording.state;
    const bool error=mainError(data)!=nullptr;
    const char* status=error?"ERROR":data.storage.log.closing?"SAVING":recordingName(state);
    const auto color=error?TFT_RED:state==RecordingState::Recording?TFT_GREEN:state==RecordingState::Paused?TFT_YELLOW:TFT_LIGHTGREY;
    text(gps_header::StatusX,ViewHeaderTextY,status,color);
    char clock[16];model.clock().format(clock,sizeof(clock));text(gps_header::ClockX,ViewHeaderTextY,clock);
    if (model.clock().showSyncWarning()) text(gps_header::ClockWarningX,ViewHeaderTextY,"!",TFT_YELLOW);
}
void GpsUiRenderer::drawPlaybackHeader(const GpsUiModel& model) {
    frame_.fillRect(0,0,gps_header::IconsLeft,SettingsLayout::HeaderBottom,TFT_BLACK);
    const auto& view=model.data().browse();
    text(gps_header::StatusX,ViewHeaderTextY,view.playing?"PLAY":"PAUSE",view.playing?TFT_GREEN:TFT_YELLOW);
    text(60,ViewHeaderTextY,view.replay_reverse?"<":">");
    text(76,ViewHeaderTextY,replay::speedLabel(view));
}
void GpsUiRenderer::drawScreenName(const GpsUiModel& model) {
    const char* label=model.screenNameText();const auto role=TextRole::UI;
    // Cover only the status/clock for one second; body, controls and icons stay visible.
    frame_.fillRect(0,0,gps_header::IconsLeft,SettingsLayout::HeaderBottom,TFT_BLACK);
    font_.draw(frame_,gps_header::StatusX,ViewHeaderTextY,label,role,TFT_CYAN);
}
void GpsUiRenderer::drawHeaderStatus(const GpsUiModel& model) {
    frame_.fillRect(gps_header::IconsLeft,0,240-gps_header::IconsLeft,SettingsLayout::HeaderBottom,TFT_BLACK);
    if(model.alarmSet())for(unsigned y=0;y<alarm_icon::Height;++y)for(unsigned x=0;x<alarm_icon::Width;++x)
        if(alarm_icon::Rows[y]&(1u<<(alarm_icon::Width-1-x)))frame_.drawPixel(gps_header::AlarmX+x,gps_header::AlarmY+y,model.alarmRinging()?TFT_YELLOW:TFT_WHITE);
    usb_icon::draw(frame_,frame_usb_active_);
    drawSdAndBattery({frame_, font_}, model.battery(), model.sdAccessLit(),
                     sd_icon::unavailable(model.data().storage.card_state));
}

void GpsUiRenderer::updateUsbActivity(bool active, bool frame_available) {
    if (!header_visible_) return;
    if (frame_available && frame_usb_active_ != active) {
        usb_icon::draw(frame_,active);
        frame_usb_active_ = active;
    }
    if (lcd_usb_active_ != active) {
        // Patch the LCD without writing into a frame borrowed by CDC or Storage.
        display_.startWrite();
        usb_icon::draw(display_,active);
        display_.endWrite();
        lcd_usb_active_ = active;
    }
}

}  // namespace geoputer
