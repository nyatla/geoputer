#pragma once

#include <cstddef>
#include <cstdint>
#include "../../Config.h"
#include "ScreenshotCapture.h"

namespace geoputer {
// Sprite palette in RGB565, in the order used by the renderer and BMP encoder.
inline constexpr uint16_t UiPaletteRgb565[] = {
    0x0000, 0xffff, 0x7bef, 0xd69a, 0x07ff, 0xf800, 0x07e0, 0x001f, 0xffe0
};

// System-owned backing storage borrowed by the active UI task.
constexpr size_t uiFrameBufferBytes(uint8_t depth) {
    return 240 * 135 * depth / 8 + (depth == 16 ? 2 : 1);
}
struct UiFrameBuffer {
    alignas(4) uint8_t data[(uiFrameBufferBytes(config::UiColorDepth) + 3) & ~size_t(3)]{};
    ScreenshotCapture screenshot;
};
} // namespace geoputer
