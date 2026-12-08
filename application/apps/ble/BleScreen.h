#pragma once

namespace geoputer {

class ScreenPainter;
class BleUiModel;

class BleScreen {
public:
    static void draw(ScreenPainter&, const BleUiModel&);
};

} // namespace geoputer
