#pragma once
#include "game/npc_lifecycle_native.h"
#include <cstdint>
#include <string>

// A second Alien must never get into a save (second_alien_policy.h). Works with the option off and without a session too.
//
// Every save of the retail game is one call: 530A50 in the frame's pass 532040, when a Checkpoint has left its token at manager+80 and the
// gate function at manager+C0 (375DF0) says yes. A no leaves the token where it is and the game asks again in the next frame. So the gate
// says no while a spare is in the world; the spare leaves by its own authored despawn (the friend's game follows, as for any NPC), the save
// is made, and the spare may come back. The images made for a friend (fresh_checkpoint.cpp) do not ask the gate: they hold it.
namespace aimp {
void SecondAlienInstall(uintptr_t base);
// Every session tick. guest: this game is a guest in the host's world. playing: the friend is in. hosts: this game is the host. leaves: a level change.
void SecondAlienSession(bool guest,bool playing,bool hosts,bool leaves);
void SecondAlienSpawned(uint32_t leaf,uint32_t parent);     // the mod asks for this pair now (ignored unless it is a spare)
bool SecondAlienMayReturn();                                // true once: a save has taken it out and is made
// In the CATHODE phase of npc_lifecycle_native.h, after its own.
void SecondAlienPhase(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback);
std::string SecondAlienJson();
}
