#pragma once
#include <cstdint>
// A character the level made for a scene only (attribute set CUTSCENE): it has no steering (body+42A8, +42AC), so nothing of its own ever moves
// it and no replica can be pinned to it. The host's drive never reached the friend's one, while its own script's poses were declined there as
// foreign work: the body the first door brace is taken from (HAB_AIRPORT crowbar_corpse) stood up alive in the friend's game. The friend's machine leaves such an actor to its own script.
namespace aimp::npc_cutscene {
constexpr uintptr_t kSteering = 0x42A8, kSteeringControl = 0x42AC;
template<class Read> bool Actor(uintptr_t body, Read read) {
    uint32_t steering = 0, control = 0;
    return body && read(body + kSteering, &steering) && read(body + kSteeringControl, &control) && !steering && !control;
}
}
namespace aimp {
bool NpcCutsceneActor(uintptr_t body);   // npc_replica_ai.cpp; [net] npc_cutscene_actors
}
