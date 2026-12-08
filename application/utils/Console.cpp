#include "Console.h"
#include <tusb.h>

namespace geoputer {
ConsolePort Console;

bool ConsolePort::tryWriteLine(const char* line, size_t size) {
    if (!tx_lock || !tud_cdc_n_connected(itf) || xSemaphoreTake(tx_lock, 0) != pdTRUE)
        return false;
    bool written = false;
    if (tud_cdc_n_write_available(itf) >= size) {
        written = tud_cdc_n_write(itf, line, size) == size;
        if (written) tud_cdc_n_write_flush(itf);
    }
    xSemaphoreGive(tx_lock);
    return written;
}
}
