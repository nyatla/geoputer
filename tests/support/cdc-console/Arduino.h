#pragma once
#include <cstdint>

namespace HostCdc {
inline uint32_t time = 0;
inline void (*onDelay)() = nullptr;
}
inline uint32_t millis() { return HostCdc::time; }
inline void delay(uint32_t ms) { HostCdc::time += ms; if (HostCdc::onDelay) HostCdc::onDelay(); }
