#pragma once
#include "../../task/ui/UiFrameBuffer.h"
#include "../../task/ui/PixelFont.h"
#include "../../wifi/WifiQrCode.h"
#include "../wifi/WifiUiModel.h"
#include "../usb/UsbUiModel.h"
namespace geoputer {
class PanelRenderer {
public:
 explicit PanelRenderer(M5GFX& display):display_(display),frame_(&display),font_(display){}
 bool begin(void* memory,size_t bytes,uint8_t depth=config::UiColorDepth){display_.setRotation(1);return display_.width()==240 && display_.height()==135 && frame_.begin(depth,memory,bytes)&&font_.begin();}
 void draw(const WifiUiModel& model,const wifi::QrCode& qr);
 void draw(const UsbUiModel& model);
private:
 void beginFrame(uint8_t brightness, bool dimmed);
 void text(int x, int y, const char* text, uint16_t color = TFT_WHITE);
 void header(BatteryStatus battery,bool active,bool sd_unavailable);
 void dialog(const ChoiceDialog& dialog,UiLanguage language);
 template<class Model>void present(const Model& model,bool sd_unavailable);
 void drawClock(const ClockEntryModel& model, UiLanguage language);
 M5GFX& display_;UiCanvas frame_;PixelFont font_;
};
}
