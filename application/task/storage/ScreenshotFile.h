#pragma once

#include "../ui/ScreenshotCapture.h"

namespace geoputer {

struct ScreenshotWrite {
    const uint8_t* pixels;
    ScreenshotResult result = ScreenshotResult::Failed;
};

ScreenshotResult saveScreenshotFile(uint8_t drive, const uint8_t* pixels);

} // namespace geoputer
