#include "PixelFont.h"
#include "Shinonome.h"
#include "EllipsisGlyph.h"
#include "../../PlaceText.h"
#include "../../utils/Ellipsis.h"
#include <cstring>

namespace geoputer {

bool PixelFont::begin() {
    glyph_.setColorDepth(1);
    glyph_.setBuffer(glyph_buffer_, 8, 16, 1);
    const uint16_t colors[] = {TFT_BLACK, TFT_WHITE};
    if (!glyph_.createPalette(colors, 2)) return false;
    glyph_.setTextDatum(top_left);
    glyph_.setTextColor(TFT_WHITE, TFT_BLACK);
    return true;
}

int PixelFont::width(const char* text, TextRole role) {
    int result = 0;
    while (*text) {
        const auto first = static_cast<unsigned char>(*text);
        const int length = first < 0x80 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
        for (int i = 0; i < length; ++i)
            if (!text[i] || (i && (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80)) return result;
        result += isEllipsis(text) ? (role == TextRole::UI || role == TextRole::Ascii8x16 ? 8 : 16) :
            role == TextRole::Place ? placeCharacterWidth(first) :
            role == TextRole::UI || (role == TextRole::Ascii8x16 && first < 0x80) ? 8 : 16;
        text += length;
    }
    return result;
}

void PixelFont::draw(UiCanvas& target, int x, int y, const char* text,
                     TextRole role, uint16_t color) {
    while (*text) {
        const auto first = static_cast<unsigned char>(*text);
        if (role == TextRole::Place && first == ' ') { x += 8; ++text; continue; }
        if (isEllipsis(text)) {
            const bool narrow = role == TextRole::UI || role == TextRole::Ascii8x16;
            const int cell = narrow ? 8 : 16;
            const int height = role == TextRole::UI ? 8 : 16;
            if (x + cell > target.width()) break;
            for (int row = 0; row < height; ++row) {
                const uint16_t bits = narrow ? (height == 8 ? ellipsis_glyph::Narrow8[row] : ellipsis_glyph::Narrow16[row]) :
                    ellipsis_glyph::Wide16[row];
                for (int col = 0; col < cell; ++col)
                    if (bits & (narrow ? (0x80u >> col) : (0x8000u >> col))) target.drawPixel(x + col, y + row, color);
            }
            text += EllipsisBytes;
            x += cell;
            continue;
        }
        const bool ascii16 = role == TextRole::Ascii8x16 && first < 0x80;
        const int cell = role == TextRole::UI || ascii16 ? 8 : 16;
        const int height = role == TextRole::UI ? 8 : 16;
        if (x + cell > target.width()) break;
        const int length = first < 0x80 ? 1 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : 4;
        char character[5]{};
        uint32_t codepoint = first & (length == 1 ? 0x7F : length == 2 ? 0x1F : length == 3 ? 0x0F : 0x07);
        bool valid = true;
        for (int i = 0; i < length; ++i) {
            if (!text[i] || (i > 0 && (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80)) {
                valid = false;
                break;
            }
            character[i] = text[i];
            if (i > 0) codepoint = (codepoint << 6) | (static_cast<unsigned char>(text[i]) & 0x3F);
        }
        if (!valid) break;

        if (cell == 16) {
            const auto* rows = shinonomeGlyph(codepoint);
            for (int row = 0; row < 16; ++row)
                for (int col = 0; col < 16; ++col)
                    if (rows[row] & (0x8000u >> col)) target.drawPixel(x + col, y + row, color);
            text += length;
            x += cell;
            continue;
        }

        glyph_.fillSprite(TFT_BLACK);
        glyph_.setTextSize(1);
        glyph_.setFont(ascii16 ? static_cast<const lgfx::IFont*>(&fonts::AsciiFont8x16) :
                       first < 0x80 ? static_cast<const lgfx::IFont*>(&fonts::Font8x8C64)
                                   : static_cast<const lgfx::IFont*>(&fonts::lgfxJapanGothic_8));
        glyph_.drawString(character, 0, 0);
        for (int row = 0; row < height; ++row) {
            for (int col = 0; col < cell; ++col) {
                if (glyph_.readPixel(col, row)) target.drawPixel(x + col, y + row, color);
            }
        }
        text += length;
        x += cell;
    }
}

void PixelFont::drawLargeDigits(UiCanvas& target, int x, int y, const char* digits, uint16_t color) {
    constexpr int Scale = LargeDigitWidth / 8;
    glyph_.setFont(&fonts::AsciiFont8x16);
    glyph_.setTextSize(1);
    for (; *digits; ++digits, x += LargeDigitWidth) {
        const char digit[] = {*digits, 0};
        glyph_.fillSprite(TFT_BLACK);
        glyph_.drawString(digit, 0, 0);
        for (int row = 0; row < 16; ++row)
            for (int col = 0; col < 8; ++col)
                if (glyph_.readPixel(col, row))
                    target.fillRect(x + col * Scale, y + row * Scale, Scale, Scale, color);
    }
}

}  // namespace geoputer
