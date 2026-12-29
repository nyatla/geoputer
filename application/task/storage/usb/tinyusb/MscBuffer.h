#pragma once

#include <stdint.h>

#define GEOPUTER_MSC_BUFFER_BYTES (12u * 1024u)

#ifdef __cplusplus
extern "C" {
#endif

// Bind an aligned, boot-lifetime buffer before starting USB in storage mode.
void geoputer_msc_bind_buffer(uint8_t* buffer);

#ifdef __cplusplus
}
#endif
