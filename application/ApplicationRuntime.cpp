#include "ApplicationRuntime.h"
#include "hardware/SystemResources.h"

namespace geoputer {

bool ApplicationRuntime::begin(HardwareSerial& gps_uart) {
    if (!memory_.construct(systemFrameBuffer, gps_uart)) return false;
    return memory_.visit([](auto& app) { return app.beginClock(); });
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
