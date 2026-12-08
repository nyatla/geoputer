#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace geoputer {

// The 4-bit sprite uses the same high-nibble-first order as BMP. The optional
// RGB565 reference sprite uses big-endian pixels, so those bytes are reversed.
template<unsigned Depth, size_t PaletteSize, class Write>
bool writeScreenshotBmp(const uint8_t* pixels, const uint16_t (&palette)[PaletteSize], Write&& write) {
    static_assert(Depth == 4 || Depth == 16);
    static_assert(PaletteSize <= 16);
    constexpr unsigned Width = 240, Height = 135;
    constexpr unsigned RowBytes = Width * Depth / 8;
    constexpr unsigned PixelOffset = 54 + (Depth == 4 ? 16 * 4 : 3 * 4);
    constexpr unsigned PixelBytes = RowBytes * Height;
    static_assert(RowBytes % 4 == 0);
    alignas(4) uint8_t block[512]{};
    const auto put = [&](unsigned offset, uint32_t value, unsigned count = 4) {
        for (unsigned i = 0; i < count; ++i) block[offset + i] = value >> (8 * i);
    };
    block[0] = 'B';
    block[1] = 'M';
    put(2, PixelOffset + PixelBytes);
    put(10, PixelOffset);
    put(14, 40);
    put(18, Width);
    put(22, Height);
    put(26, 1, 2);
    put(28, Depth, 2);
    put(34, PixelBytes);
    if constexpr (Depth == 4) {
        put(46, 16);
        for (unsigned i = 0; i < PaletteSize; ++i) {
            const unsigned rgb = palette[i];
            const unsigned r = (rgb >> 11) & 31, g = (rgb >> 5) & 63, b = rgb & 31;
            put(54 + 4 * i, ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2));
        }
    } else {
        put(30, 3); // BI_BITFIELDS
        put(54, 0xf800);
        put(58, 0x07e0);
        put(62, 0x001f);
    }
    unsigned used = PixelOffset;
    for (unsigned y = Height; y != 0; --y) {
        const auto* row = pixels + (y - 1) * RowBytes;
        for (unsigned read = 0; read < RowBytes;) {
            const auto count = std::min<unsigned>(sizeof(block) - used, RowBytes - read);
            if constexpr (Depth == 4) std::memcpy(block + used, row + read, count);
            else for (unsigned i = 0; i < count; ++i) block[used + i] = row[(read + i) ^ 1u];
            read += count;
            used += count;
            if (used == sizeof(block)) {
                if (!write(block, used)) return false;
                used = 0;
            }
        }
    }
    return !used || write(block, used);
}

} // namespace geoputer
