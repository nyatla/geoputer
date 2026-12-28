#pragma once
#include <cstdint>

namespace HostCdc {
inline bool tx_in_flight = false;
inline const uint8_t* tx_block = nullptr;
inline uint16_t tx_block_size = 0;
}

inline bool usbd_edpt_claim(int, int) { return !HostCdc::tx_in_flight; }
inline bool usbd_edpt_release(int, int) { return true; }

inline bool usbd_edpt_xfer(int, int, uint8_t* bytes, uint16_t size) {
    if (HostCdc::tx_in_flight) return false;
    HostCdc::tx_in_flight = true;
    HostCdc::tx_block = bytes;
    HostCdc::tx_block_size = size;
    return true;
}
