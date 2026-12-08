#pragma once
#include "GpsControls.h"
#include "ChoiceDialog.h"
#include "ScreenPainter.h"

namespace geoputer {

inline void drawGpsControl(ScreenPainter& painter, const ChoiceDialog& dialog,
                           RecordingState state, UiLanguage language) {
    auto& canvas = painter.canvas();
    const bool ja = language == UiLanguage::Japanese;
    const auto role = ja ? TextRole::UiLarge : TextRole::Ascii8x16;
    canvas.fillRect(8,34,224,70,TFT_BLACK);
    canvas.drawFastHLine(8,34,224,TFT_WHITE);
    canvas.drawFastHLine(8,103,224,TFT_WHITE);
    const char* title = ja ? "GPS・記録の操作" : "GPS / Logger control";
    painter.drawText((240-PixelFont::width(title,role))/2,42,title,role,TFT_YELLOW);
    painter.text(24,64,state == RecordingState::Stopped ? "START LOG / GPS ACTIVE" :
        state == RecordingState::Paused ? "STOP / RESUME LOG" : "STOP / PAUSE LOG",TFT_LIGHTGREY);
    for (unsigned i=0; i<dialog.choices(); ++i) {
        const auto* label = gpsControlLabel(gpsControlAction(state,i),ja);
        const int center = dialog.choices() == 1 ? 120 : 64+int(i)*112;
        const int x = center-PixelFont::width(label,role)/2;
        const auto color = !dialog.choiceEnabled(i) ? TFT_DARKGREY : dialog.choice()==i ? TFT_CYAN : TFT_WHITE;
        painter.drawText(x,81,label,role,color);
        if (dialog.choice()==i) canvas.drawFastHLine(x,99,PixelFont::width(label,role),TFT_CYAN);
    }
}

} // namespace geoputer
