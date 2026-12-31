#pragma once
#include <cstdint>
#include <string>

// A player that burns although it stands in no fire is put out, through the script's own pins ([ownership] burning_watch, default 1; burning_policy.h has the
// whole story). On each machine for its own player alone, on every load of a save that already carries the fault, in every level with a Fire_Volume. The
// partner's copy never counts here. A Gas_Volume whose gas is gone lets go in the same way.
namespace aimp {
void BurningOutput(uintptr_t image, uintptr_t entity, uint32_t key);        // every script output (player_hiding_native.cpp), CATHODE lock held
void BurningEvent(uint32_t volume, uintptr_t body, bool enter);             // story_triggers.cpp: a player came into or out of the flames of this Fire_Volume
void BurningCopyDropped();                                                  // ... and it was the partner's copy: the output was dropped
void BurningPhase(uintptr_t base, void* manager, unsigned mode);            // frame pass (door_trace.cpp)
bool FireLetGo();            // this player's fire (and choking gas) goes out in the next frame pass, whatever lit it. True: it burns now. Any thread.
std::string BurningJson();
}
