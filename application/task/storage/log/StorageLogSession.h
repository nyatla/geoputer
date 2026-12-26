#pragma once

#include "LogWriter.h"

namespace geoputer {

// A mode's Storage task owns this component together with the SD mount.
// The writer also exposes its synchronized append path to the application.
class StorageLogSession {
public:
    enum class FlushResult { Idle, Saved, Failed };

    explicit StorageLogSession(StorageObserver* observer = nullptr,
                               std::string_view directory = config::LogDirectory)
        : writer_(directory, observer) {}

    LogWriter& writer() { return writer_; }
    const LogWriter& writer() const { return writer_; }

    bool retryDue(uint32_t now) const {
        return static_cast<int32_t>(now - retry_at_) >= 0;
    }

    // Take the snapshot before sampling now, so concurrent App appends
    // cannot give the snapshot a buffer timestamp newer than now.
    FlushResult flush(const LogSnapshot& log, uint32_t now, uint32_t interval_ms, bool force = false) {
        const bool due = log.buffered && now - log.buffer_since_ms >= interval_ms;
        if ((!force && !writer_.needsFlush() && !due) || !retryDue(now)) return FlushResult::Idle;
        const bool ok = writer_.flush(now);
        retry_at_ = ok ? now : now + 5000;
        return ok ? FlushResult::Saved : FlushResult::Failed;
    }

private:
    LogWriter writer_;
    uint32_t retry_at_ = 0;
};

} // namespace geoputer
