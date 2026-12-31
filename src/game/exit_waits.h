#pragma once
#include "game/zone_exit_catalog.h"
#include <cstdint>
#include <iterator>
// The friend's game repeats the host's way out of a story volume. Where that takes a part of the level away (zone_exit_catalog.h), it must
// not come while an animation of the level still has this machine's own player: with the zone goes the scene, its end never comes, and the
// player stays in it with a dead view until its game is closed. Mission 2's fall ends on both machines within a few frames of each other; on a
// link that made the start late and not the exit, the exit was 0.2 s early.
// So that exit waits for the own animation, and what comes after it for the same volume waits behind it. Everything else passes.
namespace aimp { namespace exit_waits {
constexpr uint32_t kAuthoredAction=0xEADB58;     // body+36C while the level's script animates the player
constexpr uint32_t kAfterMs=250;                 // the scene's own end follows the animation's by a frame or two
constexpr uint32_t kLimitMs=30000;               // never longer than this: the host has left; the fall is 18 s
constexpr bool TakesAway(uint32_t leaf,uint32_t parent){
    for(const auto& r:zone_exit_catalog::Rows)if(r.leaf==leaf&&r.parent==parent)return true;
    return false;
}
// This machine's own player in an animation of the level: now, or a moment ago.
struct Own {
    bool seen=false;uint32_t at=0;
    void See(bool authored,uint32_t now){if(authored){seen=true;at=now;}else if(seen&&now-at>=kAfterMs)seen=false;}
    bool In(uint32_t now) const {return seen&&now-at<kAfterMs;}
};
inline bool Waits(bool takesAway,bool enter,bool ownScene,uint32_t waitedMs){return takesAway&&!enter&&ownScene&&waitedMs<kLimitMs;}
// The first of `count` events that may run now; `count`: none. waits(i) asks for one event, same(i,j) whether two are of one volume.
template<class WaitsFn,class SameFn> unsigned Next(unsigned count,WaitsFn waits,SameFn same){
    for(unsigned i=0;i<count;++i){
        bool held=waits(i);
        for(unsigned j=0;j<i&&!held;++j)held=same(i,j);       // everything before i is held, or i would not be asked
        if(!held)return i;}
    return count;
}
}}