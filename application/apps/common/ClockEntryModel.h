#pragma once
#include "ModeClockTypes.h"
#include "../../task/ui/UiShortcutGuide.h"
#include "../../utils/CivilTime.h"
#include <cstdio>
#include <cstring>

namespace geoputer {
class ClockEntryModel {
public:
    void update(const ModeClockView& view, bool rejected = false) {
        if (!view.required) { active_ = false; return; }
        if (!active_) {
            active_ = true;
            waiting_ = view.waiting_gps;
            value_.offset_hours = view.offset_hours;
            if (view.hint_valid) value_.time = view.hint;
            else {
                char month[4]{}; unsigned day=1,year=2026;
                std::sscanf(__DATE__,"%3s %u %u",month,&day,&year);
                constexpr const char* months[]={"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
                unsigned m=1;for(;m<12 && std::strcmp(month,months[m-1]);++m){}
                value_.time={static_cast<uint16_t>(year),static_cast<uint8_t>(m),static_cast<uint8_t>(day),0,0};
            }
            row_=0;
        }
        if (rejected) invalid_=true;
        gps_mode_=view.waiting_gps;
    }
    bool active() const { return active_; }
    bool waiting() const { return waiting_; }
    bool invalid() const { return invalid_; }
    unsigned row() const { return row_; }
    const ModeClockAction& value() const { return value_; }
    UiShortcutGuide guide() const {
        UiShortcutGuide g;
        if (waiting_) g.key(UiKey::Escape);
        else { if(gps_mode_)g.key(UiKey::Escape);g.group();g.key(UiKey::Enter);g.key(UiKey::Up);g.key(UiKey::Down);g.key(UiKey::Left);g.key(UiKey::Right); }
        return g;
    }
    bool key(UiKey key) {
        if (!active_) return false;
        if (waiting_) { if(key==UiKey::Escape){waiting_=false;invalid_=false;} return false; }
        if (key==UiKey::Escape) {if(gps_mode_){waiting_=true;invalid_=false;}return false;}
        if(key==UiKey::Up){if(row_)--row_;return false;}
        if(key==UiKey::Down){if(row_<6)++row_;return false;}
        if(key==UiKey::Enter){if(row_==6)return valid();if(row_<6)++row_;return false;}
        const int delta=key==UiKey::Left?-1:key==UiKey::Right?1:0;
        if(!delta)return false;
        auto& t=value_.time;
        switch(row_){
        case 0:value_.offset_hours=static_cast<int8_t>(value_.offset_hours+delta);if(value_.offset_hours>14)value_.offset_hours=-12;if(value_.offset_hours< -12)value_.offset_hours=14;break;
        case 1:t.year=static_cast<uint16_t>(t.year+delta);if(t.year>2107)t.year=1980;if(t.year<1980)t.year=2107;break;
        case 2:t.month=static_cast<uint8_t>(t.month+delta);if(t.month>12)t.month=1;if(t.month<1)t.month=12;break;
        case 3:t.day=static_cast<uint8_t>(t.day+delta);if(t.day>monthDays(t.year,t.month))t.day=1;if(t.day<1)t.day=monthDays(t.year,t.month);break;
        case 4:t.hour=static_cast<uint8_t>(t.hour+delta);if(t.hour>23)t.hour=delta>0?0:23;break;
        case 5:t.minute=static_cast<uint8_t>(t.minute+delta);if(t.minute>59)t.minute=delta>0?0:59;break;
        default:break;
        }
        if(t.day>monthDays(t.year,t.month))t.day=monthDays(t.year,t.month);
        invalid_=false;
        return false;
    }
private:
    bool valid() {uint64_t utc=0;invalid_=!localMinuteUtc({value_.time.year,value_.time.month,value_.time.day,value_.time.hour,value_.time.minute,0},value_.offset_hours,utc);return !invalid_;}
    ModeClockAction value_{};
    bool active_=false,waiting_=false,gps_mode_=false,invalid_=false;
    uint8_t row_=0;
};
}
