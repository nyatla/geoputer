#pragma once

#include "PixelFont.h"
#include "../../utils/UiTextClip.h"

namespace geoputer {

// Result text is a static literal. The dialog borrows it until dismissal.
inline void drawResult(UiCanvas& canvas, PixelFont& font, const char* text, bool japanese,
                       ResultTone tone = ResultTone::Error) {
    constexpr int Width = 240, ContentWidth = 216, MaxLines = 3;
    const auto role = japanese ? TextRole::UiLarge : TextRole::Ascii8x16;
    char lines[MaxLines][55]{};
    unsigned count = 0;
    while (*text && count < MaxLines) {
        const char* end = text;
        const char* space = nullptr;
        unsigned width = 0;
        while (*end && *end != '\n') {
            const auto first = static_cast<unsigned char>(*end);
            const unsigned pixels = japanese || first >= 128 ? 16 : 8;
            if (width + pixels > ContentWidth) break;
            if (*end == ' ' && end != text) space = end;
            width += pixels;
            end += utf8CharacterBytes(first);
        }
        auto& line = lines[count++];
        if (*end && *end != '\n' && count == MaxLines) {
            clipUiText(text, japanese, line, sizeof(line), ContentWidth);
            break;
        }
        if (!japanese && *end && *end != '\n' && space) end = space;
        std::memcpy(line, text, end - text);
        text = end;
        while (*text == ' ' || *text == '\n') ++text;
    }

    const int top = count > 2 ? 18 : 22;
    const int bottom = count > 2 ? 116 : 112;
    const int icon_y = top + 7;
    constexpr int center = 119;
    canvas.fillRect(0, top, Width, bottom - top + 1, TFT_BLACK);
    canvas.drawFastHLine(8, top, 224, TFT_WHITE);
    canvas.drawFastHLine(8, bottom, 224, TFT_WHITE);
    if (tone == ResultTone::Error) {
        for (int y = 0; y < 17; ++y) {
            const int half = y * 11 / 16;
            canvas.drawFastHLine(center - half, icon_y + y, 2 * half + 1, TFT_YELLOW);
        }
        canvas.fillRect(center - 1, icon_y + 5, 3, 6, TFT_BLACK);
        canvas.fillRect(center - 1, icon_y + 13, 3, 2, TFT_BLACK);
    } else {
        canvas.drawRect(center - 8, icon_y, 17, 17, TFT_CYAN);
        canvas.fillRect(center - 1, icon_y + 3, 3, 2, TFT_CYAN);
        canvas.fillRect(center - 1, icon_y + 7, 3, 7, TFT_CYAN);
    }

    const int first_y = count == 1 ? 58 : count == 2 ? 50 : 45;
    for (unsigned i = 0; i < count; ++i)
        font.draw(canvas, (Width - PixelFont::width(lines[i], role)) / 2,
                  first_y + 17 * i, lines[i], role, TFT_WHITE);
    constexpr char Prompt[] = "HIT ANY KEY TO CONTINUE";
    font.draw(canvas, (Width - PixelFont::width(Prompt, TextRole::UI)) / 2,
              bottom - (count > 2 ? 14 : 17), Prompt, TextRole::UI, TFT_LIGHTGREY);
}

} // namespace geoputer
