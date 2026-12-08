#pragma once

#include <atomic>
#include <cstdint>

namespace geoputer {

enum class ScreenshotResult : uint8_t {
    Idle, Pending, Saved, NoCard, CardUnavailable, Busy, Failed, Unsupported
};

// UI owns the displayed pixels. A pending request keeps them read-only until
// Application returns the result of the synchronous Storage call.
class ScreenshotCapture {
public:
    void request() {
        if (state_.load(std::memory_order_relaxed) == ScreenshotResult::Idle)
            state_.store(ScreenshotResult::Pending, std::memory_order_release);
    }
    bool pending() const { return state_.load(std::memory_order_acquire) == ScreenshotResult::Pending; }
    void complete(ScreenshotResult result) { state_.store(result, std::memory_order_release); }
    ScreenshotResult takeResult() {
        const auto result = state_.load(std::memory_order_acquire);
        if (result == ScreenshotResult::Pending || result == ScreenshotResult::Idle)
            return ScreenshotResult::Idle;
        state_.store(ScreenshotResult::Idle, std::memory_order_relaxed);
        return result;
    }
private:
    std::atomic<ScreenshotResult> state_{ScreenshotResult::Idle};
};

inline const char* screenshotError(ScreenshotResult result, bool japanese) {
    switch (result) {
    case ScreenshotResult::NoCard: return japanese ? "SDカードがありません" : "No SD card";
    case ScreenshotResult::CardUnavailable: return japanese ? "SDカードを利用できません" : "SD card unavailable";
    case ScreenshotResult::Busy: return japanese ? "SDカード使用中" : "SD card busy";
    case ScreenshotResult::Failed: return japanese ? "画面を保存できません" : "Screenshot save failed";
    case ScreenshotResult::Unsupported: return japanese ? "画面保存は未対応です" : "Screenshot unavailable";
    default: return nullptr;
    }
}

} // namespace geoputer
