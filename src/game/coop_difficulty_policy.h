#pragma once
#include <cmath>
#include <cstdint>

// Harder for two ([spawn] coop_difficulty = 0..3, host). Pure rules; tools\test_coop_difficulty.cpp.
//
// The game has five difficulty sets ([world+88]+8, the current one is +24): each holds 26 values for the Alien's director (+0..+64) and, per kind
// of NPC, 16 more (+6C rows, +70 how many): senses, damage dealt and received, attack pace. Everything reads the current set. Nothing is made
// up here: every step goes towards the game's OWN next harder set. Printed from a running game (MEDIUM -> HARD -> NIGHTMARE):
//   how near the Alien searches: 5 m farther -> as authored -> 5 m nearer      it withdraws after one menace less -> as authored -> one more
//   it comes for somebody in a vent 10 s sooner per step                       a Joe's or human's blow: x0.70 -> x1.00 -> x1.25
//   what they take: x1.45 (Joes) -> x1.00                                      they hear 5 m less far -> as authored
namespace aimp::coop_difficulty {
constexpr unsigned kSets=5,kAlien=26,kNpc=16,kRowsMax=32;
// From the easiest to the hardest: NOVICE is the last set in the game's list.
constexpr unsigned kRank[kSets]={4,0,1,2,3};
constexpr int RankOf(unsigned set){for(unsigned i=0;i<kSets;++i)if(kRank[i]==set)return int(i);return -1;}
// How many sets harder: half a step, one, two.
constexpr float kSteps[4]={0.0f,0.5f,1.0f,2.0f};
constexpr float Steps(int level){return kSteps[level<0?0:level>3?3:level];}
// `value(set)`: this value in one of the game's sets. Past NIGHTMARE there is no harder one: half of its own last step per step.
template<class Value> float Harder(unsigned current,float steps,Value value){
    const int rank=RankOf(current);float v=value(current);if(rank<0||!(steps>0))return v;
    for(int r=rank;steps>0;++r){
        const float part=steps<1.0f?steps:1.0f;steps-=part;
        if(r<int(kSets)-1)v+=part*(value(kRank[r+1])-value(kRank[r]));
        else v+=part*0.5f*(value(kRank[kSets-1])-value(kRank[kSets-2]));}
    return v;}
// What the module writes must look like what the game had there: a table that is something else is left alone.
constexpr unsigned kDealt=9,kReceived=10,kPace=11;
inline bool PlausibleRow(const float (&r)[kNpc]){
    for(const float v:r)if(!std::isfinite(v)||std::fabs(v)>200.0f)return false;
    return r[kDealt]>0.05f&&r[kDealt]<5.0f&&r[kReceived]>0.05f&&r[kReceived]<5.0f&&r[kPace]>=0.0f&&r[kPace]<10.0f;}
inline bool PlausibleAlien(const float (&a)[kAlien]){for(const float v:a)if(!std::isfinite(v)||std::fabs(v)>200.0f)return false;return true;}
}
