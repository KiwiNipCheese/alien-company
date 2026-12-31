#pragma once
#include <cstdint>
#include <string>

// The eyes of the Working Joes on the friend's machine (what and why: game/npc_eyes_policy.h).
namespace aimp {
struct NpcPositionActor;
// Session thread, with the roster of the NPC channel.
void NpcEyesObserveRoster(const NpcPositionActor* actors, unsigned count, bool host);
// Game thread, the frame's own trigger pass (door_trace.cpp).
void NpcEyesPhase(uintptr_t base, void* manager);
std::string NpcEyesJson();
}
