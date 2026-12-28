#pragma once
#include "USBCDC.h"
#include <algorithm>
#include <cstring>
#include <string_view>

inline constexpr uint16_t CFG_TUD_CDC_TX_BUFSIZE = 64;

inline std::string_view TinyUsbRx;
namespace HostCdc { inline bool mounted = true; }
inline bool tud_mounted() { return HostCdc::mounted; }
inline unsigned tud_cdc_n_available(uint8_t) { return TinyUsbRx.size(); }
inline unsigned tud_cdc_n_read(uint8_t,void* bytes,unsigned size) {
    const auto n = std::min<size_t>(size,TinyUsbRx.size());
    if (n) std::memcpy(bytes,TinyUsbRx.data(),n);
    TinyUsbRx.remove_prefix(n);
    return n;
}
inline void tud_cdc_n_read_flush(uint8_t) { TinyUsbRx = {}; }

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
