#pragma once
// Unavailable medical boundary for unrelated adapter fixtures. Native medical
// execution/readback is exercised only by its production consumer in the game.
#include "game/full_player_heal.h"
#include "game/npc_death_fall.h"
#include "game/story_item.h"
namespace aimp {
inline bool testFlashback=false;
const story_item::Item* StoryItem(uint32_t slot){return story_item::Of(testFlashback,slot);}
inline unsigned testDeathsTold=0;
void NpcDeathFallCommitted(uintptr_t,uint32_t,uint32_t,uint32_t){++testDeathsTold;}
bool NpcDeathFallPermits(uintptr_t,uintptr_t){return false;}
bool FullPlayerHealInstall(uintptr_t){return false;}
bool FullPlayerHealAvailable(){return false;}
bool FullPlayerHealSourceBegin(uint32_t){return false;}
bool FullPlayerHealCaptureSource(FullPlayerHealEvent& out,FullPlayerEquipmentState*){out={};return false;}
bool FullPlayerHealSourceAck(uint32_t){return false;}
uint32_t FullPlayerHealSourceCompletedRevision(uint32_t){return 0;}
bool FullPlayerHealSubmit(uint64_t,uint64_t,uint32_t,const FullPlayerHealEvent&,bool,uint32_t){return false;}
void FullPlayerHealPassOver(uint64_t,uint64_t,uint32_t,const FullPlayerHealEvent&,bool,const char*){}
void FullPlayerHealPhase(const FullPlayerNativeContext&){}
FullPlayerHealSnapshot FullPlayerHealRead(){return {};}
void FullPlayerHealClear(){}
bool FullPlayerHealRetireReady(){return true;}
bool FullPlayerHealCommitAllowed(uintptr_t,uint32_t,uintptr_t){return false;}
bool FullPlayerHealSuppressUi(uintptr_t){return false;}
bool FullPlayerHealActivationAllowed(uintptr_t,uintptr_t){return false;}
}
