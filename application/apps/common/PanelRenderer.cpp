#include "PanelRenderer.h"
#include "../usb/UsbScreen.h"
#include "../wifi/WifiScreen.h"
#include "../../task/ui/ClockEntryLayout.h"
#include "../../task/ui/SdCardIcon.h"
#include "../../task/ui/ShortcutRenderer.h"
#include "../../task/ui/ResultDialog.h"
#include "../../task/ui/SettingsText.h"
#include <cstdio>
namespace geoputer {

void PanelRenderer::beginFrame(uint8_t brightness, bool dimmed) {
    display_.setBrightness(brightness * 255 / 100);
    frame_.setDimmed(dimmed);
    frame_.fillSprite(TFT_BLACK);
    frame_.drawFastHLine(0,SettingsLayout::HeaderBottom,240,TFT_DARKGREY);
}

void PanelRenderer::text(int x, int y, const char* text, uint16_t color) {
    ScreenPainter{frame_, font_}.text(x, y, text, color);
}

void PanelRenderer::drawClock(const ClockEntryModel& model,UiLanguage language) {
    const bool japanese=language==UiLanguage::Japanese;
    text(4,SettingsLayout::HeaderTextY,model.waiting()?"GEOPUTER":"SET CLOCK",model.waiting()?TFT_CYAN:TFT_LIGHTGREY);
    frame_.drawFastHLine(0,118,240,TFT_DARKGREY);
    ScreenPainter painter{frame_,font_};
    if(model.waiting()) {
        text(76,SettingsLayout::HeaderTextY,"STARTUP",TFT_LIGHTGREY);
        drawClockWait(painter,japanese);
        return;
    }
    const char* gps_label=model.gpsChoice() ? clockGpsLabel(japanese) : nullptr;
    const char* hint=clockAcquisitionHint(model.acquisition());
    if (!hint) hint="TIME REQUIRED";
    drawClockEntry(painter,model.editor(),model.row(),japanese,gps_label,hint,true);
}
void PanelRenderer::header(BatteryStatus battery,bool active,bool sd_unavailable) {
    frame_.fillRect(sd_icon::ReservedLeft,0,240-sd_icon::ReservedLeft,SettingsLayout::HeaderBottom,TFT_BLACK);
    sd_icon::draw(frame_, active, sd_unavailable);
    char line[8];
    const uint16_t battery_frame = battery.charge_known && battery.charging ? TFT_CYAN : TFT_WHITE;
    const uint16_t battery_fill = battery.percent >= 0 && battery.percent <= 10 ? TFT_RED :
        battery.percent >= 0 && battery.percent <= 20 ? TFT_YELLOW : TFT_GREEN;
    frame_.drawRect(180, 3, 18, 10, battery_frame);
    frame_.fillRect(198, 6, 2, 4, battery_frame);
    if (battery.percent >= 0) {
        const unsigned bars = battery.percent == 0 ? 0 : (battery.percent + 24) / 25;
        for (unsigned i = 0; i < bars; ++i) frame_.fillRect(182 + i * 4, 5, 3, 6, battery_fill);
        std::snprintf(line, sizeof(line), "%d%%", battery.percent);
    } else std::snprintf(line, sizeof(line), "--%%");
    ScreenPainter{frame_, font_}.valueText(204,236,4,line,battery.percent >= 0 && battery.percent <= 20 ? battery_fill : TFT_WHITE);
}
void PanelRenderer::dialog(const ChoiceDialog& d,UiLanguage language){
 const bool ja=language==UiLanguage::Japanese;const auto role=ja?TextRole::UiLarge:TextRole::Ascii8x16;
 if(d.kind()==DialogKind::DisconnectUsbForExport) {
  constexpr int top=26;frame_.fillRect(8,top,224,88,TFT_BLACK);frame_.drawFastHLine(8,top,224,TFT_WHITE);frame_.drawFastHLine(8,113,224,TFT_WHITE);
  const char* first=ja?"USB接続を中断して":"Disconnect USB";
  const char* second=ja?"続けますか？":"and continue?";
  font_.draw(frame_,(240-PixelFont::width(first,role))/2,38,first,role,TFT_YELLOW);
  font_.draw(frame_,(240-PixelFont::width(second,role))/2,56,second,role,TFT_WHITE);
  font_.draw(frame_,d.selected()?128:32,84,">",role,TFT_CYAN);
  font_.draw(frame_,56,84,ja?"取消":"Cancel",role,d.selected()?TFT_WHITE:TFT_CYAN);
  font_.draw(frame_,152,84,ja?"続行":"Continue",role,d.selected()?TFT_CYAN:TFT_WHITE);
  return;
 }
 const char* title=d.kind()==DialogKind::RegenerateWifi?(ja?"パスワード再生成？":"Renew password?"):d.kind()==DialogKind::ExitWifiMode?(ja?"Wi-Fiを終了？":"Exit Wi-Fi mode?"):(ja?"USBモードを終了？":"Exit USB mode?");
 const char* detail=d.kind()==DialogKind::RegenerateWifi?(ja?"接続を切り再起動します":"Disconnect and restart Wi-Fi"):d.kind()==DialogKind::ExitWifiMode?(ja?"転送を中断して再起動":"Stop transfers and restart"):nullptr;
 const int top=34;frame_.fillRect(8,top,224,73,TFT_BLACK);frame_.drawFastHLine(8,top,224,TFT_WHITE);frame_.drawFastHLine(8,106,224,TFT_WHITE);
 font_.draw(frame_,(240-PixelFont::width(title,role))/2,detail?40:50,title,role,TFT_YELLOW);
 if(detail)font_.draw(frame_,(240-PixelFont::width(detail,role))/2,60,detail,role,TFT_WHITE);
 font_.draw(frame_,(d.selected()?152:56)-(ja?24:16),84,">",role,TFT_CYAN);font_.draw(frame_,56,84,ja?"取消":"Cancel",role,d.selected()?TFT_WHITE:TFT_CYAN);
 font_.draw(frame_,152,84,d.kind()==DialogKind::RegenerateWifi?(ja?"再生成":"Renew"):(ja?"終了":"Exit"),role,d.selected()?TFT_CYAN:TFT_WHITE);
}
template<class Model>void PanelRenderer::present(const Model& model,bool sd_unavailable){
 frame_.setDimmed(false);
 if(const auto* error=model.resultError()) {
    const auto language=model.data().settings.language;
    drawResult(frame_,font_,settingsMessage(language,error),language==UiLanguage::Japanese);
 }
 else if(model.confirming())dialog(model.dialog(),model.data().settings.language);
 drawShortcutGuide(frame_, font_, model.shortcutGuide());
 header(model.battery(),model.sdAccessLit(),sd_unavailable);frame_.pushSprite(0,0);
}
void PanelRenderer::draw(const WifiUiModel& model, const wifi::QrCode& qr) {
    const auto& data = model.data();
    beginFrame(data.settings.brightness, model.confirming() || model.resultError());
    if (data.clock.required) drawClock(model.clockEntry(), data.settings.language);
    else {
        ScreenPainter painter{frame_, font_};
        WifiScreen::draw(painter, model, qr);
    }
    present(model,sd_icon::unavailable(data.storage.card_state));
}

void PanelRenderer::draw(const UsbUiModel& model) {
    const auto& data = model.data();
    beginFrame(data.settings.brightness, (!data.clock.required && model.confirming()) || model.resultError());
    if (data.clock.required) drawClock(model.clockEntry(), data.settings.language);
    else {
        ScreenPainter painter{frame_, font_};
        UsbScreen::draw(painter, model);
    }
    const auto& usb = data.storage.usb;
    present(model,data.storage.revision && (!usb.ready || usb.io_error));
}

} // namespace geoputer
