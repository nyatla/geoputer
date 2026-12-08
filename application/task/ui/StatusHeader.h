#pragma once

#include "ScreenPainter.h"
#include "SdCardIcon.h"
#include "UiPrimitives.h"
#include <cstdio>

namespace geoputer {

inline void drawSdAndBattery(ScreenPainter painter, BatteryStatus battery, bool active, bool unavailable, bool show_sd=true) {
    auto& canvas = painter.canvas();
    if (show_sd) sd_icon::draw(canvas, active, unavailable);
    const uint16_t frame_color = battery.charge_known && battery.charging ? TFT_CYAN : TFT_WHITE;
    const uint16_t fill_color = battery.percent >= 0 && battery.percent <= 10 ? TFT_RED :
        battery.percent >= 0 && battery.percent <= 20 ? TFT_YELLOW : TFT_GREEN;
    canvas.drawRect(180, 3, 18, 10, frame_color);
    canvas.fillRect(198, 6, 2, 4, frame_color);

    char level[8];
    if (battery.percent >= 0) {
        const unsigned bars = battery.percent == 0 ? 0 : (battery.percent + 24) / 25;
        for (unsigned i = 0; i < bars; ++i) canvas.fillRect(182 + i * 4, 5, 3, 6, fill_color);
        std::snprintf(level, sizeof(level), "%d%%", battery.percent);
    } else {
        std::snprintf(level, sizeof(level), "--%%");
    }
    painter.valueText(204, 236, 4, level, battery.percent >= 0 && battery.percent <= 20 ? fill_color : TFT_WHITE);
}

} // namespace geoputer
