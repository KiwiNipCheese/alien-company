#pragma once
// Unrelated existing fixtures only. Never a substitute for the Alien consumer
// in native replay. No Alien registration or application succeeds by default.
#include "game/alien_replica_native.h"
#include "hiding_kill_native_test_stubs.h"
namespace aimp {
inline void AlienReplicaNativeInstall(){}
inline bool AlienReplicaNativeAvailable(){return false;}
inline bool AlienReplicaNativeSubmitBirth(const AlienReplicaOwnerBinding&,const AlienReplicaBirth&){return false;}
inline bool AlienReplicaNativeSubmit(const AlienReplicaOwnerBinding&,const npc_position::State&,uint32_t,uint32_t,uint32_t,uint32_t){return false;}
inline bool AlienReplicaNativeSubmitActivity(const AlienReplicaOwnerBinding&,const alien_activity::Sample&,uint32_t){return false;}
inline bool AlienReplicaNativeSubmitDrive(const AlienReplicaOwnerBinding&,const alien_drive::Sample&,uint32_t){return false;}
inline bool AlienReplicaNativeSubmitRelocation(const AlienReplicaOwnerBinding&,const alien_relocation::Event&,uint32_t){return false;}
inline void AlienReplicaNativeObserveSource(const NpcPositionActor*){}
inline void AlienReplicaNativeSourceRelocated(const NpcPositionActor&){}
inline bool AlienReplicaNativeCaptureDrive(const NpcPositionActor&,alien_drive::Sample& out,bool* failed){out={};if(failed)*failed=false;return false;}
inline bool AlienReplicaNativeCaptureDriveAtRoot(const NpcPositionActor&,alien_drive::Sample& out,bool* failed){out={};if(failed)*failed=false;return false;}
inline bool AlienReplicaNativeSourceVelocityCandidate(uintptr_t,uintptr_t){return false;}
inline uint64_t AlienReplicaNativeSourceVelocityBegin(uintptr_t,uintptr_t,const float*,float){return 0;}
inline void AlienReplicaNativeSourceVelocityReturned(uint64_t){}
inline bool AlienReplicaNativeSubmitTraversal(const AlienReplicaOwnerBinding&,const alien_traversal::Event&,uint32_t){return false;}
inline bool AlienReplicaNativeSubmitTraversalHeartbeat(const AlienReplicaOwnerBinding&,const alien_traversal::Event&,uint32_t){return false;}
inline bool AlienReplicaNativePresentation(const NpcPositionActor&,npc_position::State&,uint32_t&){return false;}
inline bool AlienReplicaNativeBeginPairedReady(const NpcPositionActor&){return false;}
inline bool AlienReplicaNativeBeginHidingKillReady(const NpcPositionActor&){return false;}
inline void AlienReplicaNativeReset(){}
inline bool AlienReplicaNativeBusy(){return false;}
inline AlienReplicaNativeSnapshot AlienReplicaNativeRead(){return {};}
inline std::string AlienReplicaNativeJson(){return "{}";}
inline void AlienReplicaNativeSchedulerTick(uintptr_t){}
inline void AlienReplicaNativePhysicsTick(){}
inline void AlienReplicaNativeSetVelocityHook(bool){}
inline bool AlienReplicaNativeVelocityCandidate(uintptr_t,uintptr_t){return false;}
inline bool AlienReplicaNativePrepareVelocity(uintptr_t,uintptr_t,const float*,float,float[4]){return false;}
inline uint64_t AlienReplicaNativeVelocityBegin(uintptr_t,uintptr_t,const float*,const float*,float){return 0;}
inline void AlienReplicaNativeVelocityReturned(uint64_t){}
inline uintptr_t AlienReplicaNativeYawBegin(uintptr_t){return 0;}
inline void AlienReplicaNativeYawOperand(uintptr_t,float*){}
inline bool AlienReplicaNativeYawCommit(uintptr_t,uintptr_t,float&){return false;}
inline void AlienReplicaNativeYawEnd(uintptr_t){}
inline void AlienReplicaNativeSetYawHook(bool){}
inline void AlienReplicaOwnerActorPhase(uintptr_t){}
}
