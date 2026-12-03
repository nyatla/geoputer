#pragma once

#include "PixelFont.h"
#include <cstring>

namespace geoputer {

enum class ScreenInk : uint8_t { White, Muted, Warning, Error };

class ScreenPainter {
public:
    ScreenPainter(UiCanvas& canvas, PixelFont& font) : canvas_(canvas), font_(font) {}

    UiCanvas& canvas() const { return canvas_; }
    void drawText(int x, int y, const char* value, TextRole role, uint16_t color = TFT_WHITE) {
        font_.draw(canvas_, x, y, value, role, color);
    }
    void text(int x, int y, const char* value, uint16_t color = TFT_WHITE) {
        drawText(x, y, value, TextRole::UI, color);
    }
    void childMarker(int y, uint16_t color = TFT_WHITE) {
        text(228, y + 4, ">", color);
    }
    void valueText(int left, int right, int y, const char* value, uint16_t color = TFT_WHITE) {
        if (static_cast<int>(std::strlen(value)) * 8 > right - left) value = "OVR";
        text(right - static_cast<int>(std::strlen(value)) * 8, y, value, color);
    }
    void largeText(int x, int y, const char* value, uint16_t color = TFT_WHITE) {
        drawText(x, y, value, TextRole::UiLarge, color);
    }
    void paintText(int x, int y, const char* value, TextRole role = TextRole::UI, ScreenInk ink = ScreenInk::White) {
        const auto color = ink == ScreenInk::Muted ? TFT_LIGHTGREY :
                           ink == ScreenInk::Warning ? TFT_YELLOW :
                           ink == ScreenInk::Error ? TFT_RED : TFT_WHITE;
        font_.draw(canvas_, x, y, value, role, color);
    }
    void paintProgress(int x, int y, int width, int height, uint32_t completed, uint32_t total);

private:
    UiCanvas& canvas_;
    PixelFont& font_;
};

} // namespace geoputer
