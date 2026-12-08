#pragma once

#include "../task/ui/UiFrameBuffer.h"
#include "AdvKeyboardReader.h"
#include "../StartupTypes.h"
#include <utility/Keyboard/Keyboard.h>
#include <utility/Keyboard/KeyboardReader/IOMatrix.h>
#include <variant>

class HardwareSerial;

namespace geoputer {

class SystemKeyboard {
public:
    bool begin();
    bool ready() const;
    Keyboard_Class& input() { return keyboard_; }

private:
    // Only the detected board's reader occupies this storage.
    std::variant<std::monostate, AdvKeyboardReader, IOMatrixKeyboardReader> reader_;
    Keyboard_Class keyboard_;
};

extern UiFrameBuffer systemFrameBuffer;
extern SystemKeyboard systemKeyboard;
HardwareSerial& openSystemGpsUart();
StartupDisplay readStartupDisplay();

} // namespace geoputer
