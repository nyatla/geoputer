#pragma once

#include <HardwareSerial.h>
#include "../../GpsMessages.h"
#include "../../utils/Task.h"
#include "../../utils/ShortLock.h"
#include "GpsReceiver.h"

namespace geoputer {

class GpsClockSlot {
public:
    void publish(const GpsClockSample& sample) {
        ShortLock::Guard guard(lock_);
        latest_ = sample;
    }
    GpsClockSample read() {
        ShortLock::Guard guard(lock_);
        return latest_;
    }
private:
    ShortLock lock_;
    GpsClockSample latest_{};
};

class GpsTask final : public Task<GpsRequest, 1> {
public:
    // USB/Wi-Fi boot clock acquisition uses the same receiver without app notifications.
    GpsTask() = default;
    GpsTask(Queue<AppNotification, 8>& notifications, Queue<ReturnMessage, 1>& results)
        : notifications_(&notifications), results_(&results) {}
    void clockOnly(GpsClockSlot& slot) { clock_slot_ = &slot; }

protected:
    void run() override;

private:
    void handle(const GpsRequest& request);
    void sendReturn();
    void notify();
    void startReceiver();

    Queue<AppNotification, 8>* notifications_ = nullptr;
    Queue<ReturnMessage, 1>* results_ = nullptr;
    GpsClockSlot* clock_slot_ = nullptr;
    HardwareSerial serial_{1};
    GpsReceiver receiver_;
    ReturnMessage pending_return_{};
    bool has_return_ = false;
    bool ready_ = false;
    uint32_t sequence_ = 0;
    uint32_t coalesced_ = 0;
    uint32_t failed_revision_ = 0;
    uint32_t clock_sample_seq_ = 0;
};

}  // namespace geoputer
