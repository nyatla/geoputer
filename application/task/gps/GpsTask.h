#pragma once

#include "../../GpsMessages.h"
#include "../../utils/Task.h"
#include "../../utils/ShortLock.h"
#include "GpsReceiver.h"
#include "../../StartupTypes.h"
#include <atomic>

class HardwareSerial;

namespace geoputer {

template<class Sample> class GpsSampleSlot {
public:
    void publish(const Sample& sample) {
        ShortLock::Guard guard(lock_);
        latest_ = sample;
    }
    Sample read() {
        ShortLock::Guard guard(lock_);
        return latest_;
    }
private:
    ShortLock lock_;
    Sample latest_{};
};
using GpsClockSlot=GpsSampleSlot<GpsClockSample>;
using GpsSnapshotSlot=GpsSampleSlot<GpsSnapshot>;

class GpsTask final : public Task<GpsRequest, 1> {
public:
    // USB/Wi-Fi boot clock acquisition uses the same receiver without app notifications.
    explicit GpsTask(HardwareSerial& uart) : uart_(uart) {}
    GpsTask(HardwareSerial& uart, Queue<AppNotification, 8>& notifications, Queue<ReturnMessage, 1>& results)
        : uart_(uart), notifications_(&notifications), results_(&results) {}
    void clockOnly(GpsClockSlot& slot) { clock_slot_ = &slot; }
    void snapshotTo(GpsSnapshotSlot& slot) { snapshot_slot_ = &slot; }
    StartupGps startupReception() const { return startup_rx_.load(std::memory_order_relaxed); }

protected:
    void run() override;

private:
    void handle(const GpsRequest& request);
    void sendReturn();
    void notify();
    void startReceiver();

    HardwareSerial& uart_;
    Queue<AppNotification, 8>* notifications_ = nullptr;
    Queue<ReturnMessage, 1>* results_ = nullptr;
    GpsClockSlot* clock_slot_ = nullptr;
    GpsSnapshotSlot* snapshot_slot_ = nullptr;
    GpsReceiver receiver_;
    ReturnMessage pending_return_{};
    bool has_return_ = false;
    bool ready_ = false;
    std::atomic<StartupGps> startup_rx_{StartupGps::Starting};
    uint32_t sequence_ = 0;
    uint32_t coalesced_ = 0;
    uint32_t failed_revision_ = 0;
    uint32_t clock_sample_seq_ = 0;
};

}  // namespace geoputer
