#pragma once
#include "game/npc_position_native.h"
namespace aimp {
// Prime before the coordinated native load commits. The key is local admission
// state, never a native actor pointer or an NPC movement protocol epoch.
struct NpcReplicaBootstrapKey {
    uint64_t host=0,hostNonce=0,clientNonce=0;
    uint32_t sequence=0,generation=0;bool client=false;
    bool operator==(const NpcReplicaBootstrapKey&) const=default;
};
struct NpcReplicaBootstrapFailure {
    bool retained=false,worldReady=false;
    NpcReplicaBootstrapKey key;
    uint32_t generation=0,beganAt=0,firstActorAt=0,worldReadyAt=0,failedAt=0,held=0,adopted=0,mode=0;
    NpcPositionActor actor;
    const char* reason="none";
};
struct NpcReplicaBootstrapSnapshot {
    bool active=false,ready=false,committed=false,failed=false;
    // expected: the records this load lease took (any species, any number).
    uint32_t expected=0,held=0,adopted=0,generation=0;
    uint32_t scriptPending=0,scriptVisits=0,scriptDeferred=0,scriptResumed=0,scriptDiscarded=0,scriptReleased=0,scriptRefused=0;
    bool scriptAvailable=false,scriptQuarantined=false;
    NpcPositionActor scriptActor;
    const char* state="idle";
    bool worldReady=false;
    uint32_t beganAt=0,firstActorAt=0,worldReadyAt=0;
    NpcReplicaBootstrapFailure firstFailure;
};
bool NpcReplicaBootstrapBegin(const NpcReplicaBootstrapKey&);
// Exact load key plus original checkpoint/world readiness. Idempotent calls do
// not restart the 15-second native admission deadline; early actor gates remain
// installed throughout the separately bounded native load.
bool NpcReplicaBootstrapWorldReady(const NpcReplicaBootstrapKey&);
NpcReplicaBootstrapSnapshot NpcReplicaBootstrapRead();
// Host releases only its provisional records; client retains the same records
// after all eight have transferred to the ordinary replica adapter.
bool NpcReplicaBootstrapCommit(const NpcReplicaBootstrapKey&);
bool NpcReplicaBootstrapMatches(const NpcReplicaBootstrapKey&);
// Client: the host does not stream this path (its roster says so). Drop the
// provisional record so admission does not wait for it; it stays native-local.
bool NpcReplicaBootstrapRelease(const entity_path::Path&);
// This process is the client of an armed NPC load lease (from before the native
// load until reset): its NPCs are replicas of the host's, held passive.
bool NpcReplicaBootstrapClient();
// Local replay may retire only the provisional admission it actually primed.
bool NpcReplicaBootstrapCancel(const NpcReplicaBootstrapKey&);
void NpcReplicaBootstrapReset();
// Existing native scheduler/decision boundaries only. No engine state writes.
void NpcReplicaBootstrapActorPhase(uintptr_t body);
// Sole native14B210 PlayAnimation hook delegates before its original enqueue.
// These APIs use the same CATHODE fence as command dispatch; no gate lock is
// held across native target resolution, reference operations or original start.
using NpcReplicaScriptStart=bool(__thiscall*)(void*,void*,void*);
void NpcReplicaBootstrapSetScriptHook(uintptr_t base,NpcReplicaScriptStart original);
bool NpcReplicaBootstrapScriptStart(void* self,void* handle,void* trigger,bool& result);
void NpcReplicaBootstrapScriptPhase(uintptr_t base,void* manager,unsigned mode);
bool NpcReplicaBootstrapScriptsIdle();
bool NpcReplicaScriptsQuarantined();   // a held script start could not be given back: until NpcReplicaScriptsForget
void NpcReplicaScriptsForget();        // game/partner_leftovers.h
void NpcReplicaScriptsTwinQuarantine();   // twin only
struct NpcReplicaGateSnapshot {
    bool available=false,active=false,owned=false;
    uint32_t id=0,generation=0,actors=0,quiescing=0;
    uint64_t denied=0,permitted=0,idleHits=0,attackDenied=0,conflicts=0;
    // Declines of a passive replica: CATHODE script requests (the script fence).
    uint64_t scriptFenced=0;
    // Requests refused before the body had a record (NpcReplicaGateExpect), and foreign ones ended so that the replica can begin.
    uint64_t early=0,ended=0;
    const char* state="unavailable";
};
void NpcReplicaGateInstall();
// Parent calls only after BOTH existing idle/attack hook integrations installed.
void NpcReplicaGateSetDecisionHooks(bool available);
bool NpcReplicaGateAcquire(const NpcPositionActor& actor);
bool NpcReplicaGateOwned(uintptr_t body,uint32_t id,uint32_t generation);
void NpcReplicaGateRemove(const entity_path::Path& path);
// Software-only release after an exact native destructor/absence receipt.
// Does not refresh identity or dereference the retired actor.
void NpcReplicaGateForgetRetired(const NpcPositionActor& actor);
void NpcReplicaGateReset();
// Client: the script pairs (leaf, parent) the host streams now. A body of one of them is the host's to move from its first moment: what a
// level script or the body's own tree asks of it before its record exists is refused. Without this one CMD_GoTo that came first stayed in
// the body's list for good, and the replica was never taken over. Zero pairs: nobody is expected.
void NpcReplicaGateExpect(const uint32_t (*pairs)[2],unsigned count);
// Client: this very body has to become the host's replica now (npc_takeover.h). Records of other lives at its address or of its pair go; what
// is still in its request list is ended in its next phase, an authored activity (mode 5) only with `activity`.
void NpcReplicaGateTakeOver(const NpcPositionActor& actor,bool activity);
// What keeps this body's decisions: "mode M requests T/S,T/S|T/S" (list one | list two). True while it plays an authored activity.
bool NpcReplicaGateDescribe(uintptr_t body,char* text,size_t capacity);
NpcReplicaGateSnapshot NpcReplicaGateRead(uintptr_t body=0);
bool NpcReplicaGateIdleOverride(uintptr_t node,uintptr_t body);
bool NpcReplicaGateAttackBlocked(uintptr_t body);
void NpcReplicaGateForgetRequest(uintptr_t body,uintptr_t request);
// Permit only the exact peractor request during its synchronous native submit.
// No gate mutex remains held across native code or nested callbacks.
class NpcReplicaGatePermit {
    uintptr_t previousBody_=0,previousRequest_=0;uint32_t previousId_=0,previousGeneration_=0;
public:
    NpcReplicaGatePermit(uintptr_t body,uint32_t id,uint32_t generation,uintptr_t request);
    ~NpcReplicaGatePermit();
    NpcReplicaGatePermit(const NpcReplicaGatePermit&)=delete;
    NpcReplicaGatePermit& operator=(const NpcReplicaGatePermit&)=delete;
};
}
