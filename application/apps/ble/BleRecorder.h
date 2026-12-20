#pragma once
#include "BleLogTypes.h"
#include "BleLogBrowseTypes.h"
#include "BleGeo.h"
#include "../../Settings.h"
#include "../common/RecordingSession.h"
#include "../../task/storage/log/StorageLogSession.h"
#include "../../utils/Task.h"
#include <SPI.h>
#include <atomic>

namespace geoputer {

namespace ble { class BleStack; class NusService; }

struct BleLogWork {
    LogAction action = LogAction::Start;
    LogCommand command{};
};

class BleLogStorage final : public Task<BleLogWork,1>, private StorageObserver {
public:
    bool begin(const DatasetId& dataset, std::string_view language, ble::BleStack& stack, ble::NusService& nus);
    CardState card() const { return card_.load(); }
    SdAccessSnapshot activity();
    LogSnapshot snapshot() const { return session_.writer().snapshot(); }
    LogError append(const LogCommand& command, uint32_t now) { return session_.writer().append(command,now); }
    bool submit(const BleLogWork& work) { return inbox().send(work); }
    bool receive(LogError& result) { return results_.receive(result); }
    bool browse(const BleLogBrowseRequest& request) {
        if (browse_pending_) return false;
        browse_cancelled_.store(false);
        browse_pending_ = browse_inbox_.send(request);
        return browse_pending_;
    }
    bool browseResult(LogReadError& error) {
        if (!browse_results_.receive(error)) return false;
        browse_pending_ = false;
        return true;
    }
    void cancelBrowse() { browse_cancelled_.store(true); }
    void flushInterval(unsigned seconds) { flush_ms_.store(seconds * 1000); }
private:
    void run() override;
    CardState mount();
    void sdBegin() override;
    void sdEnd() override;
    void cacheState(RgCacheState, bool) override {}

    ble::BleStack* stack_ = nullptr;
    ble::NusService* nus_ = nullptr;
    ReadFileSlot read_file_;
    BleGeo geo_{read_file_};
    SPIClass spi_{FSPI};
    StorageLogSession session_{this};
    Queue<LogError,1> results_;
    Queue<BleLogBrowseRequest,1> browse_inbox_;
    Queue<LogReadError,1> browse_results_;
    bool browse_pending_ = false; // App task only. Cancel keeps the loan until completion.
    std::atomic<bool> browse_cancelled_{false};
    uint8_t drive_ = 0xff;
    std::atomic<CardState> card_{CardState::Unknown};
    std::atomic<uint32_t> flush_ms_{10000};
    ShortLock activity_lock_;
    SdAccessSnapshot activity_{};
    unsigned sd_depth_ = 0;
};

class BleRecorder {
public:
    void begin(unsigned flush_seconds, bool gps_available, const DatasetId& dataset, std::string_view language, ble::BleStack& stack, ble::NusService& nus);
    void tick(const GpsSnapshot& gps, const Settings& settings, uint32_t now);
    bool local(LogAction action, uint32_t target_session, bool clock_available);
    LogControlResult setTarget(LogTarget target, uint32_t session, bool supplied, bool clock_available);
    const BleLogView& view() const { return view_; }
    bool available() const { return ready_; }
    bool browse(const BleLogBrowseRequest& request) { return ready_ && storage_.browse(request); }
    bool browseResult(LogReadError& error) { return storage_.browseResult(error); }
    void cancelBrowse() { storage_.cancelBrowse(); }
private:
    bool queue(LogAction action);
    void complete(LogError result, const GpsSnapshot& gps, uint32_t now);

    BleLogStorage storage_;
    RecordingSession recorder_;
    BleLogView view_{};
    uint64_t file_session_ = 0;
    uint32_t last_action_ = 0;
    bool sent_ = false, ready_ = false;
};

} // namespace geoputer
