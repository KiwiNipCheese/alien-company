#pragma once
#include <algorithm>
#include <cstdint>

// How long after it happened a stream of samples is shown ([net] adaptive_delay). A fixed delay is right for one link only. What is
// needed at an arrival is the distance to the sample BEFORE it: the shown time must not have run past that one yet. That distance
// holds the sender's spacing, the jitter of the way and both machines' frames, so nothing else has to be measured. Pure, tested offline.
namespace aimp::playback_delay {
struct Adaptive {
    static constexpr unsigned Size=64,Least=16;
    static constexpr uint32_t ShrinkEveryMs=20;     // 1 ms at a time: shown time runs 5 % faster, and is never set back
    static constexpr uint32_t MostNeedMs=400;       // longer is an outage: no delay covers it
    uint16_t needs[Size]{};unsigned count=0,at=0;uint32_t delay=0,stepped=0;
    void Reset(){*this={};}
    uint32_t Share90() const {
        uint16_t v[Size];const unsigned n=count;if(!n)return 0;
        std::copy(needs,needs+n,v);const unsigned k=(n*9)/10;std::nth_element(v,v+k,v+n);return v[k];
    }
    // needMs: see above. spareMs: added to it (less than nothing where the reader guesses ahead well). Returned: the delay from now on.
    uint32_t Arrived(int32_t needMs,uint32_t now,int32_t spareMs,uint32_t least,uint32_t most){
        if(!delay){delay=most;stepped=now;}
        if(needMs>=0&&uint32_t(needMs)<=MostNeedMs){needs[at]=uint16_t(needMs);at=(at+1)%Size;if(count<Size)++count;}
        if(count<Least)return delay=(std::min)((std::max)(delay,least),most);
        const int32_t want=(std::min)((std::max)(int32_t(Share90())+spareMs,int32_t(least)),int32_t(most));
        if(int32_t(delay)<want){if(now!=stepped){++delay;stepped=now;}}
        else if(int32_t(delay)>want&&uint32_t(now-stepped)>=ShrinkEveryMs){--delay;stepped=now;}
        return delay;
    }
};
}
