#include "PanelRenderer.h"
#include "../usb/UsbScreen.h"
#include "../wifi/WifiScreen.h"
#include "../ble/BleScreen.h"
#include "../ble/BleUi.h"
#include "../../task/ui/ClockEntryLayout.h"
#include "../../task/ui/GpsControlLayout.h"
#include "../../task/ui/StatusHeader.h"
#include "../../task/ui/ShortcutRenderer.h"
#include "../../task/ui/ResultDialog.h"
#include "../../task/ui/SettingsText.h"
#include "../../task/ui/StartupScreen.h"
#include <cstdio>
namespace geoputer {
namespace {
constexpr int FooterTop = 118;
}

void PanelRenderer::beginFrame(uint8_t brightness, bool dimmed) {
    setBacklight(brightness);
    frame_.setDimmed(dimmed);
    frame_.fillSprite(TFT_BLACK);
    frame_.drawFastHLine(0,SettingsLayout::HeaderBottom,240,TFT_DARKGREY);
}

void PanelRenderer::text(int x, int y, const char* text, uint16_t color) {
    ScreenPainter{frame_, font_}.text(x, y, text, color);
}

void PanelRenderer::drawClock(const ClockEntryModel& model,UiLanguage language) {
    const bool japanese=language==UiLanguage::Japanese;
    text(4,SettingsLayout::HeaderTextY,"SET CLOCK",TFT_LIGHTGREY);
    frame_.drawFastHLine(0,FooterTop,240,TFT_DARKGREY);
    ScreenPainter painter{frame_,font_};
    const char* gps_label=model.gpsChoice() ? clockGpsLabel(japanese) : nullptr;
    const char* hint=clockAcquisitionHint(model.acquisition());
    if (!hint) hint="TIME REQUIRED";
    drawClockEntry(painter,model.editor(),model.row(),japanese,gps_label,hint,true);
}
void PanelRenderer::header(BatteryStatus battery,bool active,bool sd_unavailable,bool show_sd) {
    frame_.fillRect(sd_icon::ReservedLeft,0,240-sd_icon::ReservedLeft,SettingsLayout::HeaderBottom,TFT_BLACK);
    drawSdAndBattery({frame_, font_}, battery, active, sd_unavailable,show_sd);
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
 const char* title=d.kind()==DialogKind::RegenerateWifi?(ja?"パスワード再生成？":"Renew password?"):d.kind()==DialogKind::ExitWifiMode?(ja?"Wi-Fiを終了？":"Exit Wi-Fi mode?"):
    d.kind()==DialogKind::ForgetBlePeer?(ja?"ペアリング解除？":"Remove pairing?"):
    d.kind()==DialogKind::RestartSystem?(ja?"再起動しますか？":"Restart?"):
    d.kind()==DialogKind::ExitBleMode?(ja?"BLEを終了？":"Exit BLE mode?"):(ja?"USBモードを終了？":"Exit USB mode?");
 const char* detail=d.kind()==DialogKind::RegenerateWifi?(ja?"接続を切り再起動します":"Disconnect and restart Wi-Fi"):
    d.kind()==DialogKind::ExitWifiMode?(ja?"転送を中断して再起動":"Stop transfers and restart"):
    (d.kind()==DialogKind::ExitBleMode || d.kind()==DialogKind::RestartSystem) && !d.actionEnabled()
        ? (ja?"先に記録を停止":"Stop logger first") : nullptr;
 const int top=34;frame_.fillRect(8,top,224,73,TFT_BLACK);frame_.drawFastHLine(8,top,224,TFT_WHITE);frame_.drawFastHLine(8,106,224,TFT_WHITE);
 font_.draw(frame_,(240-PixelFont::width(title,role))/2,detail?40:50,title,role,TFT_YELLOW);
 if(detail)font_.draw(frame_,(240-PixelFont::width(detail,role))/2,60,detail,role,TFT_WHITE);
 font_.draw(frame_,(d.selected()?152:56)-(ja?24:16),84,">",role,TFT_CYAN);font_.draw(frame_,56,84,ja?"取消":"Cancel",role,d.selected()?TFT_WHITE:TFT_CYAN);
 font_.draw(frame_,152,84,d.kind()==DialogKind::RegenerateWifi?(ja?"再生成":"Renew"):
    d.kind()==DialogKind::ForgetBlePeer?(ja?"解除":"Remove"):
    d.kind()==DialogKind::RestartSystem?(ja?"再起動":"Restart"):(ja?"終了":"Exit"),role,
            !d.actionEnabled()?TFT_DARKGREY:d.selected()?TFT_CYAN:TFT_WHITE);
}
template<class Model>void PanelRenderer::present(const Model& model,bool sd_unavailable,bool show_sd){
 frame_.setDimmed(false);
 frame_.drawFastHLine(0,FooterTop,240,TFT_DARKGREY);
 bool passkey_visible = false;
 if constexpr (std::is_same_v<Model,BleUiModel>) {
    passkey_visible = model.showingPasskey();
    if (passkey_visible) {
        constexpr int Top = 24, Bottom = 110;
        frame_.fillRect(8,Top,224,Bottom-Top+1,TFT_BLACK);
        frame_.drawFastHLine(8,Top,224,TFT_WHITE);
        frame_.drawFastHLine(8,Bottom,224,TFT_WHITE);
        const bool ja = model.data().settings.language == UiLanguage::Japanese;
        const auto role = ja ? TextRole::UiLarge : TextRole::Ascii8x16;
        const char* prompt = ja ? "接続先に入力" : "Enter PIN on your device";
        font_.draw(frame_,(240-PixelFont::width(prompt,role))/2,34,prompt,role,TFT_WHITE);
        char digits[7];
        std::snprintf(digits,sizeof(digits),"%06u",static_cast<unsigned>(model.data().ble.passkey % 1'000'000));
        font_.drawLargeDigits(frame_,(240-6*PixelFont::LargeDigitWidth)/2,53,digits,TFT_YELLOW);
    }
 }
 if(const auto* error=passkey_visible ? nullptr : model.resultError()) {
    const auto language=model.data().settings.language;
    drawResult(frame_,font_,settingsMessage(language,error),language==UiLanguage::Japanese,model.resultTone());
 }
 else if(!passkey_visible && model.confirming()) {
    if constexpr (std::is_same_v<Model,BleUiModel>) {
        if (model.dialog().kind()==DialogKind::GpsControl) {
            ScreenPainter painter{frame_,font_};
            drawGpsControl(painter,model.dialog(),model.data().recording.state,model.data().settings.language);
        } else dialog(model.dialog(),model.data().settings.language);
    } else dialog(model.dialog(),model.data().settings.language);
 }
 drawShortcutGuide(frame_, font_, model.shortcutGuide());
 header(model.battery(),model.sdAccessLit(),sd_unavailable,show_sd);frame_.pushSprite(0,0);
}
template<class Model>
bool PanelRenderer::drawStartup(const Model& model, const char* mode, BootCheck sd, const StartupDisplay& startup) {
    const auto& data = model.data();
    if (data.clock.phase == StartupPhase::Running && !data.clock.required) return false;
    const bool entry = data.clock.phase != StartupPhase::Hardware &&
                       data.clock.required && !model.clockEntry().waiting();
    if (entry) {
        drawClock(model.clockEntry(), data.settings.language);
    } else {
        ScreenPainter painter{frame_, font_};
        StartupScreen screen(painter, mode, startup, startup.source!=ClockSource::Unknown && !data.clock.required ? 8 : 7);
        screen.check("DISPLAY", {BootCheckState::Passed, "240X135"});
        screen.check("KEYBOARD", startup.keyboard_ready ? BootCheck{BootCheckState::Passed, "READY"} :
                                                           BootCheck{BootCheckState::Failed, "ERROR"});
        screen.check("NVS", BootStatus::settingsCheck(data.clock.nvs));
        screen.check("TASKS/Q", data.clock.tasks_ready ? BootCheck{BootCheckState::Passed, "READY"} :
                                                         BootCheck{BootCheckState::Failed, "TASK ERR"});
        screen.check("GPS", startupGpsCheck(data.clock.gps));
        const bool waiting = data.clock.required && data.clock.waiting_gps;
        if (data.clock.required && !waiting) screen.check("CLOCK", {BootCheckState::Pending, "WAIT"});
        else screen.clock(startup, waiting);
        screen.check("SD", sd);
    }
    frame_.setDimmed(false);
    if (const auto* error = model.resultError()) {
        const auto language = data.settings.language;
        drawResult(frame_, font_, settingsMessage(language, error), language == UiLanguage::Japanese);
    }
    drawShortcutGuide(frame_, font_, model.shortcutGuide());
    frame_.pushSprite(0,0);
    return true;
}

void PanelRenderer::draw(const WifiUiModel& model, const wifi::QrCode& qr, const StartupDisplay& startup) {
    const auto& data = model.data();
    beginFrame(model.backlight(model.brightness()), model.confirming() || model.resultError());
    const auto sd = data.clock.required ? BootCheck{BootCheckState::Pending, "WAIT FOR CLOCK"} :
        data.storage.card_state == CardState::Unknown ? BootCheck{BootCheckState::Checking, "MOUNTING"} :
        BootStatus::cardCheck(data.storage.card_state);
    if (drawStartup(model, "WI-FI", sd, startup)) return;
    {
        ScreenPainter painter{frame_, font_};
        WifiScreen::draw(painter, model, qr);
    }
    present(model,sd_icon::unavailable(data.storage.card_state));
}

void PanelRenderer::draw(const UsbUiModel& model, const StartupDisplay& startup) {
    const auto& data = model.data();
    beginFrame(model.backlight(model.brightness()), (!data.clock.required && model.confirming()) || model.resultError());
    const auto sd = data.clock.required ? BootCheck{BootCheckState::Pending, "WAIT FOR CLOCK"} :
        !data.storage.revision ? BootCheck{BootCheckState::Checking, "INITIALIZING"} :
        data.storage.usb.ready ? BootCheck{BootCheckState::Passed, "RAW MEDIA READY"} :
        BootCheck{BootCheckState::Failed, "SD ERROR"};
    if (drawStartup(model, "USB STORAGE", sd, startup)) return;
    {
        ScreenPainter painter{frame_, font_};
        UsbScreen::draw(painter, model);
    }
    const auto& usb = data.storage.usb;
    present(model,data.storage.revision && (!usb.ready || usb.io_error));
}

void PanelRenderer::draw(const BleUiModel& model, const StartupDisplay& startup) {
    beginFrame(model.backlight(model.brightness()), model.showingPasskey() || model.confirming() || model.resultError());
    if (drawStartup(model, "BLE", {BootCheckState::Pending, "AFTER CLOCK"}, startup)) return;
    ScreenPainter painter{frame_, font_};
    BleScreen::draw(painter, model);
    present(model,sd_icon::unavailable(model.data().storage.card));
}

} // namespace geoputer
