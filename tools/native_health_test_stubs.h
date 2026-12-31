#pragma once
// Transport/ownership adapter fixtures only. These explicit unavailable native
// outcomes do not replace the production consumer in a game/replay acceptance.
#include "game/native_health_sync.h"
namespace aimp::native_health_test {inline bool queueAccepted=false;inline NativeHealthSyncSnapshot (*read)()=nullptr;}
namespace aimp {
bool NativeHealthSyncInstall(uintptr_t){return false;}
bool NativeHealthSyncSubmit(const NpcPositionActor&,uint64_t,const npc_position::Epoch&,uint32_t,uint32_t){return native_health_test::queueAccepted;}
void NativeHealthSyncActorPhase(uintptr_t){}
void NativeHealthSyncReset(){}
void NativeHealthSyncResetAndroid(){}
void NativeHealthSyncRemove(const entity_path::Path&){}
NativeHealthSyncSnapshot NativeHealthSyncRead(){return native_health_test::read?native_health_test::read():NativeHealthSyncSnapshot{};}
bool NativeHealthSyncSuppress(uintptr_t){return false;}
bool NativeHealthSyncPermitsDeath(uintptr_t,uintptr_t){return false;}
bool NativePlayerHealthCapture(bool,uint32_t& health,uint32_t& maximum){health=maximum=0;return false;}
bool NativePlayerHealthBeginTerminalDrain(uint64_t,uint64_t,uint32_t){return false;}
bool NativePlayerHealthTerminalDrainActive(){return false;}
bool NativePlayerHealthBootstrapBegin(uint64_t,uint64_t,uint64_t,uint32_t,uint32_t){return false;}
bool NativePlayerHealthBootstrapWorldReady(uint64_t,uint64_t,uint64_t,uint32_t,uint32_t){return false;}
bool NativePlayerHealthBootstrapTransfer(uint64_t,uint64_t,uint64_t,uint32_t,uint64_t,uint32_t){return false;}
NativePlayerHealthBootstrapSnapshot NativePlayerHealthBootstrapRead(){return {};}
void NativePlayerHealthBootstrapClear(){}
bool NativePlayerHealthSubmit(bool,uint64_t,uint64_t,uint32_t,uint32_t,uint32_t){return false;}
NativePlayerHealthSnapshot NativePlayerHealthRead(bool){return {};}
void NativePlayerHealthClear(){}
}
