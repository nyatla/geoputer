#pragma once
#include "UiCanvas.h"

namespace geoputer::usb_icon {

inline constexpr int X = 153, Y = 2, Width = 12, Height = 12;

template<class Canvas>
void draw(Canvas& canvas, bool active) {
    canvas.fillRect(X,Y,Width,Height,TFT_BLACK);
    if (!active) return;
    canvas.drawRect(X+2,Y+1,8,4,TFT_WHITE);
    canvas.drawRect(X+1,Y+4,10,4,TFT_WHITE);
    canvas.fillRect(X+5,Y+8,2,3,TFT_WHITE);
    canvas.drawPixel(X+4,Y+2,TFT_YELLOW);
    canvas.drawPixel(X+7,Y+2,TFT_YELLOW);
}

class Indicator {
public:
    void prepareFrame(bool active) { frame_active_ = lcd_active_ = active; }
    void drawHeader(UiCanvas& frame) const { draw(frame,frame_active_); }

    template<class Display>
    void update(Display& display, UiCanvas& frame, bool active, bool frame_available) {
        if (frame_available && frame_active_ != active) {
            draw(frame,active);
            frame_active_ = active;
        }
        // CDC or Storage may still own the sprite. Patch the LCD independently.
        if (lcd_active_ != active) {
            display.startWrite();
            draw(display,active);
            display.endWrite();
            lcd_active_ = active;
        }
    }
private:
    bool frame_active_ = false, lcd_active_ = false;
};

} // namespace geoputer::usb_icon
