// How late the partner and the NPCs are shown (src/net/playback_delay.h).
#include "net/playback_delay.h"
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <deque>
using aimp::playback_delay::Adaptive;

// Samples every `spacing` ms over a way with 0..jitter ms, read by frames of 16 ms with a clock in steps of 15.625 ms. The reader's zero is the
// least delayed arrival, as the clocks of both channels keep it. missed: frames whose shown time had no sample after it.
struct Result {uint32_t delay=0,frames=0,missed=0;bool monotonic=true;};
static Result Run(double spacing,unsigned jitter,double seconds,uint32_t least,uint32_t most,int32_t spare,double from=0,unsigned later=0,double laterAt=1e9){
    Adaptive a;Result r;std::deque<std::pair<double,uint32_t>> way;const uint32_t base=0xFFFFD000u;    // over the wrap of the clock
    const auto coarse=[&](double t){return base+uint32_t(std::floor(t/15.625)*15.625);};
    uint32_t newest=0,noise=777,shown=0,delay=most;bool any=false,read=false;double next=0;
    for(double t=0;t<seconds*1000;t+=16){
        for(;next<=t;next+=spacing){noise=noise*1664525u+1013904223u;const unsigned j=next>=laterAt*1000?later:jitter;way.push_back({next+(j?(noise>>8)%(j+1):0),coarse(next)});}
        const uint32_t now=coarse(t);
        while(!way.empty()&&way.front().first<=t){const auto s=way.front().second;way.pop_front();
            if(any&&int32_t(s-newest)<=0)continue;
            if(any)delay=a.Arrived(int32_t(now-newest),now,spare,least,most);
            newest=s;any=true;}
        if(!any)continue;
        const uint32_t target=now-delay;if(read&&int32_t(target-shown)<0)r.monotonic=false;
        shown=target;read=true;assert(delay>=least&&delay<=most);
        if(t>=from*1000){++r.frames;r.missed+=int32_t(target-newest)>0;}
    }
    r.delay=delay;return r;
}
int main(){
    // The NPCs' 20 a second on a quiet link: well below the fixed 100 ms, and still a sample on both sides nearly always.
    const auto quiet=Run(50,8,60,60,100,5,10);std::printf("20/s, jitter 8: %u ms, %u of %u frames without a later sample\n",quiet.delay,quiet.missed,quiet.frames);
    assert(quiet.monotonic&&quiet.delay<95&&quiet.missed*12<quiet.frames);
    // A bad link: never more than before.
    const auto bad=Run(50,90,60,60,100,5,10);std::printf("20/s, jitter 90: %u ms\n",bad.delay);assert(bad.monotonic&&bad.delay==100);
    // The partner's 40 a second: shorter than 40 on a quiet link, 40 on a bad one.
    const auto near_=Run(25,8,60,20,40,-15,10),far_=Run(25,60,60,20,40,-15,10);std::printf("40/s: %u ms, on a bad link %u ms\n",near_.delay,far_.delay);
    assert(near_.monotonic&&near_.delay<40&&far_.monotonic&&far_.delay==40);
    // The link turns bad in the middle: the delay grows again, and the shown time never runs back.
    const auto turns=Run(50,5,60,60,100,5,40,80,30);assert(turns.monotonic&&turns.delay>quiet.delay);
    // Fewer than Least samples and outages decide nothing.
    {Adaptive a;for(uint32_t i=0;i<Adaptive::Least-1;++i)assert(a.Arrived(10,1000+i*50,5,60,100)==100);
     Adaptive b;for(uint32_t i=0;i<100;++i)assert(b.Arrived(5000,1000+i*50,5,60,100)==100&&!b.count);assert(b.Arrived(-3,9000,5,60,100)==100);}
    std::puts("playback delay: follows spacing and jitter within its bounds, never runs back PASS");
}
