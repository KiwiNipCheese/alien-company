#pragma once
#include <cmath>
#include <cstdint>
// An iris (the round door of a wall vent) has auto_close_delay 0: fully open, it shuts in the next update unless its sensor box
// ("Box_dontFuckWithThis_loveNik_2") holds a character. The host's story relay drops the friend's copy from that box (class P: it also
// drives prompts and a barrier), so on the host nobody ever stood there, and the iris shut on the friend 0.1 s after it was open: 14 of 18
// openings, 37 of 57 in the builds before. The friend's own place stands in for the box.
namespace aimp::door_hold {
// From the door's root, as measured where the friend's own box first asked for the door (2.6 to 3.2 m; the box reaches 2 m to either side).
constexpr float IrisM=3.4f,HeightM=3.0f;
// A sample late or lost while the friend walks past.
constexpr uint32_t LingerMs=500;
inline bool InWay(const float* door,const float* player){
    for(unsigned i=0;i<3;++i)if(!std::isfinite(door[i])||!std::isfinite(player[i]))return false;
    const float x=door[0]-player[0],y=door[1]-player[1],z=door[2]-player[2];
    return x*x+z*z<=IrisM*IrisM&&std::fabs(y)<=HeightM;
}
// One iris: seen = when the friend was last in its way (0: never).
struct Hold {uint32_t seen=0,since=0;};
enum class Step {Close,Begin,Keep,End};   // End: held until now, may close
inline Step Tick(Hold& h,bool inWay,uint32_t now){
    if(inWay)h.seen=now|1;
    if(!h.seen||int32_t(now-h.seen)>=int32_t(LingerMs)){const bool held=h.since!=0;h={};return held?Step::End:Step::Close;}
    if(h.since)return Step::Keep;
    h.since=now|1;return Step::Begin;
}
}
