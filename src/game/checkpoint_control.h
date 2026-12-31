#pragma once
#include <cstdint>
#include "game/checkpoint_state.h"
#include "game/roster_settle.h"
namespace aimp {
struct CheckpointSnapshot {
    // busy is the native 77B630 predicate: true for saves AND loads. Use
    // activity (game/checkpoint_state.h) to tell them apart.
    bool valid=false, busy=false, catalogReady=false, pending=false;
    int currentSlot=-1, previousSlot=-1;
    checkpoint_state::Raw raw{};
    checkpoint_state::Activity activity=checkpoint_state::Activity::Idle;
    bool LoadInFlight() const {return valid&&checkpoint_state::LoadInFlight(raw);}
    bool Saving() const {return valid&&activity==checkpoint_state::Activity::Save;}
};
CheckpointSnapshot CheckpointRead();
const char* CheckpointLoadCurrent();
const char* CheckpointLoadSlot(unsigned slot);
// Completion evidence for the multiplayer checkpoint barrier: fresh native
// player, idle save manager and a stable authored NPC roster in this generation.
bool CheckpointWorldReady(uint32_t generation);
// The same with a shorter wait for the still roster (game/roster_settle.h Rule).
bool CheckpointWorldSettled(uint32_t generation,roster_settle::Rule rule);
// This world was entered by both games with one load, or comes out of the host's image (net/load_channel.cpp): CheckpointWorldReady takes the quick rule there. The barrier
// has just waited for a still list on both sides, and the friend's NPCs are passive from their first frame on: a second full second
// (up to 1.2 s with the host standing in its new level) decided nothing.
void CheckpointWorldEnteredTogether(uint32_t generation);
}
