#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// How fast the host's NPCs move and how well the friend's follow them, counted per NPC: one log line per jump (a placement of a replica that was
// already following), a sum for the minute, and numbers a test game can judge. Pure, tested offline.
namespace aimp::npc_motion {
constexpr float RunMps=3.5f;       // faster than any walk: until 0.10.27 a replica could not follow this (npc_kind.h)
constexpr float FarM=.8f;          // further off than this the host's pose is not drawn (npc_pose_native.cpp PoseResidualMetres)
constexpr uint32_t WindowMs=240,GapMs=600;
// Horizontal speed over about a quarter of a second of the host's own clock. A step no legs can make (a script's new place) starts it anew.
struct Speed {
    struct At {uint32_t tick=0;float x=0,z=0;} ring[8]{};unsigned count=0;float now=0,recent=0;uint32_t recentAt=0;
    void Put(uint32_t tick,float x,float z){
        if(count){const auto& last=ring[(count-1)%8];const auto dt=uint32_t(tick-last.tick);
            if(!dt||dt>=0x80000000u)return;
            const float step=std::hypot(x-last.x,z-last.z);
            if(dt>GapMs||step>1.f+12.f*float(dt)*.001f){count=0;now=0;}}
        ring[count++%8]={tick,x,z};
        const unsigned have=(std::min)(count,8u);now=0;
        for(unsigned k=1;k<have;++k){const auto& a=ring[(count-1-k)%8];const auto dt=uint32_t(tick-a.tick);
            if(dt>=WindowMs||k+1==have){if(dt>=120)now=std::hypot(x-a.x,z-a.z)*1000.f/float(dt);break;}}
        if(now>=recent||uint32_t(tick-recentAt)>1000){recent=now;recentAt=tick;}      // the fastest of the last second
    }
};
struct Follow {
    uint32_t id=0,corrected=0,jumps=0,ticks=0,runTicks=0,runFar=0,walkTicks=0,walkFar=0,stoodSince=0;
    float error=0,jumped=0,longest=0,fastest=0;bool known=false;
    struct Jump {bool is=false;float metres=0;uint32_t stoodMs=0;};
    // Once a frame: the replica's own count of placements, its distance from the shown place, the host's speed.
    Jump Step(uint32_t actor,uint32_t placements,float off,bool follows,float hostSpeed,uint32_t now){
        Jump j;
        if(!known||id!=actor){const auto keep=*this;*this={};known=true;id=actor;corrected=placements;
            if(keep.id==actor)jumps=keep.jumps;error=off;return j;}
        fastest=(std::max)(fastest,hostSpeed);
        if(placements!=corrected){
            if(corrected){j.is=true;j.metres=error;j.stoodMs=stoodSince?uint32_t(now-stoodSince):0;++jumps;jumped+=error;longest=(std::max)(longest,error);}
            corrected=placements;stoodSince=0;}
        else if(off>.75f){if(!stoodSince)stoodSince=now?now:1;}else stoodSince=0;
        if(follows){++ticks;const bool far_=off>FarM;
            if(hostSpeed>=RunMps){++runTicks;runFar+=far_;}else if(hostSpeed>.3f){++walkTicks;walkFar+=far_;}}
        error=off;return j;
    }
};
}
