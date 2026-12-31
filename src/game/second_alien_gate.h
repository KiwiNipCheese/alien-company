#pragma once
#include <atomic>
#include <cstdint>

// The few questions existing hooks ask about the second Alien (game/second_alien.cpp publishes the answers). Header only: with the option off,
// or none in the world, `body` is 0 and every answer is the game's own.
namespace aimp::second_alien_gate {
inline std::atomic<uintptr_t> body{0};          // the second Alien of this game
inline std::atomic<uintptr_t> prey{0};          // the one player it may hunt; 0: nobody
inline std::atomic<bool> attacks{false};        // and it may begin an attack (never out of a vent)
inline std::atomic<uintptr_t> friendBody{0};    // the friend's copy, while the search goes to it; 0: to the host's player
inline std::atomic<int> withdraw{0};            // 1: into the vents and stay there; 0: as its own director says; 2: out of them, once
inline std::atomic<uintptr_t> holder{0};        // the Alien of the last catch, and until when the OTHER one begins none
inline std::atomic<uint32_t> othersUntil{0};
inline std::atomic<uintptr_t> aliens[2]{};      // [0] the story's, [1] the second
inline std::atomic<uint32_t> spared{0},attacksRefused{0};
// npc_target.cpp: candidate or enemy? Asked for characters only.
inline bool Spares(uintptr_t npc,uintptr_t target){
    const auto b=body.load(std::memory_order_acquire);
    if(!b||npc!=b||target==prey.load(std::memory_order_relaxed))return false;
    spared.fetch_add(1,std::memory_order_relaxed);return true;}
// npc_paired_native.cpp: may this attack begin?
inline bool Forbids(uintptr_t attacker,uintptr_t target,uint32_t now){
    const auto b=body.load(std::memory_order_acquire);if(!b||!attacker)return false;
    bool no=attacker==b&&(!attacks.load(std::memory_order_relaxed)||target!=prey.load(std::memory_order_relaxed));
    const auto h=holder.load(std::memory_order_relaxed);
    if(!no&&h&&attacker!=h&&(attacker==aliens[0].load(std::memory_order_relaxed)||attacker==aliens[1].load(std::memory_order_relaxed)))
        no=int32_t(othersUntil.load(std::memory_order_relaxed)-now)>0;
    if(no)attacksRefused.fetch_add(1,std::memory_order_relaxed);
    return no;}
// alien_perception.cpp DirectorCopy: whom its search is sent to. 1: the friend's copy (`out`), 0: the host's player, -1: not ours to say.
inline int SentTo(uintptr_t alien,uintptr_t& out){
    const auto b=body.load(std::memory_order_acquire);if(!b||alien!=b)return -1;
    out=friendBody.load(std::memory_order_relaxed);return out?1:0;}
// alien_perception.cpp MenaceUpdate: inside this Alien's own AI step. character_spawn.cpp: its create request.
using AiFn=void(*)(uintptr_t alien);using PlaceFn=bool(*)(uint32_t leaf,uint32_t parent,float (&at)[3]);
inline std::atomic<AiFn> ai{nullptr};inline std::atomic<PlaceFn> place{nullptr};
inline void Ai(uintptr_t alien){if(alien&&alien==body.load(std::memory_order_acquire))if(const auto f=ai.load())f(alien);}
inline bool Place(uint32_t leaf,uint32_t parent,float (&at)[3]){const auto f=place.load();return f&&f(leaf,parent,at);}
}
