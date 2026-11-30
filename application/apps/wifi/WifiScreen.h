#pragma once

#include "../../task/ui/ScreenPainter.h"
#include "WifiUiModel.h"
#include "../../wifi/WifiQrCode.h"

namespace geoputer {

class WifiScreen {
public:
    static void draw(ScreenPainter&, const WifiUiModel&, const wifi::QrCode&);
};

} // namespace geoputer
