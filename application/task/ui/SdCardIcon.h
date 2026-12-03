#pragma once
#include "UiCanvas.h"
#include "../storage/StorageBaseTypes.h"
#include <cstdint>

namespace geoputer::sd_icon {
inline constexpr int X=166,Y=2,Width=12,Height=12;
inline constexpr int ReservedLeft=162,HeaderRight=158;
// Fixed 1-bit planes in Flash/DROM. Shape plus border, contacts and 3x5 SD label.
inline constexpr uint16_t Rows[Height]={
    0b000111111111,
    0b001111111111,
    0b011111111111,
    0b111111111111,
    0b111111111111,
    0b111111111111,
    0b111111111111,
    0b111111111111,
    0b111111111111,
    0b111111111111,
    0b111111111111,
    0b111111111111,
};
inline constexpr uint16_t InkRows[Height]={
    0b000111111111,
    0b001000000001,
    0b010010101001,
    0b100010101001,
    0b100000000001,
    0b101110110001,
    0b101000101001,
    0b101110101001,
    0b100010101001,
    0b101110110001,
    0b100000000001,
    0b111111111111,
};

inline constexpr bool unavailable(CardState state) {
    return state != CardState::Unknown && state != CardState::Mounted;
}

inline void draw(UiCanvas& canvas, bool active, bool unavailable) {
    const bool lit = active && !unavailable;
    const uint16_t ink = lit ? TFT_WHITE : TFT_DARKGREY;
    const uint16_t body = lit ? TFT_BLUE : TFT_BLACK;
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < Width; ++x) {
            const unsigned bit = 1u << (Width - 1 - x);
            if (Rows[y] & bit)
                canvas.drawPixel(X + x, Y + y, InkRows[y] & bit ? ink : body);
        }
    }
    if (unavailable) {
        // Replace the small SD letters with a warning inside the card outline.
        canvas.fillRect(X + 2, Y + 5, 8, 5, TFT_BLACK);
        canvas.fillRect(X + 5, Y + 4, 2, 4, TFT_YELLOW);
        canvas.fillRect(X + 5, Y + 9, 2, 2, TFT_YELLOW);
    }
}
} // namespace geoputer::sd_icon
