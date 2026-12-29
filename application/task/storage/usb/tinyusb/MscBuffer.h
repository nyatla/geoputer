#pragma once

#include <stdint.h>
#include <stdbool.h>

#define GEOPUTER_MSC_PAGE_BYTES (16u * 1024u)
#define GEOPUTER_MSC_BUFFER_BYTES (2u * GEOPUTER_MSC_PAGE_BYTES)

#ifdef __cplusplus
extern "C" {
#endif

// Bind an aligned, boot-lifetime buffer before starting USB in storage mode.
void geoputer_msc_bind_buffer(uint8_t* buffer);
bool geoputer_msc_queue_transfer(uint8_t lun, uint32_t lba, uint32_t offset,
                                 uint8_t* data, uint32_t size, bool writing);
int32_t geoputer_msc_finish_transfer(void);
void geoputer_msc_cancel_transfer(void);

#ifdef __cplusplus
}
#endif
