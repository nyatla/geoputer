#pragma once
#include "../../task/ui/UiFrameBuffer.h"
#include "../../task/ui/UsbActivityIcon.h"
#include "../../task/ui/PixelFont.h"
#include "../../wifi/WifiQrCode.h"
#include "../wifi/WifiUiModel.h"
#include "../usb/UsbUiModel.h"
namespace geoputer {
class BleUiModel;
struct BootCheck;
class PanelRenderer {
public:
 explicit PanelRenderer(M5GFX& display):display_(display),frame_(&display),font_(display){}
 bool begin(void* memory,size_t bytes,uint8_t depth=config::UiColorDepth){display_.setRotation(1);return display_.width()==240 && display_.height()==135 && frame_.begin(depth,memory,bytes)&&font_.begin();}
 void setBacklight(uint8_t percent) { display_.setBrightness(percent * 255 / 100); }
 void draw(const WifiUiModel& model,const wifi::QrCode& qr, const StartupDisplay& startup = {});
 void draw(const UsbUiModel& model, const StartupDisplay& startup = {});
 void draw(const BleUiModel& model, const StartupDisplay& startup = {});
 void prepareUsbActivity(bool active) { usb_.prepareFrame(active); }
 void updateUsbActivity(bool active,bool available) { usb_.update(display_,frame_,active,available); }
private:
 usb_icon::Indicator usb_;
 void beginFrame(uint8_t brightness, bool dimmed);
 void text(int x, int y, const char* text, uint16_t color = TFT_WHITE);
 void header(BatteryStatus battery,bool active,bool sd_unavailable,bool show_sd=true);
 void dialogFrame(int top, int bottom);
 void dialog(const ChoiceDialog& dialog,UiLanguage language);
 void pairingDialog(const BleUiModel& model);
 template<class Model>void present(const Model& model,bool sd_unavailable,bool show_sd=true);
 template<class Model>bool drawStartup(const Model& model,const char* mode,BootCheck sd,const StartupDisplay& startup);
 void drawClock(const ClockEntryModel& model, UiLanguage language);
 M5GFX& display_;UiCanvas frame_;PixelFont font_;
};
}
