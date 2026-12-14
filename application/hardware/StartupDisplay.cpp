#include "SystemResources.h"
#include "../utils/SystemClock.h"
#include <M5Unified.h>

namespace geoputer {

StartupDisplay readStartupDisplay() {
    StartupDisplay display;
    switch (M5.getBoard()) {
        case m5::board_t::board_M5CardputerADV: display.board = "CARDPUTER ADV"; break;
        case m5::board_t::board_M5Cardputer: display.board = "CARDPUTER"; break;
        default: break;
    }
    const auto clock = readSystemClock();
    if (clock.known()) {
        display.utc = clock.utc_epoch_ms;
        display.source = clock.source;
    }
    display.offset_hours = localUtcOffsetHours();
    display.keyboard_ready = systemKeyboard.ready();
    return display;
}

} // namespace geoputer
