#pragma once

#include <M5GFX.h>
#include "PixelFont.h"
#include "GpsUiModel.h"
#include "../../Config.h"
#include "../../StartupTypes.h"

namespace geoputer {

class GpsUiRenderer {
public:
    explicit GpsUiRenderer(M5GFX& display) : display_(display), frame_(&display), font_(display) {}
    bool begin(uint8_t color_depth = config::UiColorDepth, void* buffer = nullptr, size_t capacity = 0);
    void draw(const GpsUiModel& model, const StartupDisplay& startup = {}, bool usb_active = false);
    void updateUsbActivity(bool active, bool frame_available);

private:
    void drawBody(const GpsUiModel& model, const UiSnapshot& content, const Settings& settings, const StartupDisplay& startup);
    void present(const GpsUiModel& model,const UiSnapshot& content,UiLanguage language);
    void drawRuntimeHeader(const GpsUiModel& model);
    void drawPlaybackHeader(const GpsUiModel& model);
    void drawScreenName(const GpsUiModel& model);
    void drawHeaderStatus(const GpsUiModel& model);

    void text(int x, int y, const char* value, uint16_t color = TFT_WHITE);
    void drawDialog(const GpsUiModel& model,const UiSnapshot& content,UiLanguage language);
    M5GFX& display_;
    UiCanvas frame_;
    PixelFont font_;
    bool header_visible_ = false;
    bool frame_usb_active_ = false, lcd_usb_active_ = false;
};

}  // namespace geoputer
