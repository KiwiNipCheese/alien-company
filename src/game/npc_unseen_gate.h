#pragma once
#include <atomic>
#include <cstdint>

// Host: which NPC bodies the friend's game shows where they really are. An enemy the friend cannot see must not hunt, strike or grab it
// (a Joe the client had no body for strangled it to death). While active, an NPC that is not in the list
// takes the friend's copy for no candidate and no enemy (npc_target.cpp, the same answer a downed player gets) and gets no
// permission to begin an attack on it (npc_paired_native.cpp). It still sees and hunts the host's own player.
// The NPC channel (net/npc_position_channel.cpp) writes `watching` and the list, the director update (npc_attack_pacing.cpp) the friend's
// copy; header only, "no" to everything until both have.
namespace aimp::npc_unseen_gate {
constexpr unsigned Bodies=18;
inline std::atomic<uintptr_t> friendBody{0};       // the friend's copy; 0: nothing is refused
inline std::atomic<bool> watching{false};          // the list is kept
inline std::atomic<uintptr_t> seen[Bodies]{};
inline std::atomic<uint32_t> refused{0};
inline bool Seen(uintptr_t npc){for(const auto& s:seen)if(s.load(std::memory_order_relaxed)==npc)return true;return false;}
// npc: a character body; the caller makes sure that it is no player's.
inline bool Refuses(uintptr_t npc,uintptr_t target){
    if(!target||!npc||!watching.load(std::memory_order_relaxed)||target!=friendBody.load(std::memory_order_acquire)||npc==target||Seen(npc))return false;
    refused.fetch_add(1,std::memory_order_relaxed);return true;
}
// A Joe whose grab of the friend had to be let go, because the friend's game did not show it, leaves the friend alone for a moment: its behaviour tree
// would grab again at once (eight unseen grabs of 2.5 s in a minute). Asked where it chooses to attack and where the attack begins.
constexpr uint32_t RestMs=4000;
struct Pause {std::atomic<uintptr_t> npc{0};std::atomic<uint32_t> until{0};};
inline Pause pauses[Bodies];
inline std::atomic<uint32_t> rested{0};
inline void Rest(uintptr_t npc,uint32_t now){
    if(!npc)return;
    Pause* at=&pauses[0];
    for(auto& p:pauses){if(p.npc.load()==npc){at=&p;break;}if(int32_t(p.until.load()-at->until.load())<0||!p.npc.load())at=&p;}
    at->until.store(now+RestMs);at->npc.store(npc);
}
inline bool Resting(uintptr_t npc,uintptr_t target,uint32_t now){
    if(!npc||!target||target!=friendBody.load(std::memory_order_acquire))return false;
    for(auto& p:pauses)if(p.npc.load(std::memory_order_relaxed)==npc){
        if(int32_t(p.until.load(std::memory_order_relaxed)-now)<=0)return false;
        rested.fetch_add(1,std::memory_order_relaxed);return true;}
    return false;
}
inline void Stop(){watching.store(false,std::memory_order_relaxed);for(auto& s:seen)s.store(0,std::memory_order_relaxed);}

// One host actor as the friend's game shows it. Seen: its body there has reported from near the actor's own place for a moment. Lost: it
// has not for a while (a late packet, a corner it takes a little later or a vent must not make the enemy forget its prey).
constexpr float NearM=5.0f;
constexpr uint32_t ConfirmMs=250,LostMs=3000;
struct Sight {
    uint32_t id=0,nearSince=0,farSince=0;bool shown=false;
    // It has the friend in its hands already: that ends the way it does for every player, seen or not.
    void Busy(uint32_t actorId){if(id!=actorId){*this={};id=actorId;}farSince=0;shown=true;}
    // near: this very moment's report. True when `shown` changed.
    bool Step(uint32_t actorId,bool near_,uint32_t now){
        if(id!=actorId){*this={};id=actorId;}
        const uint32_t at=now?now:1;
        if(near_){farSince=0;if(!nearSince)nearSince=at;
            if(!shown&&uint32_t(at-nearSince)>=ConfirmMs){shown=true;return true;}}
        else{nearSince=0;if(!farSince)farSince=at;
            if(shown&&uint32_t(at-farSince)>=LostMs){shown=false;return true;}}
        return false;
    }
};
}
