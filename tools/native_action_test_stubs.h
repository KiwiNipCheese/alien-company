#pragma once
// Absent host-creature presentation relays (npc_native_action.cpp NAC1 and
// npc_voice.cpp NVC1) for offline fixtures that link a consumer of them only.
// No replayed action ever owns a replica here and no line is ever due, unless a
// fixture sets the test phase/begin root below (a pending vent exit 18).
#include "game/npc_native_action.h"
#include "game/npc_voice.h"
namespace aimp {
inline NpcNativeActionPhase nativeActionTestPhase=NpcNativeActionPhase::None;
inline bool nativeActionTestRootValid=false;inline float nativeActionTestRoot[3]{};inline unsigned nativeActionTestStarts=0;
inline void NpcNativeActionObserved(uintptr_t,uintptr_t,const void*,uint32_t){}
inline NpcNativeActionPhase NpcNativeActionSchedulePhase(const NpcPositionActor&,uint32_t){return nativeActionTestPhase;}
inline bool NpcNativeActionStart(const NpcPositionActor&){
    if(nativeActionTestPhase!=NpcNativeActionPhase::Start)return false;
    ++nativeActionTestStarts;nativeActionTestPhase=NpcNativeActionPhase::None;return true;}
inline bool NpcNativeActionPendingRoot(const NpcPositionActor&,float* root){
    if(!nativeActionTestRootValid)return false;
    for(int i=0;i<3;++i)root[i]=nativeActionTestRoot[i];return true;}
// nativeActionTestPlays: a replayed 18 is the replica's action; its cancel is refused so many times, then it goes.
inline bool nativeActionTestPlays=false,nativeActionTestOff=false;inline unsigned nativeActionTestRefusals=0,nativeActionTestRetires=0;
inline bool NpcNativeActionOwns(const NpcPositionActor&){return nativeActionTestPlays;}
inline bool NpcNativeActionWindingDown(){return nativeActionTestOff;}
inline bool NpcNativeActionCancel(const NpcPositionActor&){
    if(!nativeActionTestPlays)return false;
    if(nativeActionTestRefusals){--nativeActionTestRefusals;return false;}return true;}
inline void NpcNativeActionRetired(const NpcPositionActor&,bool moved){++nativeActionTestRetires;if(moved||nativeActionTestRetires>=30)nativeActionTestPlays=false;}
}
