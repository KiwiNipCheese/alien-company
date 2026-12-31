#pragma once
#include <cstdint>
#include <string>

// The death of an NPC on the friend's machine ([net] npc_death_fall), and what a death looked like on either machine.
//
// The host's word is "health 0" and nothing else. The engine has no fall in that: a death is the answer of the character's logic to a MESSAGE
// (Character vt+2C, 3760C0: the message into body+33F0, then one run of the behaviour tree, whatever spec+1F says), which the hit itself posts on the
// host. Without one the body stands for a second in HEALTH_REACHED_ZERO (39140), without the host's pose, which ends at health 0; then the engine posts
// 0x1A itself, and the request that protects the death action (type 5 for action 13, 313030) was refused as foreign work: 21 of 25
// dead stood for 2.1 to 3.7 s. Now the same message is posted in the body's next AI phase, where its tree would run, and that request passes.
//
namespace aimp {
// native_health_sync.cpp, right after a replica's commit of 0.
void NpcDeathFallCommitted(uintptr_t body,uint32_t id,uint32_t generation,uint32_t kind);
// full_player_ownership.cpp, before 3342A0.
void NpcDeathFallAiPhase(uintptr_t body);
// The one request of the death action itself, on a dead body.
bool NpcDeathFallPermits(uintptr_t body,uintptr_t request);
// [net] npc_kill_picture: this body has just been let go, by the Alien or out of a finishing blow (the host told it with health 1 while it was held,
// net/npc_kill_picture.h), and has not dropped yet. Its own pose is the neutral stance: falling from there it stood up from the dead.
// So it drops from the host's pose, in the first animation phase after its death: npc_pose_native.cpp NpcPoseDrop.
bool NpcDeathFallShowsHost(uintptr_t body);
void NpcDeathFallDropped(uintptr_t body,unsigned frames,bool done,unsigned again,float lowest,float lift);
// Twin only, host (twin-npc-held:<ms>|0): every person and Joe that dies counts as held for so long, as in the Alien's kill; what the friend sees of a hold and its end.
const char* NpcDeathHeldTwin(uint32_t ms);
bool NpcDeathHeldForTest(uintptr_t body);
// Once a frame on either machine, for every NPC of the level: `hostRoot` where the host has it (null on the host).
void NpcDeathWatch(uintptr_t body,uint32_t id,uint32_t generation,uint32_t kind,uint32_t leaf,uint32_t parent,const float* hostRoot);
void NpcDeathWatchReset();
// Twin only, host (twin-npc-pace:<0..3>|off): the target speed of every person and Joe that goes somewhere by itself (steering+194, LOCOMOTION_TARGET_SPEED),
// so that a patrol runs along its own way at the speed the engine gives it.
const char* NpcPaceLever(int pace);
std::string NpcDeathFallJson();
}
