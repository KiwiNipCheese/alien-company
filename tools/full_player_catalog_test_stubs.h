#pragma once
// Existing component fixtures do not simulate a cross-load catalog lease.
// Dedicated catalog and rebind fixtures exercise the actual new implementation.
#include "game/full_player_catalog_lifetime.h"
namespace aimp {
bool FullPlayerCatalogLifetimeInstall(uintptr_t){return false;}
bool FullPlayerCatalogLifetimeRebindScope(uint64_t,uintptr_t,const FullPlayerNativeContext&){return false;}
bool FullPlayerCatalogLifetimeRetirementScope(uint64_t,uintptr_t,const FullPlayerNativeContext&){return false;}
bool FullPlayerCatalogLifetimeRebind(uint64_t,const FullPlayerNativeContext&,FullPlayerCatalogRebindBookkeeping){return false;}
bool FullPlayerCatalogLifetimeAdoptRetirement(uint64_t,const FullPlayerNativeContext&,FullPlayerCatalogRebindBookkeeping){return false;}
void FullPlayerCatalogLifetimePhase(uintptr_t,void*,unsigned){}
const char* FullPlayerCatalogLifetimeRebindRefusal(){return "";}
bool FullPlayerCatalogLifetimeLeave(uint64_t,uint32_t){return false;}
}
