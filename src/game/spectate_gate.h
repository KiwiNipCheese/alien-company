#pragma once
#include <atomic>
#include <cstdint>

// The few questions the health, damage, NPC relation and input hooks ask about a downed player
// (game/spectate.h). Header only, all answers "no" until spectate.cpp publishes something, so those
// modules neither link against it nor change with [net] spectate = 0.
namespace aimp::spectate_gate {
// [0] this process's own player, [1] its copy of the partner: a body that is down (or just back) takes
// no damage and is no NPC's candidate or enemy.
inline std::atomic<uintptr_t> shielded[2]{};
// The body of a partner that left, while it cannot be removed yet (full_player_copy.cpp): hidden, and nobody's target.
inline std::atomic<uintptr_t> parked{0};
// This process's own body while its input service must stay neutral (down, spectating, returning).
inline std::atomic<uintptr_t> inputHeld{0};
// This process's own body while it is down, watching or on its way back: it lets go of any device it is at (full_player_traversal.cpp).
inline std::atomic<uintptr_t> downed{0};
// The tick (|1) the Alien took the partner's copy up into a ceiling vent (game/vent_ambush.cpp). Its body is gone then, not falling from the ceiling. On the host the vent's script deals the blow some three seconds later, and its
// command is not always in the body's hands at that moment: without this its black fade, meant for who dies, stayed on this machine's screen.
inline std::atomic<uint32_t> copyTakenAt{0};
constexpr uint32_t kTakenMs=12000;
// The same for this machine's own player: some three seconds later its script deals the blow, and the command is not always in its hands then.
inline std::atomic<uint32_t> ownTakenAt{0};
inline bool OwnTaken(uint32_t now){const auto at=ownTakenAt.load(std::memory_order_relaxed);return at&&uint32_t(now-at)<kTakenMs;}
inline bool CopyTaken(uint32_t now){const auto at=copyTakenAt.load(std::memory_order_relaxed);return at&&uint32_t(now-at)<kTakenMs;}
// Down, and the view has moved on to the partner: nothing of the own kill is shown or heard any more (game/after_kill.cpp).
inline std::atomic<bool> viewAway{false};
// The partner is down and its own view has moved on: its copy here is hidden, and no grab needs it any more (npc_paired_descriptor.h FinishOver).
inline std::atomic<bool> copyAway{false};
// Host only: a lethal commit (health 0) on `body`. True: the player goes down instead; commit `keep`.
using LethalFn=bool(*)(uintptr_t body,uint32_t current,uint32_t maximum,uint32_t& keep);
inline std::atomic<LethalFn> lethal{nullptr};

// Host only: the tick a body went down (|1); 0 once it is up. A grab that still holds it is released after
// GrabPlayMs (npc_paired_native.cpp): the Alien never lets go of a victim by itself, since in retail the
// player's death reloads the level first.
inline std::atomic<uint32_t> downAt[2]{};
constexpr uint32_t GrabPlayMs=6000;
// The Alien's kills are of different lengths: the word CHARACTER_KILLED comes 3.6 s after the grab in the shortest, 7.3 s in variant 6
//  and 11.8 s in variant 4; GrabPlayMs cut those off in the middle ([npc] kill_to_the_end).
constexpr uint32_t AlienPlayMs=15000;
// The tick a downed player began to watch its partner (|1; 0: it does not): its kill has been shown to the end, its body is hidden, and nothing is left to
// wait for. Until 0.10.19 the grab ran on to GrabPlayMs, and the friend's copy of the host was held all the while.
inline std::atomic<uint32_t> watchAt[2]{};
constexpr uint32_t GrabWatchedMs=500;
inline bool GrabSpent(uintptr_t body,uint32_t now,uint32_t play=GrabPlayMs){
    if(!body)return false;
    for(unsigned i=0;i<2;++i)if(shielded[i].load(std::memory_order_relaxed)==body){
        const auto at=downAt[i].load(std::memory_order_relaxed),seen=watchAt[i].load(std::memory_order_relaxed);
        const auto past=[now](uint32_t t,uint32_t ms){return t&&uint32_t(now-t)<0x80000000u&&now-t>=ms;};
        return at&&(past(at,play)||past(seen,GrabWatchedMs));}
    return false;
}

inline bool Shielded(uintptr_t body){
    return body&&(parked.load(std::memory_order_relaxed)==body||shielded[0].load(std::memory_order_relaxed)==body||shielded[1].load(std::memory_order_relaxed)==body);}
inline bool InputHeld(uintptr_t body){return body&&inputHeld.load(std::memory_order_relaxed)==body;}
inline bool Lethal(uintptr_t body,uint32_t current,uint32_t maximum,uint32_t& keep){
    const auto f=lethal.load(std::memory_order_acquire);return f&&f(body,current,maximum,keep);}
}