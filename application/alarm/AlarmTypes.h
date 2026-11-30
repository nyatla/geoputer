#pragma once
#include <cstdint>
namespace geoputer::alarm {
enum class Judgement:uint8_t {Immediate,Standard,Confirmed};
inline constexpr uint8_t requiredPoints(Judgement j) {return j==Judgement::Immediate?1:j==Judgement::Standard?7:9;}
enum class Tone:uint8_t {Single,Double,Rising,Falling,Chime};
struct Settings {
    bool enabled=false;
    Judgement judgement=Judgement::Standard;
    Tone tone=Tone::Double;
    uint8_t volume=1; // UI levels 1..5.
};
inline bool valid(const Settings& s) {
    return unsigned(s.judgement)<=2 && unsigned(s.tone)<=4 && s.volume<5;
}
inline bool same(const Settings& a,const Settings& b) {
    return a.enabled==b.enabled && a.judgement==b.judgement && a.tone==b.tone && a.volume==b.volume;
}
// Zero is the undefined/uncovered map code, never an alert destination.
struct Observation {uint32_t center=0;uint8_t agreeing=0,valid_points=0;};
struct AudioCommand {bool play=false;Tone tone=Tone::Single;uint8_t volume=1;bool preview=false;};
} // namespace geoputer::alarm
