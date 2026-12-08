#include "ScreenshotFile.h"
#include "ScreenshotBmp.h"
#include "StorageFs.h"
#include "../gps/GpsTime.h"
#include "../ui/UiFrameBuffer.h"
#include "../../utils/SystemClock.h"

namespace geoputer {
namespace {

bool writeBitmap(FIL& file, const uint8_t* pixels) {
    const auto write = [&file](const uint8_t* bytes, unsigned count) {
        UINT written = 0;
        return f_write(&file, bytes, count, &written) == FR_OK && written == count;
    };
    return writeScreenshotBmp<config::UiColorDepth>(pixels, UiPaletteRgb565, write);
}

} // namespace

ScreenshotResult saveScreenshotFile(uint8_t drive, const uint8_t* pixels) {
    uint64_t utc;
    char time[16];
    if (!pixels || drive == 0xff || !systemClockUtcNow(utc) ||
        !formatLocalFilenameTime(utc, localUtcOffsetHours(), time, sizeof(time)))
        return ScreenshotResult::Failed;
    char folder[32], target[64], staging[64];
    const int length = std::snprintf(folder, sizeof(folder), "%u:%s/screenshot",
                                     unsigned(drive), config::DataRoot + sizeof("/sd") - 1);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(folder)) return ScreenshotResult::Failed;
    const auto directory = f_mkdir(folder);
    if (directory != FR_OK && directory != FR_EXIST) return ScreenshotResult::Failed;

    FIL file;
    for (unsigned number = 0; number < 1000; ++number) {
        std::snprintf(target, sizeof(target), "%s/%s_%u.bmp", folder, time, number);
        const auto existing = f_stat(target, nullptr);
        if (existing == FR_OK) continue;
        if (existing != FR_NO_FILE) break;

        std::snprintf(staging, sizeof(staging), "%s/%s_%u.tmp", folder, time, number);
        const auto opened = f_open(&file, staging, FA_WRITE | FA_CREATE_NEW);
        if (opened == FR_EXIST) continue;
        if (opened != FR_OK) break;

        const bool written = writeBitmap(file, pixels);
        const bool closed = f_close(&file) == FR_OK;
        if (written && closed && f_rename(staging, target) == FR_OK) return ScreenshotResult::Saved;
        f_unlink(staging);
        break;
    }
    return ScreenshotResult::Failed;
}

} // namespace geoputer
