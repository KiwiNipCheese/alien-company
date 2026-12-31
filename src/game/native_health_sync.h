#pragma once
#include "game/npc_position_native.h"
#include "net/npc_position_wire.h"
#include "game/alien_replica_owner.h"
namespace aimp {
// Host absolute outcomes enter only through an admitted, freshly resolved
// authored actor. No packet contains a native pointer or selects a local ID.
struct NativeHealthSyncRow {
    entity_path::Path path{};
    uint64_t authority=0;npc_position::Epoch epoch{};
    uint32_t generation=0,id=0,revision=0,appliedRevision=0;
    uint32_t desired=0,current=0,maximum=0,applications=0,excluded=0;
    bool active=false,pending=false,failed=false,deathRequested=false;
    const char* reason="unbound";
};
struct NativeHealthSyncSnapshot {bool available=false;NativeHealthSyncRow rows[18]{};};
bool NativeHealthSyncInstall(uintptr_t base);
bool NativeHealthSyncSubmit(const NpcPositionActor&,uint64_t authority,const npc_position::Epoch& epoch,
                           uint32_t revision,uint32_t health);
// Explicit species path. Requires the exact registered Alien authority and
// native incarnation; it never widens the authored Android submission policy.
bool NativeAlienHealthSyncSubmit(const AlienReplicaOwnerBinding&,uint32_t revision,uint32_t health);
// Host, native phase, caller holds the CATHODE section: the lethal blow a script is about to deal `actor`, offered to [net]
// spectate first (game/spectate_gate.h Lethal). True: the player is down and its kept health committed, deal nothing.
bool NativeHealthDownInsteadOfDeath(uintptr_t actor);
// Host, the same place: that blow itself, for a victim no script command can name. The engine's own commit, HP 0.
void NativeHealthScriptedDeath(uintptr_t actor);
// Existing RVA288756 pre-request-list boundary, before movement ownership work.
// The kNativeApplicationMs lease bounds differing-value native dispatch/death formation.
// An exact matching phase readback may complete after an engine scheduling gap;
// HP0 additionally requires this lifetime's accepted native death-request proof.
void NativeHealthSyncActorPhase(uintptr_t actor);
void NativeHealthSyncReset();
void NativeHealthSyncResetAndroid();
void NativeHealthSyncRemove(const entity_path::Path&);
NativeHealthSyncSnapshot NativeHealthSyncRead();
// Read-only host commit receipt, retained across exact authored disappearance.
// This never resolves a replacement body or authorizes a native write.
struct NativeAlienHealthSource {bool valid=false,failed=false;uint32_t health=0,maximum=0,capturedAt=0;uint64_t revision=0;};
bool NativeAlienHealthSourceObserve(const NpcPositionActor&);
NativeAlienHealthSource NativeAlienHealthSourceRead(const NpcPositionActor&);
// Used by the verified damage entry hook before reactions/scaling/publication.
bool NativeHealthSyncSuppress(uintptr_t component);
// This thread is about to show `body` a hit the host has already counted: it takes no health from it until 0 is given (native_event_relay.cpp).
void NativeHealthPresentHit(uintptr_t body);
// Synchronous native3AD730 ->286E50 admission only; no general type10 bypass.
bool NativeHealthSyncPermitsDeath(uintptr_t body,uintptr_t request);
struct NativePlayerHealthSnapshot {
    uint64_t authority=0,epoch=0;
    uint32_t generation=0,revision=0,appliedRevision=0,current=0,maximum=0;
    bool remote=false,active=false,pending=false,failed=false,deathRequested=false;
    const char* reason="unbound";
};
struct NativePlayerHealthBootstrapFailure {
    bool recorded=false;
    uint64_t authority=0,hostNonce=0,clientNonce=0;
    uint32_t sequence=0,generation=0,id=0,startedAt=0,boundAt=0,readyAt=0,failedAt=0;
    const char* reason="none";
};
struct NativePlayerHealthBootstrapSnapshot {
    uint64_t authority=0,hostNonce=0,clientNonce=0;
    uint32_t sequence=0,generation=0,id=0,excluded=0;
    uint32_t startedAt=0,boundAt=0,readyAt=0,failedAt=0;
    bool armed=false,bound=false,active=false,transferred=false,failed=false,worldReady=false;
    const char* reason="unarmed";
    // Diagnostic history only. Clear revokes the live lease while retaining
    // its first failure; this record can never arm or authorize anything.
    NativePlayerHealthBootstrapFailure lastFailure;
};
// Client-only provisional local damage ownership. Prime before the committed
// native load; bind only the exact next-generation initialized local body.
// runningWorld: not before a load but in the world that goes on, whose players are linked again (net/local_swap.h).
bool NativePlayerHealthBootstrapBegin(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,
                                     uint32_t sequence,uint32_t expectedGeneration,bool runningWorld=false);
// Native loader/readiness proof starts the fixed 15s admission lease. Binding
// and damage suppression may precede it, bounded by the original 135s load cap.
bool NativePlayerHealthBootstrapWorldReady(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,
                                          uint32_t sequence,uint32_t generation);
bool NativePlayerHealthBootstrapTransfer(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,
                                        uint32_t sequence,uint64_t peerEpoch,uint32_t generation);
NativePlayerHealthBootstrapSnapshot NativePlayerHealthBootstrapRead();
void NativePlayerHealthBootstrapClear();
bool NativePlayerHealthCapture(bool remote,uint32_t& health,uint32_t& maximum);
// The channel may retain an already verified death-retired lifetime for one
// fixed five-second drain. Duplicate begin calls never extend that lease.
// peer/epoch are the existing native remote admission, including on the host.
// Begin also protects exact positive-HP survivors through the existing native
// damage/commit gates before the channel freezes final values; no HP is written.
bool NativePlayerHealthBeginTerminalDrain(uint64_t peer,uint64_t epoch,uint32_t generation);
bool NativePlayerHealthTerminalDrainActive();
// Host-only protocol admission must happen before this local binding. remote
// selects the already admitted peer body, never an actor ID supplied by a peer.
bool NativePlayerHealthSubmit(bool remote,uint64_t authority,uint64_t epoch,
                             uint32_t generation,uint32_t revision,uint32_t health);
NativePlayerHealthSnapshot NativePlayerHealthRead(bool remote);
void NativePlayerHealthClear();
// Host only (player_channel.cpp SendHealth), once before lane 1's first
// outcome: the client's own loaded HP (its Baseline) replaces the copy's
// construction default (the template's full HP) through the same native
// commit host outcomes use, in the copy's own actor phase, with an exact
// readback. Positive, at most the copy's maximum, never on a dead or replaced
// copy. Returns "queued" or why not.
const char* NativePlayerHealthSeedCopy(uint32_t health,uint32_t maximum);
// This machine's own player (no bound copy or session needed): false while there is no verified player body.
bool NativePlayerHealthOwn(uint32_t& health,uint32_t& maximum);
struct NativePlayerHealthSeedSnapshot {
    bool queued=false,applied=false,failed=false;
    uint32_t id=0,generation=0,desired=0,before=0,after=0,queuedAt=0,doneAt=0;
    const char* state="idle";
};
NativePlayerHealthSeedSnapshot NativePlayerHealthSeedRead();
void NativePlayerHealthSeedClear();
// Test only (core/relaunch.cpp kill-player:<local|remote>; the caller checks
// host authority and admitted gameplay). Queues one lethal HP0 through the
// same native commit host outcomes use, run in that exact body's native actor
// phase: the game's own death request follows, and on the host the existing
// terminal health exchange carries the death to the client. remote = this
// host's copy of the client. Returns "queued" or why not.
const char* NativePlayerHealthDebugKill(bool remote);
// The same for one NPC of this process, by its numeric id (twin-npc-kill:<id> on the host).
// health > 0: it lives on with that much (twin-npc-health:<id>:<hp>), so that one ordinary shot or blow kills it.
const char* NativeHealthDebugKillNpc(uint32_t id,uint32_t health=0);
struct NativePlayerDebugKillSnapshot {
    bool queued=false,remote=false;
    uint32_t id=0,generation=0,queuedAt=0,doneAt=0,desired=0;
    const char* state="idle";
};
NativePlayerDebugKillSnapshot NativePlayerDebugKillRead();
// Twin testbed only ([twin] start_health, twin.cpp StartHealthReady): this
// process's own living player takes `health` (1..its maximum) through the same
// queued native commit, in its own actor phase. No copy is needed (it runs
// during the load barrier). Returns "queued" or why not; read it back with
// NativePlayerDebugKillRead (desired > 0).
// remote (host): the friend's copy, whose health is the host's word.
const char* NativePlayerHealthDebugSet(uint32_t health,bool remote=false);
}
