#pragma once

#include "PixelFont.h"
#include "UiShortcutGuide.h"
#include <utility>

namespace geoputer {

inline void drawShortcutArrow(UiCanvas& frame, int x, int y, UiKey direction, bool enabled) {
    const auto color = enabled ? TFT_WHITE : TFT_DARKGREY;
    const auto pixel = [&](int col, int row) {
        if (direction == UiKey::Down) row = 6 - row;
        else if (direction == UiKey::Left) std::swap(col, row);
        else if (direction == UiKey::Right) { std::swap(col, row); col = 6 - col; }
        frame.drawPixel(x + col, y + row, color);
    };
    for (int i = 0; i < 7; ++i) pixel(3, i);
    for (int i = 1; i < 4; ++i) { pixel(3 - i, i); pixel(3 + i, i); }
}

inline void drawShortcutGuide(UiCanvas& frame, PixelFont& font, const UiShortcutGuide& guide,const char* enter_label=nullptr) {
    frame.fillRect(0, 121, 240, 14, TFT_BLACK);
    int x = 4;
    for (unsigned i = 0; i < guide.size(); ++i) {
        const auto hint = guide[i];
        const auto color = hint.tone == ShortcutTone::Disabled ? TFT_DARKGREY :
                           hint.tone == ShortcutTone::Accent ? TFT_CYAN : TFT_WHITE;
        const auto drawKeycap = [&](const auto& rows, unsigned width, unsigned height) {
            for (unsigned y = 0; y < height; ++y)
                for (unsigned col = 0; col < width; ++col)
                    if (rows[y] & (uint32_t{1} << (width - 1 - col))) frame.drawPixel(x + col, 122 + y, color);
        };
        if (hint.key == UiKey::Escape) drawKeycap(escape_icon::Rows, escape_icon::Width, escape_icon::Height);
        else if (hint.key == UiKey::Enter) drawKeycap(enter_icon::Rows, enter_icon::Width, enter_icon::Height);
        else if (const auto character = shortcutCharacter(hint.key)) {
            const char label[] = {character, 0};
            font.draw(frame, x, 124, label, TextRole::UI, color);
        } else drawShortcutArrow(frame, x, 124, hint.key, hint.tone != ShortcutTone::Disabled);
        x += shortcutWidth(hint.key);
        if(hint.key==UiKey::Enter && enter_label) {
            font.draw(frame,x+4,124,enter_label,TextRole::UI,color);
            x+=8+PixelFont::width(enter_label,TextRole::UI);
        }
    }
}

} // namespace geoputer
