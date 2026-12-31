#pragma once
// Only unrelated offline fixtures use this absent native paired boundary.
// Integrated replay always links the actual native consumer.
#include "game/npc_paired_native.h"
namespace aimp {
inline bool (*npcPairedOwnedTest)(const NpcPositionActor&,uint64_t)=nullptr;
// Optional channel-fixture hooks: a queued native encounter fault and a count of
// per-encounter removals. Defaults keep the absent native boundary.
inline bool (*npcPairedTakeFaultTest)(npc_paired::Event&)=nullptr;
inline unsigned npcPairedRemovedTest=0;
inline bool NpcPairedNativeAvailable(){return false;}
inline bool NpcPairedNativeAlienAvailable(){return false;}
inline bool NpcPairedNativeTakeFault(npc_paired::Event& e){return npcPairedTakeFaultTest&&npcPairedTakeFaultTest(e);}
inline bool NpcPairedNativeTakeFaultAlien(npc_paired::Event&){return false;}
inline void NpcPairedNativeObserveRoster(const NpcPositionActor*,unsigned,bool){}inline void NpcEyesObserveRoster(const NpcPositionActor*,unsigned,bool){}
inline void NpcPairedNativeObserveAlien(const NpcPositionActor*,bool){}
// Optional channel-fixture capture (the host's latest paired state and its journaled open state).
inline bool (*npcPairedCaptureTest)(const NpcPositionActor&,npc_paired::Event&,npc_paired::Event*)=nullptr;
inline bool NpcPairedNativeCapture(const NpcPositionActor& a,npc_paired::Event& e,npc_paired::Event* open){
    if(open)*open={};return npcPairedCaptureTest&&npcPairedCaptureTest(a,e,open);}
inline void NpcPairedNativeCaptured(const NpcPositionActor&,uint64_t,uint32_t){}
inline void NpcPairedNativeWindow(const NpcPositionActor&,const npc_position::Epoch&,uint64_t){}
inline bool NpcPairedNativeSourceFailed(const NpcPositionActor&){return false;}
inline bool NpcPairedNativeEnrollSourceAlien(const NpcPositionActor&){return true;}
inline void NpcPairedNativeClearSourceAlien(){}
inline void NpcPairedNativeSourceDeath(uintptr_t,uint32_t,uint32_t){}
inline void NpcPairedNativeSourceStarted(uintptr_t,uint32_t){}
inline bool NpcPairedNativeSubmit(const NpcPositionActor&,const npc_position::Epoch&,const npc_paired::Event&,uint32_t){return false;}
inline bool NpcPairedNativeSubmitMash(const NpcPositionActor&,const npc_position::Epoch&,uint64_t,uint32_t,uint32_t){return false;}
inline bool NpcPairedNativeRead(const NpcPositionActor&,npc_paired::Event&,uint32_t&){return false;}
inline bool NpcPairedNativeReadMash(const NpcPositionActor&,npc_paired::Event&,uint32_t&){return false;}
inline void NpcPairedNativeAckMash(const NpcPositionActor&,uint64_t,uint32_t){}
inline void NpcPairedNativeTick(uintptr_t){}
inline bool NpcPairedNativeOwned(const NpcPositionActor& actor,uint64_t revision){return npcPairedOwnedTest&&npcPairedOwnedTest(actor,revision);}
inline bool NpcPairedNativeVictimBeginPending(uintptr_t){return false;}
inline const char* NpcPairedNativeHostAlienGrab(uintptr_t){return "grab_api_unavailable";}
inline bool NpcPairedNativeBusy(){return false;}
inline bool NpcPairedNativeQuiescent(){return true;}
inline bool NpcPairedNativeRetireReady(const NpcPositionActor&){return true;}
inline bool NpcPairedNativeSourceQuiet(const NpcPositionActor&){return true;}
inline void NpcPairedNativeRemove(const entity_path::Path&,uint64_t){++npcPairedRemovedTest;}
inline void NpcPairedNativeShown(const entity_path::Path&,uint64_t){}
inline void NpcPairedNativeClear(){}
inline void NpcPairedNativeClearAndroid(){}
inline void NpcPairedNativeClearAlien(){}
inline std::string NpcPairedNativeJson(){return "{}";}
inline bool NpcPairedNativeSelect(uintptr_t,uintptr_t,uintptr_t,uint32_t,uint32_t,uint32_t&){return false;}
inline bool NpcPairedNativeSelectAlien(uintptr_t,uintptr_t,uintptr_t,uint32_t,uint32_t,uint32_t&){return false;}
inline void NpcPairedNativeAlienCompletion(uintptr_t,uint8_t){}
inline uint64_t NpcPairedNativeAlienTerminalBegin(uintptr_t,uint8_t,bool){return 0;}
inline void NpcPairedNativeAlienTerminalEnd(uint64_t,uintptr_t,uint8_t,bool){}
inline bool NpcPairedNativeProducer(uintptr_t,uintptr_t){return true;}
}
