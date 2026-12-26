#pragma once
#include "USBCDC.h"
#include <algorithm>
#include <cstring>

inline constexpr uint16_t CFG_TUD_CDC_TX_BUFSIZE = 64;

inline bool tud_cdc_n_connected(int) { return HostCdc::connected; }
inline size_t tud_cdc_n_write_available(int) { return std::min<size_t>(64, HostCdc::budget); }
inline size_t tud_cdc_n_write(int, const void* data, size_t size) {
    const auto count = std::min({size, HostCdc::budget, HostCdc::output.size() - HostCdc::size});
    std::memcpy(HostCdc::output.data() + HostCdc::size, data, count);
    HostCdc::size += count;
    HostCdc::budget -= count;
    return count;
}
inline void tud_cdc_n_write_flush(int) {}
inline void tud_cdc_n_write_clear(int) {}
