#pragma once

#include <stddef.h>
#include <stdint.h>
#ifndef __cplusplus
#include <stdalign.h>
#endif

typedef struct {
    alignas(4) uint8_t rx_fifo[512];
    uint8_t tx_fifo[64];
    uint8_t ep_out[64];
    uint8_t ep_in[64];
} GeoputerCdcBuffers;

#ifdef __cplusplus
extern "C" {
#endif

// Bind before USB.begin(). Keep the buffers alive through every bus reset.
size_t geoputer_cdc_buffer_bytes(void);
void geoputer_cdc_bind_buffers(void* storage);

#ifdef __cplusplus
}
#endif
