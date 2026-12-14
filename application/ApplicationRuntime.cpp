#include "ApplicationRuntime.h"
#include "hardware/SystemResources.h"

namespace geoputer {

bool ApplicationRuntime::begin(HardwareSerial& gps_uart, bool usb_started) {
    if (!memory_.construct(systemFrameBuffer, gps_uart)) return false;
    return memory_.visit([usb_started](auto& app) {
        if constexpr (std::is_same_v<std::decay_t<decltype(app)>, GpsApplication>) return app.beginClock(usb_started);
        else return app.beginClock();
    });
}

void ApplicationRuntime::runOnce() {
    memory_.visit([this](auto& app) {
        if (mode_started_) {
            app.runOnce();
        } else {
            app.runClockOnce();
            if (app.clockReady()) mode_started_ = app.beginMode();
        }
    });
}

} // namespace geoputer
