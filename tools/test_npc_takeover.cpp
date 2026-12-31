#include "net/npc_takeover.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp::npc_takeover;
int main(){
    for(uint32_t start:{1000u,0u,0xFFFFF800u}){
        // Bound within the second: nothing happens.
        Ladder l;uint32_t t=start;for(;t-start<900;t+=100)assert(l.Tick(Seen::Unbound,26,false,false,t)==Step::None);
        assert(l.Tick(Seen::Bound,26,false,false,t)==Step::None&&!l.forces&&!l.rebuilds&&!l.since);
        // Never bound, never leaves: force at 1 s and 2 s, made anew at 3 s, then the same again 10 s later, for ever.
        l={};t=start;unsigned forces=0,rebuilds=0;uint32_t firstForce=0,firstRebuild=0,lastRebuild=0;
        for(;t-start<65000;t+=100){const auto s=l.Tick(Seen::Unbound,26,false,false,t);
            if(s==Step::Force&&!forces++)firstForce=t-start;
            if(s==Step::Rebuild){if(rebuilds++)assert(t-lastRebuild>=RebuildMs);else{firstRebuild=t-start;assert(forces==2);}lastRebuild=t;}}
        assert(firstForce>=UnboundMs&&firstForce<=UnboundMs+100&&firstRebuild<=UnboundMs+2*RetryMs+200&&rebuilds>=5&&forces>=10);
        // The new body has its own second, and is not removed again before 10 s have gone by.
        l={};t=start;while(l.Tick(Seen::Unbound,26,false,false,t)!=Step::Rebuild)t+=100;const auto made=t;
        for(unsigned i=0;i<6;++i)assert(l.Tick(Seen::Absent,0,false,false,t+=100)==Step::None);
        const auto born=t+100;assert(l.rebuilds==1);unsigned again=0;
        for(t=born;t-made<9900;t+=100){const auto s=l.Tick(Seen::Unbound,27,false,false,t);assert(s!=Step::Rebuild);if(s==Step::Force){++again;assert(t-born>=UnboundMs);}}
        assert(again==2);while(l.Tick(Seen::Unbound,27,false,false,t)!=Step::Rebuild)t+=100;assert(t-made<=RebuildMs+200&&l.rebuilds==2);
        // A world that stands still, or a silent link, is nobody's fault: the time does not run.
        l={};t=start;assert(l.Tick(Seen::Unbound,26,false,false,t)==Step::None);for(unsigned i=0;i<300;++i)assert(l.Tick(Seen::Paused,26,false,false,t+=100)==Step::None);
        for(unsigned i=0;i<9;++i)assert(l.Tick(Seen::Unbound,26,false,false,t+=100)==Step::None);
        // It plays the scene that the host's NPC plays: never removed. When the scene is over it is.
        l={};t=start;for(;t-start<30000;t+=100)assert(l.Tick(Seen::Unbound,26,false,true,t)!=Step::Rebuild);
        unsigned wait=0;while(l.Tick(Seen::Unbound,26,false,false,t+=100)!=Step::Rebuild)assert(++wait<20);
        // A corpse cannot be taken over: made anew after the first second.
        l={};t=start;Step s=Step::None;while((s=l.Tick(Seen::Unbound,26,true,false,t))==Step::None)t+=100;assert(s==Step::Rebuild&&t-start<=UnboundMs+100);
    }
    std::puts("npc_takeover: a body here that is not the host's is taken over, made anew, never given up PASS");return 0;
}
