#pragma once
#include <cstdint>
#include "game/entity_path.h"
#include "game/door_operation.h"
namespace aimp {
void DoorTraceInstall();
bool DoorTraceBegin(bool echoClose=false);
bool DoorTraceEnd();
void DoorTracePoll();
struct DoorOpenSnapshot {
    uint64_t transaction=0;
    uint32_t generation=0,allocation=0;entity_path::Path path;
    bool bindingValid=false,pending=false,applying=false,referencesIdle=false,referencesFailed=false;
    const char* state="idle";uint32_t entity=0,before=0,after=0,current=0,result=0,visits=0;
    float distance=0;bool opened=false,closed=false,close=false;
    DoorOperation operation=DoorOperation::Open;
};
const char* DoorOpenNearest(uint32_t generation,uintptr_t player,bool close=false);
const char* DoorRequestPath(uint32_t generation,uintptr_t player,const entity_path::Path& path,bool close);
DoorOpenSnapshot DoorOpenRead(uint32_t generation);
bool DoorCancelPending();
bool DoorNativeReferencesIdle();
bool DoorNativeReferencesFailed();
// Forgets references into a pool that is gone (never given back through another one); door use works again.
bool DoorNativeReferencesRecover();
void DoorRetireUseSources();
bool DoorPathFlags(const entity_path::Path& path,uint32_t& flags);
struct DoorPathSnapshot {uint32_t generation=0,entity=0,allocation=0,flags=0;};
bool DoorPathRead(const entity_path::Path& path,DoorPathSnapshot& out);
unsigned DoorObservedCount(uint32_t generation);
const char* DoorApplyPath(uint32_t generation,const entity_path::Path& path,bool close);
const char* DoorApplyOperation(uint32_t generation,const entity_path::Path& path,DoorOperation operation,
    uint32_t expectedEntity=0,uint32_t expectedAllocation=0);
const char* DoorApplyAuthoritativeOperation(uint32_t generation,uint64_t authorityLease,const entity_path::Path& path,DoorOperation operation,
    uint32_t expectedEntity,uint32_t expectedAllocation);
const char* DoorApplyPeerRequest(uint32_t generation,uint64_t peer,uint64_t playerEpoch,uint64_t admissionLease,
    uint64_t transaction,const entity_path::Path& path,bool close,uint32_t expectedEntity,uint32_t expectedAllocation,uint32_t expectedFlags,uint32_t sourceDeadline,bool force=false);
// Client door gate: native aperture changes refused, and friend opens sent to the host.
void DoorGateCounters(unsigned& blockedOpens,unsigned& blockedCloses,unsigned& captured);
// Client: opens a door did by its own logic because the host's door is open.
unsigned DoorGateFollowed();
// Host: irises kept open because the friend was in their way (game/door_hold.h).
unsigned DoorGateHeld();
// Client: this player is in the way of this iris.
bool DoorOwnPlayerInWay(uint32_t generation,const entity_path::Path& path);
// Client: doors that began to open after the friend's own game wanted them, and how long after (ms; slow = over 200).
struct DoorStarts {unsigned count=0,lastMs=0,maxMs=0,slow=0;int door=-1;};
DoorStarts DoorStartsRead();
// Door root (proxy +40) to a point; <0 unknown.
float DoorDistanceTo(uint32_t entity,const float* point);
// Client retry of a friend's refused open (net/door_retry.h): the local player still within capture reach of
// this requestable door, which is settled shut and unlocked here (flags/distance read back for the log).
bool DoorRetryEligible(uint32_t generation,const entity_path::Path& path,uint32_t* flags=nullptr,float* distance=nullptr);
bool DoorCancelRequest(uint64_t transaction);
// The UI_Icon start output (4D24F0) without the local-use capture: false while the hook is not installed.
bool DoorTraceUiStartOriginal(void* subject,void* handle,void* trigger);
}
