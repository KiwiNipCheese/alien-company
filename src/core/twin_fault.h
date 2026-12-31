#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>

// Old faults of the mod, back on purpose: [twin] fault = name,name@from,name@from-to (seconds after the game's start; without them from the beginning to the end). For the red side of a
// scenario: one that stays green with its fault proves nothing. Only a twin has them (AIMP_TWIN); a player's game never reads the line.
namespace aimp::twin {
enum class Fault : uint8_t {
    StationLoad,      // station_load: a save station is still locked after a load, until its 90 s are over (0.10.27)
    StationTimer,     // station_timer: the lock of a use never ends: what its timer says is lost
    CopyStill,        // copy_still: the partner's body stays where it is, whatever its owner does
    NpcStill,         // npc_still: the friend's NPCs get no positions
    CopyTrigger,      // copy_trigger: the partner's copy on this PC never pulls its trigger: no shot, no throw
    Count
};
// Header only, so that a file with a fault in it needs nothing new in the offline tests. twin.cpp fills it, at DLL attach.
inline uint32_t faultFrom[size_t(Fault::Count)]{}, faultTo[size_t(Fault::Count)]{}, faultClock = 0;      // from: 0 not asked for, else the second it begins + 1; to: 0 never ends
inline bool Has(Fault fault) {
    const uint32_t from = faultFrom[size_t(fault)], to = faultTo[size_t(fault)];
    if (!from) return false;
    const uint32_t since = GetTickCount() - faultClock;
    return since >= (from - 1) * 1000u && (!to || since < to * 1000u);
}
}
