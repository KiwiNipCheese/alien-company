#pragma once
// The own player as an identity check of others: an NPC replica, its decision gate and its pose are pinned to the player they were bound
// beside, so that nothing goes on in another world. When the level replaces that player inside the same world (clothes, space suits;
// game/player_swap.h) the world is still the same one: a pin that names a replaced player of this load stays good, also in the moment
// in which there is no player at all. Only what is about the player itself has to be bound again.
#include "game/npc_position_native.h"
#include <windows.h>
#include <cstdint>

namespace aimp::own_player {
struct Pin { uint32_t body = 0, id = 0, link = 0; };
struct Replaced {                       // pure (tools/test_local_swap.cpp)
    static constexpr unsigned kKept = 8;
    Pin pins[kKept]; uint32_t generation = 0; unsigned count = 0;
    void Add(uint32_t load, const Pin& p) {
        if (!load || !p.body || !p.id) return;
        if (load != generation) { *this = {}; generation = load; }
        if (!Has(load, p)) pins[count++ % kKept] = p; }
    bool Has(uint32_t load, const Pin& p) const {
        if (!load || load != generation || !p.body || !p.id) return false;
        for (unsigned i = 0; i < count && i < kKept; ++i) if (pins[i].body == p.body && pins[i].id == p.id && pins[i].link == p.link) return true;
        return false; }
};
inline SRWLOCK g_lock = SRWLOCK_INIT;
inline Replaced g_replaced;
// The level's DespawnPlayer runs now (game/player_swap.cpp).
inline void NoteReplaced(uint32_t generation, const Pin& pin) { AcquireSRWLockExclusive(&g_lock); g_replaced.Add(generation, pin); ReleaseSRWLockExclusive(&g_lock); }
inline bool WasReplaced(uint32_t generation, const Pin& pin) { AcquireSRWLockShared(&g_lock); const bool has = g_replaced.Has(generation, pin); ReleaseSRWLockShared(&g_lock); return has; }
inline bool AnyReplaced(uint32_t generation) { AcquireSRWLockShared(&g_lock); const bool any = g_replaced.count && g_replaced.generation == generation; ReleaseSRWLockShared(&g_lock); return any; }
// The pinned player is the own player, or was until the level replaced it in this very world.
template<class Read> bool Same(uintptr_t base, uint32_t generation, const Pin& pin, Read read) {
    uint32_t id = 0, link = 0;
    if (pin.body && npc_position_native::NativePlayer(base, read) == pin.body && read(pin.body + 0x50, &id) && read(pin.body + 0x7C8, &link) && id == pin.id && link == pin.link) return true;
    return WasReplaced(generation, pin);
}
}  // namespace aimp::own_player
