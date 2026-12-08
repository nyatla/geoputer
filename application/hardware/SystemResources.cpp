#include "SystemResources.h"

#include <HardwareSerial.h>
#include <M5Unified.h>

namespace geoputer {

UiFrameBuffer systemFrameBuffer;
SystemKeyboard systemKeyboard;

HardwareSerial& openSystemGpsUart() {
    // Install the driver and reserve its RX ring during system startup.
    if (!Serial1 && Serial1.setRxBufferSize(2048))
        Serial1.begin(115200, SERIAL_8N1, 15, 13);
    return Serial1;
}

bool SystemKeyboard::begin() {
    switch (M5.getBoard()) {
        case m5::board_t::board_M5CardputerADV: {
            auto& reader = reader_.emplace<AdvKeyboardReader>(keyboard_.maxKeys());
            keyboard_.begin(reader);
            return reader.ready();
        }
        case m5::board_t::board_M5Cardputer: {
            auto& reader = reader_.emplace<IOMatrixKeyboardReader>(keyboard_.maxKeys());
            keyboard_.begin(reader);
            return true;
        }
        default:
            return false;
    }
}

bool SystemKeyboard::ready() const {
    if (const auto* reader = std::get_if<AdvKeyboardReader>(&reader_)) return reader->ready();
    return std::holds_alternative<IOMatrixKeyboardReader>(reader_);
}

} // namespace geoputer
