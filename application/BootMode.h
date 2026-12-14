#pragma once
#include <cstdint>

namespace geoputer {
enum class BootMode : uint8_t { GpsLogger, UsbStorage, WifiManagement, BleRemote };
enum class BlePhy : uint8_t { OneM, TwoM };
// Separate from the versioned user settings; read before starting any task.
bool loadBootMode(BootMode& mode);
bool saveBootMode(BootMode mode);
BlePhy loadBlePhy();
bool saveBlePhy(BlePhy phy);
}
