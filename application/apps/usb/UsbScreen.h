#pragma once

#include "../../task/ui/ScreenPainter.h"
#include "UsbUiModel.h"

namespace geoputer {

class UsbScreen {
public:
    static void draw(ScreenPainter&, const UsbUiModel&);
};

} // namespace geoputer
