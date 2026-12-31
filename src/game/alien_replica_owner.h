#pragma once
#include "game/npc_position_native.h"
#include "net/npc_position_wire.h"

namespace aimp {
// Exact native authority owner; lifecycle primes before native construction.
struct AlienReplicaOwnerBinding {
    uint64_t authority=0,self=0;
    npc_position::Epoch epoch;
    uint32_t incarnation=0;
    NpcPositionActor actor;
};
struct AlienReplicaOwnerSnapshot {
    bool available=false,registered=false,identityValid=false,requestsQuiet=false,failed=false,bootstrap=false;
    uint32_t id=0,generation=0,incarnation=0;
    uint64_t idle=0,flagsDenied=0,targetDenied=0,responseDenied=0,motivationDenied=0;
    uint64_t lifecycleDenied=0,lifecycleQueuedRevision=0;
    const char* state="unavailable";
};
void AlienReplicaOwnerInstall();
void AlienReplicaOwnerSetIdleHook(bool available);
void AlienReplicaOwnerSetRequestHook(bool available);
bool AlienReplicaOwnerIdleOverride(uintptr_t node,uintptr_t actor);
// One verified direct M07 path only. No captured-template or nearest-body bind.
bool AlienReplicaOwnerCapture(NpcPositionActor&);
// Exact body returned by the authored factory, before its completion callback
// publishes the logical cache. Full path, request, registry and physics checks
// are identical to the existing first-scheduler adoption path.
bool AlienReplicaOwnerCaptureBody(uintptr_t body,NpcPositionActor&);
bool AlienReplicaOwnerRegister(const AlienReplicaOwnerBinding&);
bool AlienReplicaOwnerPrime(uint64_t authority,uint64_t self,const npc_position::Epoch&,uint32_t generation,uint32_t incarnation);
// Explicit host-only provisional decision owner, primed before native load.
// It has no replica request permit or invented peer/incarnation identity.
bool AlienReplicaOwnerBootstrapPrime(uint64_t host,uint32_t expectedGeneration);
bool AlienReplicaOwnerBootstrapBind(uint64_t host,const npc_position::Epoch&,uint32_t generation);
bool AlienReplicaOwnerBootstrapRelease(uint64_t host,const npc_position::Epoch&,uint32_t generation);
bool AlienReplicaOwnerBootstrapCancel(uint64_t host,uint32_t generation);
// Offline recording reservation for one already-present authored body. Unlike
// pre-load priming, it does not own decisions until an ordinary actor phase
// proves that no traversal/paired/scripted action is active.
struct AlienSourceAdmissionSnapshot {
    bool pending=false,held=false,ready=false,failed=false;
    uint32_t generation=0,id=0,body=0,startedMs=0;
    uint64_t phaseVisits=0;
    uint32_t phaseMs=0,mode=0,actionVtableRva=0,requestCount[2]{},firstRequestType[2]{};
    bool phaseIdentity=false,ordinary=false,traversalIdle=false,pairedOwned=false,hidingOwned=false;
    const char* phaseReason="no_exact_actor_phase";
    const char* reason="idle";
};
bool AlienReplicaOwnerSourceBegin(uint64_t host,const NpcPositionActor&);
AlienSourceAdmissionSnapshot AlienReplicaOwnerSourceRead(uint64_t host,const NpcPositionActor&);
bool AlienReplicaOwnerSourceEnroll(uint64_t host,const NpcPositionActor&);
void AlienReplicaOwnerSourceAbort(uint64_t host);
void AlienReplicaOwnerActorPhase(uintptr_t body);
bool AlienReplicaOwnerMatches(const AlienReplicaOwnerBinding&);
// Read-only identity test: no native critical section or auto-adoption. Safe
// for consumers already holding their own read-only snapshot lock.
bool AlienReplicaOwnerIdentity(const AlienReplicaOwnerBinding&,bool allowFailed=false);
bool AlienReplicaOwnerOwned(const NpcPositionActor&);
bool AlienReplicaOwnerOwns(uintptr_t body);
void AlienReplicaOwnerRequestRefusalFailed(uintptr_t request);
bool AlienReplicaOwnerRequestAllowed(uintptr_t request);
void AlienReplicaOwnerForgetRequest(uintptr_t body,uintptr_t request);
void AlienReplicaOwnerClear();
AlienReplicaOwnerSnapshot AlienReplicaOwnerRead();
class AlienReplicaRequestPermit {
    uintptr_t previousRequest_=0;uint64_t previousSerial_=0;bool active_=false;
public:
    AlienReplicaRequestPermit(const AlienReplicaOwnerBinding&,uintptr_t request);
    ~AlienReplicaRequestPermit();
    bool Active()const{return active_;}
    AlienReplicaRequestPermit(const AlienReplicaRequestPermit&)=delete;
    AlienReplicaRequestPermit& operator=(const AlienReplicaRequestPermit&)=delete;
};
// Admitted lifecycle consumer at the native trigger phase.
// Exact current binding + strictly newer authority revision; permits one native
// self-addressed100061 enqueue. Queued revision is not native teardown readback.
class AlienReplicaLifecyclePermit {
    void* section_=nullptr;uint64_t previousSerial_=0,previousRevision_=0;
    bool previousUsed_=false,active_=false;
public:
    AlienReplicaLifecyclePermit(const AlienReplicaOwnerBinding&,uint64_t revision);
    ~AlienReplicaLifecyclePermit();
    AlienReplicaLifecyclePermit(const AlienReplicaLifecyclePermit&)=delete;
    AlienReplicaLifecyclePermit& operator=(const AlienReplicaLifecyclePermit&)=delete;
    bool Active()const{return active_;}
};
}
