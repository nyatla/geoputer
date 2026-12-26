#pragma once
#include "../Config.h"
#include <cstddef>
#include <cstdint>

#if defined(ARDUINO_ARCH_ESP32)
#include "CdcDiagnostic.h"
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace geoputer {
// Point samples of global heap state. min_boot is the allocator's lifetime
// low-water mark, not a minimum reset for each map request. No owned buffers.
inline void reportMapHeap(const char* stage, uint32_t token, size_t bytes = 0) {
#if defined(ARDUINO_ARCH_ESP32)
    if (!config::MapHeapDiagnostics) return;
    const auto free = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    const auto minimum = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
    const auto largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    const auto internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const auto internal_largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const auto stack = uxTaskGetStackHighWaterMark(nullptr);
    writeCdcDiagnostic([&](ConsoleText& text) {
        text.append("[MAP-HEAP] stage=");
        text.append(stage);
        text.append(" token=");
        text.append(static_cast<unsigned long>(token));
        text.append(" heap=");
        text.append(static_cast<unsigned>(free));
        text.append(" min_boot=");
        text.append(static_cast<unsigned>(minimum));
        text.append(" largest=");
        text.append(static_cast<unsigned>(largest));
        text.append(" internal=");
        text.append(static_cast<unsigned>(internal_free));
        text.append(" internal_largest=");
        text.append(static_cast<unsigned>(internal_largest));
        text.append(" stack_free=");
        text.append(static_cast<unsigned>(stack));
        text.append(" bytes=");
        text.append(static_cast<unsigned>(bytes));
    });
#else
    (void)stage; (void)token; (void)bytes;
#endif
}
} // namespace geoputer
