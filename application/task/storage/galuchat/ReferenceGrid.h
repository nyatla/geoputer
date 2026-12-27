#pragma once

#include "DiskIndexedMapReader.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>

namespace geoputer {

inline int64_t referenceCell(int32_t coordinate, int inverse_unit) {
    return std::llround(double(coordinate) * inverse_unit / 1e7);
}

inline int64_t referenceDegrees(int64_t cell, int inverse_unit) {
    return std::llround(double(cell) * 1e9 / inverse_unit);
}

// Reader rows run south to north. Wire rows run north to south and cover the
// entire requested grid, with zeroes for cells past the geographic bounds.
inline void readReferenceRows(const DiskIndexedMapReader& map, int64_t left, int64_t top,
                              unsigned width, unsigned height, uint32_t* cells, BorrowedReadBuffer& work) {
    const int inv_x = map.unitInvX(), inv_y = map.unitInvY();
    const int64_t bottom = top-height+1;
    const auto min_x = std::max<int64_t>({left,-180LL*inv_x,INT_MIN});
    const auto min_y = std::max<int64_t>({bottom,-90LL*inv_y,INT_MIN});
    const auto max_x = std::min<int64_t>({left+width,180LL*inv_x+1,INT_MAX});
    const auto max_y = std::min<int64_t>({top+1,90LL*inv_y+1,INT_MAX});
    if (min_x >= max_x || min_y >= max_y) {
        std::fill_n(cells,width*height,0);
        return;
    }
    const unsigned w = max_x-min_x, h = max_y-min_y;
    map.readRect({int(min_x),int(min_y),int(w),int(h)},cells,&work);
    const unsigned dx = min_x-left, dy = min_y-bottom;
    for (unsigned row=h; row>0; --row) {
        auto* dest = cells+(row-1+dy)*width;
        std::memmove(dest+dx,cells+(row-1)*w,w*sizeof(uint32_t));
        std::fill_n(dest,dx,0);
        std::fill_n(dest+dx+w,width-dx-w,0);
    }
    std::fill_n(cells,dy*width,0);
    std::fill(cells+(dy+h)*width,cells+width*height,0);
    for (unsigned row=0; row<height/2; ++row) {
        auto* first = cells+row*width;
        std::swap_ranges(first,first+width,cells+(height-row-1)*width);
    }
}

} // namespace geoputer
