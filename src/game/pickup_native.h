#pragma once
#include "net/pickup_wire.h"
#include <string>
namespace aimp {
struct PickupNativeSnapshot {
    bool installed=false,armed=false,open=false,pending=false,result=false,failed=false,retiring=false,nativeExecuted=false;
    uint32_t generation=0,observed=0,granted=0,completedMs=0,inventoryBefore=0,inventoryAfter=0;const char* reason="idle";
    pickup_wire::Packet request;
};
bool PickupNativeInstall(uintptr_t base);
bool PickupNativeAvailable();
void PickupNativePhase(uintptr_t base,void* manager,unsigned mode);
bool PickupNativeArm(const pickup_wire::LoadKey&,const pickup_wire::Epoch& local,const pickup_wire::Epoch& peer,uint64_t peerId);
// Offline recorder enrollment. Commands queue a real callback; the production
// hook, host permit, original grant and recorded equipment receipt still run.
bool PickupNativeArmSource(const pickup_wire::LoadKey&,const pickup_wire::Epoch& local,const pickup_wire::Epoch& peer,uint64_t peerId,uint32_t sourceStartMs);
const char* PickupNativeQueueSource(const entity_path::Path&,uint32_t generation,uint32_t sourceStartMs);
std::string PickupNativeSourceJson();
bool PickupNativeOpen();
PickupNativeSnapshot PickupNativeRead();
// Observe authoritative native supply quantity and physical reach. No grant.
bool PickupNativeCheck(const pickup_wire::Packet&,bool remote,uint64_t peer,uint32_t& initial);
bool PickupNativeObserve(const entity_path::Path&,uint32_t itemKey,uint32_t& initial);
bool PickupNativeAuthorize(uint64_t transaction,bool allowed);
// Twin only: twin-pickup:<index> takes that pickup of the level's catalog (within reach) by the engine's own callback, once per call;
// twin-pickup:at:<index> says where it lies ("x,y,z").
const char* PickupNativeTwin(const char* argument);
bool PickupNativeAcknowledge(uint64_t transaction);
void PickupNativeClear();
bool PickupNativeRetireReady();
void PickupNativeForget();   // game/partner_leftovers.h
bool PickupNativeCloseIdleSource(bool terminalDeath=false);
// Read-only census (game/loot_seed.h): the item key and supply quantity this
// endpoint observed per catalog index. Both PCs agree when their loot agrees.
// sweeps: complete passes over the catalog since the channel armed (the native
// phase observes four entries per call); the census is complete from 1.
struct PickupNativeCensusEntry {uint32_t key=0,quantity=0;bool known=false;};
unsigned PickupNativeCensus(PickupNativeCensusEntry* out,unsigned capacity,unsigned* sweeps=nullptr);
}
