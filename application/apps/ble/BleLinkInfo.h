#pragma once

#include <cstdint>

namespace geoputer::ble {

struct BleLinkInfo {
    uint16_t mtu = 0;
    uint16_t interval = 0; // 1.25 ms per unit
    uint16_t latency = 0;
    uint16_t timeout = 0; // 10 ms per unit
    uint16_t notify_payload = 0;
    uint8_t tx_phy = 0, rx_phy = 0;
};

} // namespace geoputer::ble
