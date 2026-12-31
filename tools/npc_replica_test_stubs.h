#pragma once
// Unrelated legacy unit tests substitute only the newly connected NPC boundary.
// Native replica and gate tests compile their production implementations instead.
#include "game/npc_replica_native.h"
#include "game/npc_replica_ai.h"
#include "npc_pose_test_stubs.h"
#include "npc_paired_test_stubs.h"
#include "native_health_test_stubs.h"
#include "npc_lifecycle_test_stubs.h"
#include <string>
namespace aimp::npc_replica_test {
inline unsigned submissions=0,resets=0;
inline bool available=false;
inline NpcPositionActor actor;
inline npc_position::State frame;
inline NpcReplicaNativeSnapshot (*read)()=nullptr;
}
namespace aimp {
inline void NpcReplicaNativeInstall(){}
inline bool NpcReplicaNativeAvailable(){return npc_replica_test::available;}
inline bool NpcReplicaNativeSubmit(const NpcPositionActor& a,const npc_position::State& s,uint32_t){++npc_replica_test::submissions;npc_replica_test::actor=a;npc_replica_test::frame=s;return true;}
inline bool NpcReplicaNativePresentation(const NpcPositionActor&,npc_position::State&,uint32_t&){return false;}
inline bool NpcReplicaNativeBeginPairedReady(const NpcPositionActor&){return false;}
inline void NpcReplicaNativeReset(){++npc_replica_test::resets;}
inline void NpcReplicaNativeRemove(const entity_path::Path&){}
inline void NpcReplicaNativeRemoveForLifecycle(const entity_path::Path&){}
inline bool NpcReplicaNativeLifecycleQuiescent(const NpcPositionActor&){return true;}
inline void NpcReplicaNativeSchedulerTick(uintptr_t){}
inline void NpcReplicaNativePhysicsTick(){}
inline void NpcReplicaNativeSetVelocityHook(bool){}
inline bool NpcReplicaNativeVelocityCandidate(uintptr_t,uintptr_t){return false;}
inline bool NpcReplicaNativePrepareVelocity(uintptr_t,uintptr_t,const float*,float,float[4],NpcReplicaVelocityToken*){return false;}
inline void NpcReplicaNativeVelocityReturned(const NpcReplicaVelocityToken&){}
inline NpcReplicaNativeSnapshot NpcReplicaNativeRead(){NpcReplicaNativeSnapshot s;
    if(npc_replica_test::read)return npc_replica_test::read();
    s.available=s.headingAvailable=s.movingHeadingAvailable=npc_replica_test::available;return s;}
inline std::string NpcReplicaNativeJson(){return "{}";}
inline void NpcReplicaGateSetDecisionHooks(bool){}
inline bool NpcReplicaGateIdleOverride(uintptr_t,uintptr_t){return false;}
inline bool NpcReplicaGateAttackBlocked(uintptr_t){return false;}
inline void NpcReplicaGateForgetRetired(const NpcPositionActor&){}
}
