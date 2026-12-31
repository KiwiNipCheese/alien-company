#pragma once
#include "game/npc_position_native.h"
#include <cstdint>
#include <string>

namespace aimp {
// Host-authored native action 18 on the client's generic Alien replica
// (net/native_action_wire.h NAC1): the vent entry/exit transitions the host's
// vent controller runs with 2579F0 and no request, so a held replica never
// plays them by itself.
//
// Host: NpcNativeActionObserved runs after the original 2568B0 constructor
// (alien_lifecycle_native.cpp). It accepts a locally owned (spec+1F = 1) generic
// Alien while a client's copy is bound, skips an 18 the CMD queue produced
// (body+3570 holds a request: the authored command path, HKL1's kill among
// them), a paired one (+297) and one a hiding kill owns, and queues a reliable
// Begin; the session tick queues End when that action left +36C.
//
// Client: the replica scheduler (npc_replica_native.cpp ReplicaSchedule) asks
// NpcNativeActionSchedulePhase for the replica of each pair. Start: the
// scheduler retired its own steering request and holds the decision gate;
// NpcNativeActionStart then replays the descriptor through the complete 2579F0
// transition (alien_activity_descriptor.cpp, generic rows). Owns: the replayed
// 18 is still the replica's action; steering, velocity override, corrections,
// visibility and the streamed pose stand aside (256BE0 shows the body itself on
// an exit). An End whose presented time is CancelMs past while the replica's 18
// still plays cancels it through its original VT34.
void NpcNativeActionObserved(uintptr_t base,uintptr_t action,const void* description,uint32_t extra);
void NpcNativeActionTick(uint64_t authority,const uint64_t* admitted,unsigned count);
bool NpcNativeActionReceive(uint64_t sender,const uint8_t* data,unsigned size);
void NpcNativeActionReset();
enum class NpcNativeActionPhase {None,Start,Owns,Retire};
NpcNativeActionPhase NpcNativeActionSchedulePhase(const NpcPositionActor&,uint32_t presentationMs);
bool NpcNativeActionStart(const NpcPositionActor&);
// The host's root at the pending Begin of this replica's pair (what Start will
// replay from): a hidden replica is reset onto it first (a vent exit).
bool NpcNativeActionPendingRoot(const NpcPositionActor&,float root[3]);
// Retire (End presented): the scheduler cancels the replayed 18 (VT34 16E0),
// runs the action's own in-place idle transition 25BDD0 and reports whether
// the 18 left +36C; 30 refused attempts release ownership anyway.
bool NpcNativeActionCancel(const NpcPositionActor&);
void NpcNativeActionRetired(const NpcPositionActor&,bool transitioned);
// Cheap: true while a replayed 18 is this replica's current action.
bool NpcNativeActionOwns(const NpcPositionActor&);
// The relay is off (level change, partner gone): a replica that closes now ends its replayed 18 itself.
bool NpcNativeActionWindingDown();
std::string NpcNativeActionJson();
}
