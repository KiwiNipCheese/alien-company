#pragma once
// Absent native boundary for unrelated offline fixtures only. Live replay links
// the actual two-actor native consumer; none of its admissions succeed here.
#include "game/player_hiding_kill_native.h"
namespace aimp::hiding_kill_test {
inline bool (*owns)(const NpcPositionActor&)=nullptr;
inline bool retiring=false;
inline unsigned clears=0;
}
namespace aimp {
inline bool PlayerHidingKillNativePrepare(uint64_t,uint64_t,const npc_position::Epoch&,uint64_t,uint64_t,uint32_t){return false;}
inline bool PlayerHidingKillNativeSourceBegin(uint32_t){return false;}
inline void PlayerHidingKillNativeSourceEnd(){}
inline bool PlayerHidingKillNativeCapture(hiding_kill::Event& out,NpcPositionActor& actor){out={};actor={};return false;}
inline void PlayerHidingKillNativeCaptured(const hiding_kill::Event&){}
inline bool PlayerHidingKillNativeSubmit(const AlienReplicaOwnerBinding&,const hiding_kill::Event&,uint32_t,uint32_t){return false;}
inline bool PlayerHidingKillNativeSubmitGeneric(const NpcPositionActor&,uint32_t,const hiding_kill::Event&,uint32_t,uint32_t){return false;}
inline PlayerHidingKillNativeSnapshot PlayerHidingKillNativeRead(){return {};}
inline void PlayerHidingKillNativeClear(){++hiding_kill_test::clears;}
inline bool PlayerHidingKillNativeRetireReady(){return !hiding_kill_test::retiring;}
inline void PlayerHidingKillNativePhase(uintptr_t,void*,unsigned){}
inline bool PlayerHidingKillNativeOwns(const NpcPositionActor& actor){return hiding_kill_test::owns&&hiding_kill_test::owns(actor);}
}
