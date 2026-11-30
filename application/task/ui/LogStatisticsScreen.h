#pragma once

#include "LogScreenKeys.h"

namespace geoputer {

class ScreenPainter;

class LogStatisticsScreen {
public:
    LogStatisticsScreen(const LogBrowserView& log, bool map_available)
        : log_(log), map_available_(map_available) {}

    ScreenKeys keys() const;
    void draw(ScreenPainter&) const;

private:
    const LogBrowserView& log_;
    bool map_available_;
};

} // namespace geoputer
