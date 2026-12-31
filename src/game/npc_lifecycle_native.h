#pragma once
#include "game/npc_position_native.h"
#include "net/npc_position_wire.h"
#include <string>

namespace aimp {
// A source tombstone requires shared authored despawn5389F0's original return,
// original body release/destructor returns, and absence from the native registry.
// It is retained independently of peer epochs and never inferred from omission.
struct NpcLifecycleSourceReceipt {
    NpcPositionActor actor;
    bool observed=false,pending=false,completed=false,failed=false;
    bool despawnReturned=false,releaseReturned=false,bodyReturned=false;
    bool exerciseRequested=false,exerciseQueued=false;
    bool pinCalled=false,pinReturned=false,referencesReleased=false;
    uint32_t exerciseAt=0,exerciseQueuedAt=0;
    uint64_t revision=0;
    uint32_t beganMs=0,sourceMs=0;
    const char* reason="not_observed";
};
struct NpcLifecycleNativeSnapshot {
    NpcPositionActor actor;
    npc_position::Epoch epoch;
    uint64_t authority=0,self=0,requestedRevision=0,appliedRevision=0;
    uint32_t incarnation=0,sourceMs=0,startedAt=0,queuedAt=0,returnedAt=0;
    bool enrolled=false,pending=false,failed=false,absent=false;
    bool nativeQueued=false,despawnReturned=false,releaseReturned=false,bodyReturned=false;
    bool pinCalled=false,pinReturned=false,referencesReleased=false;
    uint32_t queueCalls=0,localDenied=0;
    const char* reason="not_enrolled";
};
void NpcLifecycleNativeInstall();
bool NpcLifecycleNativeAvailable();
void NpcLifecycleNativeSetEventHook(bool);
void NpcLifecycleNativeSetFlagsHook(bool);
void NpcLifecycleNativeObserveRoster(const NpcPositionActor*,unsigned count,bool enabled);
bool NpcLifecycleNativeSourceRead(const NpcPositionActor&,NpcLifecycleSourceReceipt&);
void NpcLifecycleNativeResetSource();
// Host: an actor whose authored removal was not seen as it should be (or was misread). Gone from the engine's registry: its
// receipt is completed, the clients remove theirs as after any despawn (true). Still there: it is simply watched anew (false).
bool NpcLifecycleNativeSettleSource(const NpcPositionActor& actor);
// Client: gives up the replica of one actor (a failed removal, a body its own script took away); the next state from the host
// enrols what is there then. A body the host had already removed is removed here as well (RemoveLeftover). False while the engine
// is inside it.
bool NpcLifecycleNativeForgetReplica(const entity_path::Path& path);
// Client: the body of an actor whose life the host has ended (or whose script pair already lives again there) is removed by its own
// authored despawn, so that the pair's next life can be made here. False: a row still speaks for it, or it is not that actor any more.
bool NpcLifecycleNativeRemoveLeftover(const NpcPositionActor& actor);
// Why the last Enroll said no.
const char* NpcLifecycleNativeEnrollRefusal();
// Client: every record of another life that still speaks for this actor's script pair or for its body's address (the engine gives the memory
// of a character that is gone to the next one) is given up, so that this body can be enrolled. False while the engine is inside one of them.
bool NpcLifecycleNativeDropStale(const NpcPositionActor& actor);
// Client: this very life of the host's actor is bound to a body here (also while it is being removed).
bool NpcLifecycleNativeHolds(const entity_path::Path& path,uint32_t incarnation);
bool NpcLifecycleNativeTwinFail();   // twin only: the first tracked actor's lifetime counts as broken
// Explicit local source exercise. Invokes the authored Character pin once in the
// existing CATHODE phase; it cannot manufacture any completion receipt.
bool NpcLifecycleNativeExerciseSource(const entity_path::Path&);
bool NpcLifecycleNativeEnroll(uint64_t authority,uint64_t self,const npc_position::Epoch&,
    const NpcPositionActor&,uint32_t incarnation);
bool NpcLifecycleNativeSubmit(uint64_t authority,const npc_position::Epoch&,
    const entity_path::Path&,uint32_t incarnation,uint64_t revision,uint32_t sourceMs);
bool NpcLifecycleNativeRead(const entity_path::Path&,NpcLifecycleNativeSnapshot&);
// Client, host-driven creation: the authority streams this script pair and this
// process has no actor for it. Queues the ordinary authored spawn flag (5389C0)
// on the client's own CATHODE Character entity of that pair, dispatched in the
// CATHODE phase only when the native on_spawn predicate admits it; observes the
// body by pair, retries a bounded number of times. Idempotent per pair.
bool NpcLifecycleNativeRequestSpawn(uint64_t authority,uint32_t leaf,uint32_t parent);
// True while this endpoint's host-driven spawn of the pair has fired its spawn flag and the body is not
// observed yet: the engine's create request for that pair is this spawn's (character_spawn.cpp).
bool NpcLifecycleNativeSpawnPending(uint32_t leaf,uint32_t parent);
const char* NpcLifecycleNativeSpawnState(uint32_t leaf,uint32_t parent);   // of the host-driven spawn, for the log
void NpcLifecycleNativeResetSpawns();
// This game's own character of a script pair (game/second_alien.h). Body: it stands in the world. There: also one that is on its way (the
// spawn flag is set or a request runs). Both read only.
bool NpcLifecycleNativeOwnPairBody(uint32_t leaf,uint32_t parent);
bool NpcLifecycleNativeOwnPairThere(uint32_t leaf,uint32_t parent);
bool NpcLifecycleNativeOwnPairHosts(uint32_t leaf,uint32_t parent);   // its body is a replica of the host's
std::string NpcLifecycleNativeSpawnJson();
void NpcLifecycleNativeResetReplica();
bool NpcLifecycleNativeQuiescent();
bool NpcLifecycleNativeQuarantined();   // a native reference could not be given back: until NpcLifecycleNativeForget
void NpcLifecycleNativeForget();        // game/partner_leftovers.h: what could not be given back leaks, the rows are free again
void NpcLifecycleNativeTwinQuarantine();   // twin only
// Existing CATHODE ordinary phase only; never dispatches from Present.
using NpcLifecycleAssign=void* (__thiscall*)(void*,const void*);
using NpcLifecycleCallback=void* (__thiscall*)(void*,unsigned*,const unsigned*,unsigned,unsigned,const void*);
void NpcLifecycleNativePhase(uintptr_t base,void* manager,unsigned mode,
    NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback);
// The script of a pair is suspended (its mission does not run): a spawn flag alone makes nothing there (4D840EFB). A requested spawn,
// the host's own or one the host streams, wakes that one character first by the engine's own setters; which bits, Woken says (0: none).
uint32_t NpcLifecycleNativeWoken(uint32_t leaf,uint32_t parent);
bool NpcLifecycleNativeSuspended(uint32_t leaf,uint32_t parent);
// In that phase, once its body is gone: the bits as its script had them. True: done, or nothing to do.
bool NpcLifecycleNativeSleep(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback,uint32_t leaf,uint32_t parent);
// In that phase: the pair's authored despawn through its entity's own pin, as a script fires it; a connected friend is told as of any other.
// nullptr: called. Else why not now (a replica of the host's, in a grab, not complete yet).
const char* NpcLifecycleNativeDespawnOwn(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,
    NpcLifecycleCallback callback,uint32_t leaf,uint32_t parent);
// Delegate from the existing sole530640 and537670 hooks. A denied local event
// must not reach the original; a permitted original is called exactly once.
bool NpcLifecycleNativeAllowEvent(uintptr_t manager,const uint32_t* target,const uint32_t* source,uint32_t type);
bool NpcLifecycleNativeAllowFlags(uintptr_t subject,uintptr_t handle,uintptr_t trigger,uint32_t mask,uint32_t set);
// Existing sole3BFC90 /3CFAA0 wrappers, before original and after original return.
// Tokens contain only journal identities; return never reads the retired body.
uint64_t NpcLifecycleNativeBodyBegin(uintptr_t body,bool destructor,uintptr_t caller);
void NpcLifecycleNativeBodyReturned(uint64_t token,bool destructor);
}
