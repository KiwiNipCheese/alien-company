#pragma once
#include <cstdint>
#include <string>

// [spawn] coop_difficulty (coop_difficulty_policy.h): while a friend plays with this host, the values of the game's current difficulty set go
// some way towards its next harder one; without a friend, with another difficulty chosen in the menu, or switched off, they are the game's again.
// Only values in memory: a save holds the number of the set and nothing of this. The friend's game needs nothing, the host's NPCs decide.
namespace aimp {
void CoopDifficultyPhase(uintptr_t base,bool friendPlays);   // the frame's own trigger phase
std::string CoopDifficultyJson();
}
