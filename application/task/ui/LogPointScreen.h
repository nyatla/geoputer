#pragma once

#include "LogScreenKeys.h"
#include "MapPaintView.h"

namespace geoputer {

class ScreenPainter;
class GpsUiModel;

// This view expires at the end of the UI operation. The model owns the buffers.
class LogPointScreen {
public:
    explicit LogPointScreen(const GpsUiModel& model);

    ScreenKeys keys() const;
    void draw(ScreenPainter&) const;
private:
    void drawText(ScreenPainter&) const;
    const LogBrowserView& log_;
    const Settings& settings_;
    MapPaintView map_;
    bool map_available_;
    bool confirming_;
};

} // namespace geoputer
