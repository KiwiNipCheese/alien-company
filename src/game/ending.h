#pragma once
#include <cstdint>
#include <string>

// The end of the campaign for two players ([net] ending_together, default 1; ending_policy.h).
namespace aimp {
// Every script output (player_hiding_native.cpp PrivateOutput), CATHODE section held. True: dropped.
bool EndingOutput(uintptr_t entity, uint32_t key);
void EndingReset();
void EndingTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool EndingReceive(uint64_t sender, const uint8_t* data, unsigned size);
void EndingPhase(uintptr_t base, void* manager, unsigned mode);      // door_trace.cpp ProcessTriggers
// The credits of the campaign run on this machine: from the end film's end to the next world. Not a game over, and nobody is called back into this one.
bool EndingCredits();
std::string EndingJson();
}