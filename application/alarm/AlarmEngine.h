#pragma once
#include "AlarmTypes.h"
namespace geoputer::alarm {
// Keep the last accepted region until the center candidate has enough cell votes.
class Engine {
public:
    void reset() {known_={};}
    bool observe(const Observation& o,const Settings& s) {
        if(!s.enabled || unsigned(s.judgement)>2 || !o.center ||
           !o.valid_points || o.valid_points>9 || !o.agreeing || o.agreeing>o.valid_points)return false;
        if(!known_) {known_=o.center;return false;}
        if(known_==o.center || o.agreeing<requiredPoints(s.judgement))return false;
        known_=o.center;return true;
    }
private:
    uint32_t known_=0;
};
// Bound one sound pattern, including time for managed audio to become ready.
class SoundSession {
public:
    void start(Tone tone, uint32_t now, uint32_t preparation_ms = 0) {
        active_ = true;
        until_ = now + cycleMs(tone) + preparation_ms;
    }
    bool active(uint32_t now)const {return active_ && static_cast<int32_t>(now-until_)<0;}
    void stop(){active_=false;}
    static uint32_t cycleMs(Tone t) {return t==Tone::Single?180:t==Tone::Chime?720:360;}
private:
    uint32_t until_=0;
    bool active_=false;
};
} // namespace geoputer::alarm
