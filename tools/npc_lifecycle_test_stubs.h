#pragma once
// Unrelated adapter fixtures only. The native lifecycle fixture links its actual
// implementation, and live replay always uses the actual native consumer.
#include "game/npc_lifecycle_native.h"
namespace aimp::npc_lifecycle_test {
inline bool available=true,quiescent=true;
inline bool (*sourceRead)(const NpcPositionActor&,NpcLifecycleSourceReceipt&)=nullptr;
inline bool (*read)(const entity_path::Path&,NpcLifecycleNativeSnapshot&)=nullptr;
inline bool (*enroll)(uint64_t,uint64_t,const npc_position::Epoch&,const NpcPositionActor&,uint32_t)=nullptr;
inline bool (*submit)(uint64_t,const npc_position::Epoch&,const entity_path::Path&,uint32_t,uint64_t,uint32_t)=nullptr;
inline bool (*settle)(const NpcPositionActor&)=nullptr;inline unsigned forgotten=0;
inline bool holds=true;inline unsigned leftovers=0;inline uintptr_t leftoverBody=0;
inline unsigned dropped=0;inline const char* refusal="its body here is busy";
inline unsigned spawnRequests=0;inline uint32_t spawnLeaf=0,spawnParent=0;
}
namespace aimp {
inline void NpcLifecycleNativeInstall(){}
inline bool NpcLifecycleNativeAvailable(){return npc_lifecycle_test::available;}
inline void NpcLifecycleNativeSetEventHook(bool){}
inline void NpcLifecycleNativeSetFlagsHook(bool){}
inline void NpcLifecycleNativeObserveRoster(const NpcPositionActor*,unsigned,bool){}
inline bool NpcLifecycleNativeSourceRead(const NpcPositionActor& actor,NpcLifecycleSourceReceipt& out){out={};return npc_lifecycle_test::sourceRead&&npc_lifecycle_test::sourceRead(actor,out);}
inline void NpcLifecycleNativeResetSource(){}
inline bool NpcLifecycleNativeSettleSource(const NpcPositionActor& actor){return npc_lifecycle_test::settle&&npc_lifecycle_test::settle(actor);}
inline bool NpcLifecycleNativeForgetReplica(const entity_path::Path&){++npc_lifecycle_test::forgotten;return true;}
inline bool NpcLifecycleNativeExerciseSource(const entity_path::Path&){return false;}
inline bool NpcLifecycleNativeEnroll(uint64_t authority,uint64_t self,const npc_position::Epoch& epoch,const NpcPositionActor& actor,uint32_t incarnation){return npc_lifecycle_test::enroll?npc_lifecycle_test::enroll(authority,self,epoch,actor,incarnation):npc_lifecycle_test::available;}
inline bool NpcLifecycleNativeSubmit(uint64_t authority,const npc_position::Epoch& epoch,const entity_path::Path& path,uint32_t incarnation,uint64_t revision,uint32_t sourceMs){return npc_lifecycle_test::submit&&npc_lifecycle_test::submit(authority,epoch,path,incarnation,revision,sourceMs);}
inline bool NpcLifecycleNativeRead(const entity_path::Path& path,NpcLifecycleNativeSnapshot& out){out={};return npc_lifecycle_test::read&&npc_lifecycle_test::read(path,out);}
inline void NpcLifecycleNativeResetReplica(){}
inline bool NpcLifecycleNativeQuiescent(){return npc_lifecycle_test::quiescent;}
inline void NpcLifecycleNativePhase(uintptr_t,void*,unsigned,NpcLifecycleAssign,NpcLifecycleAssign,NpcLifecycleCallback){}
inline bool NpcLifecycleNativeAllowEvent(uintptr_t,const uint32_t*,const uint32_t*,uint32_t){return true;}
inline bool NpcLifecycleNativeAllowFlags(uintptr_t,uintptr_t,uintptr_t,uint32_t,uint32_t){return true;}
inline uint64_t NpcLifecycleNativeBodyBegin(uintptr_t,bool,uintptr_t){return 0;}
inline void NpcLifecycleNativeBodyReturned(uint64_t,bool){}
inline bool NpcLifecycleNativeRequestSpawn(uint64_t,uint32_t leaf,uint32_t parent){++npc_lifecycle_test::spawnRequests;npc_lifecycle_test::spawnLeaf=leaf;npc_lifecycle_test::spawnParent=parent;return true;}
inline const char* NpcLifecycleNativeEnrollRefusal(){return npc_lifecycle_test::refusal;}
inline bool NpcLifecycleNativeDropStale(const NpcPositionActor&){++npc_lifecycle_test::dropped;return true;}
inline void NpcLifecycleNativeResetSpawns(){}
inline const char* NpcLifecycleNativeSpawnState(uint32_t,uint32_t){return "test";}
inline bool NpcLifecycleNativeHolds(const entity_path::Path&,uint32_t){return npc_lifecycle_test::holds;}
inline bool NpcLifecycleNativeRemoveLeftover(const NpcPositionActor& actor){++npc_lifecycle_test::leftovers;npc_lifecycle_test::leftoverBody=actor.body;return true;}
inline std::string NpcLifecycleNativeSpawnJson(){return "[]";}
}
