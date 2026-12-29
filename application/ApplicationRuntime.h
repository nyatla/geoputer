#pragma once

#include "GpsApplication.h"
#include "apps/ble/BleApplication.h"
#include "apps/usb/UsbApplication.h"
#include "apps/wifi/WifiApplication.h"
#include "utils/BootModeResources.h"

namespace geoputer {

using ApplicationMemory = BootModeResources<GpsApplication, UsbApplication, WifiApplication, BleApplication>;

class ApplicationRuntime {
public:
    bool reserve(BootMode mode, std::size_t peripheral_bytes = 0) {
        return memory_.reserve(mode, peripheral_bytes);
    }
    std::byte* peripheralStorage() const { return memory_.peripheralStorage(); }
    bool begin(HardwareSerial& gps_uart, bool usb_started);
    void runOnce();

    std::size_t requestedBytes() const { return memory_.requestedBytes(); }
    std::size_t allocatedBytes() const { return memory_.allocatedBytes(); }

private:
    ApplicationMemory memory_;
    bool mode_started_ = false;
};

#if defined(ARDUINO_ARCH_ESP32)
static_assert(sizeof(GpsApplication) <= 222000, "GPS application exceeded its memory budget");
#endif

} // namespace geoputer
