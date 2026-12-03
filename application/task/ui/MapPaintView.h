#pragma once

#include "GpsUiTypes.h"
#include "../../map/MapFrameReceiver.h"
#include "../../map/MapTracking.h"

namespace geoputer {

struct PlaceLabelView {
    const char (&lines)[2][config::PlaceCachedLineBytes];
    PlaceState state;
    PlaceTextMode mode;
    bool japanese;
};

struct MapPaintView {
    const map::MapFrameReceiver& frame;
    const map::CursorOffset& cursor;
    const map::ViewState& state;
    PlaceLabelView place;
    PlaceState dataset_issue;
    bool active_cursor;
    bool show_point_number = false;
    uint32_t point_number = 0;
};

class ScreenPainter;
void drawMapFrame(ScreenPainter& painter, const MapPaintView& view, LogReadError log_error = LogReadError::None);

} // namespace geoputer
