#include "CachedMapReader.h"
#include "../../../utils/ElapsedTime.h"
#include "../../../alarm/CellNeighborhood.h"
#include <limits>
#include <stdexcept>

namespace geoputer {
bool CachedMapReader::contains(int x, int y) const {
    const int64_t dx = static_cast<int64_t>(x) - stats_.bounds.x;
    const int64_t dy = static_cast<int64_t>(y) - stats_.bounds.y;
    return stats_.valid && dx >= 0 && dy >= 0 && dx < side_ && dy < side_;
}

void CachedMapReader::rebuild(int x, int y,BorrowedReadBuffer* work) {
    ++stats_.misses;
    stats_.bytes=size_t(side_)*side_*sizeof(uint32_t);
    stats_.last_rect_us = 0;
    stats_.valid = false;
    if (observer_) observer_->cacheState(RgCacheState::Rebuilding);
    try {
        const galuchat::Rect target{
            galuchat::detail::subtractInt(x, side_ / 2, "cache west"),
            galuchat::detail::subtractInt(y, side_ / 2, "cache south"), int(side_), int(side_)};
        {
            ElapsedTime elapsed(stats_.last_rect_us);
            reader_.readRect(target, pixels_.data(),work);
        }
        stats_.bounds = target;
        stats_.valid = true;
        ++stats_.fills;
        if (observer_) observer_->cacheState(RgCacheState::Ready);
    } catch (...) {
        ++stats_.failures;
        if (observer_) observer_->cacheState(RgCacheState::Unprepared);
        throw;  // Partially rewritten pixels stay invalid until a successful refill.
    }
}

uint32_t CachedMapReader::readWgsPoint(double longitude, double latitude,BorrowedReadBuffer* work) {
    const int x = galuchat::detail::roundedInt(longitude * reader_.unitInvX(), "cache longitude");
    const int y = galuchat::detail::roundedInt(latitude * reader_.unitInvY(), "cache latitude");
    return readGridPoint(x,y,work);
}

uint32_t CachedMapReader::readGridPoint(int x,int y,BorrowedReadBuffer* work) {
    if (contains(x, y)) ++stats_.hits;
    else rebuild(x, y,work);
    return cachedCode(x,y);
}
uint32_t CachedMapReader::readGridPointWithoutRefill(int x,int y,BorrowedReadBuffer* work) const {
    if (contains(x,y)) return cachedCode(x,y);
    uint32_t code = 0;
    reader_.readRect({x,y,1,1},&code,work);
    return code;
}

uint32_t CachedMapReader::cachedCode(int x,int y) const {
    const size_t offset = static_cast<size_t>(y - stats_.bounds.y) * side_ + (x - stats_.bounds.x);
    return pixels_[offset];
}

alarm::Observation CachedMapReader::observeGridRegion(int cx,int cy,bool neighborhood,BorrowedReadBuffer* work) {
    if(!neighborhood) {
        const auto code=readGridPoint(cx,cy,work);
        const uint8_t present=code?1:0;
        return {code,present,present};
    }
    if(side_<3)throw std::logic_error("region cache cannot contain the neighborhood");
    const int invx=unitInvX(),invy=unitInvY();

    std::array<alarm::Cell,8> neighbors;
    size_t count=0;
    bool refill=!contains(cx,cy);
    if(!refill && !cachedCode(cx,cy)) {
        ++stats_.hits;
        return {};
    }
    for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx) {
        if(!dx && !dy)continue;
        alarm::Cell cell;
        if(!alarm::neighborCell(cx,cy,dx,dy,invx,invy,cell))continue;
        neighbors[count++]=cell;
        if(int64_t(cell.x)==int64_t(cx)+dx && !contains(cell.x,cell.y))refill=true;
    }
    if(refill)rebuild(cx,cy,work);
    else ++stats_.hits;
    alarm::Observation result{cachedCode(cx,cy),0,0};
    if(!result.center)return result;
    result.valid_points=result.agreeing=1;
    // Wrapped neighbors can lie on the opposite side of the antimeridian.
    // Read that strip separately without evicting the centered cache.
    std::array<uint32_t,3> wrapped;
    bool read_wrapped=false;
    int wrapped_south=0;
    for(size_t i=0;i<count;++i) {
        const auto& cell=neighbors[i];
        uint32_t code;
        if(contains(cell.x,cell.y))code=readGridPoint(cell.x,cell.y,work);
        else {
            if(!read_wrapped) {
                wrapped_south=cell.y;
                const int north=neighbors[count-1].y;
                reader_.readRect({cell.x,wrapped_south,1,north-wrapped_south+1},wrapped.data(),work);
                read_wrapped=true;
            }
            code=wrapped[cell.y-wrapped_south];
        }
        if(code) {
            ++result.valid_points;
            if(code==result.center)++result.agreeing;
        }
    }
    return result;
}

bool CachedMapReader::isCached(double longitude, double latitude) const {
    const int x = galuchat::detail::roundedInt(longitude * reader_.unitInvX(), "cache longitude");
    const int y = galuchat::detail::roundedInt(latitude * reader_.unitInvY(), "cache latitude");
    return contains(x, y);
}

}  // namespace geoputer
