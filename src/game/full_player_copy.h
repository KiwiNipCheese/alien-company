#pragma once
#include <string>
#include <cstdint>
#include <cstring>
#include "game/struggle_target.h"
#include "game/full_player_input.h"
#include "game/full_player_equipment.h"
#include "net/joinable_policy.h"

namespace aimp {
// The event recipient is the attacker's action; the native producer runs for
// the victim. Retain BOTH current actions so a replacement victim action cannot
// consume input captured for an earlier grab with the same recipient/key.
struct FullPlayerPairedInputTarget : StruggleTarget {
    uintptr_t victimAction=0;
    uint8_t victimSerial=0,attackerSerial=0;
    bool SameLifetime(const FullPlayerPairedInputTarget& b) const {
        return victimAction==b.victimAction&&victimSerial==b.victimSerial&&
            attackerSerial==b.attackerSerial&&StruggleTarget::SameLifetime(b);
    }
};
template<class Read> bool BindFullPlayerPairedInput(uintptr_t base,uintptr_t body,
        uint32_t id,Read read,FullPlayerPairedInputTarget& target){
    target.victimAction=0;
    if(!body||!id||!target.action||!target.attacker)return false;
    bool ok=true;
    auto word=[&](uintptr_t at){uint32_t value=0;if(!read(at,&value))ok=false;return value;};
    const auto victim=word(body+0x36C);
    if(!victim)return false;
    // Native constructors2596D0/259C50 increment action+19. Body+36C storage
    // is reused, so pointers alone do not identify an action incarnation.
    // This byte is additional evidence within the 250ms lease, not a globally
    // unique identity: it wraps after 256 constructions.
    const auto victimSerial=(word(victim+0x18)>>8)&0xFF;
    const auto attackerSerial=(word(target.action+0x18)>>8)&0xFF;
    const auto attackerA=word(target.attacker+0x54),attackerB=word(target.attacker+0x58);
    // EAE278 owns this victim and its B8 action is refreshed from the current
    // attacker's virtual70 by native25F4D0. Native2DC830 rejects flag8 bit1.
    if(word(body+0x50)!=id||word(victim)!=base+0xEAE278||word(victim+4)!=body||
       (word(victim+8)&2)||word(victim+0xB8)!=target.action||
       word(victim+0xD0)!=target.attacker||word(victim+0xD4)!=target.attackerId||
       !attackerA||!attackerB||word(victim+0xA8)!=attackerA||word(victim+0xAC)!=attackerB||
       word(target.attacker+0x36C)!=target.action||word(target.action+0x44)!=body||
       word(target.action+0x48)!=id||word(body+0x36C)!=victim||
       ((word(victim+0x18)>>8)&0xFF)!=victimSerial||
       ((word(target.action+0x18)>>8)&0xFF)!=attackerSerial||!ok)return false;
    target.victimAction=victim;
    target.victimSerial=static_cast<uint8_t>(victimSerial);
    target.attackerSerial=static_cast<uint8_t>(attackerSerial);return true;
}
inline bool FullPlayerMeleePair(uintptr_t callerRva,uintptr_t container,uintptr_t target,
                               uintptr_t player,uintptr_t playerService,
                               uintptr_t clone,uintptr_t cloneService,bool lifetimeValid){
    return lifetimeValid && callerRva==0x27B881 && player && clone && player!=clone &&
        playerService && cloneService && playerService!=cloneService &&
        ((container==playerService+0x84 && target==clone) ||
         (container==cloneService+0x84 && target==player));
}
// Copy the COMPLETE native creation recipe. Identity/handle are new; behavior,
// profile, player flag and all unknown fields stay exactly as captured.
inline bool PrepareFullPlayerCopy(const uint8_t (&source)[0xF0],
                                  uint8_t (&output)[0xF0], uint32_t id) {
    uint32_t originalId=0;std::memcpy(&originalId,source,4);
    if(!id || id==originalId || source[0x4C]!=1 ||
       std::memcmp(source+0xA4,"THE_PLAYER\0",11))return false;
    std::memcpy(output,source,sizeof(output));
    std::memcpy(output,&id,4);
    std::memset(output+0x0C,0,4);output[0x10]=0;
    uint32_t pair=0xA1A00000u|(id&0xFFFFu),oldPair=0;
    std::memcpy(&oldPair,source+0x2C,4);
    if(pair==oldPair)pair^=0x10000u;
    std::memcpy(output+0x2C,&pair,4);
    return true;
}
inline bool FullPlayerSpawnTransformValid(const float* root,float yaw) {
    if(!root||!std::isfinite(yaw)||std::abs(yaw)>=1000.f)return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(root[i])||std::abs(root[i])>100000.f)return false;
    return true;
}
// Native request data only: position float3 at50, padding5C, yaw60. Construct
// directly at the admitted actor baseline rather than the manual camera offset.
inline bool PrepareFullPlayerCopyAt(const uint8_t (&source)[0xF0],
                                   uint8_t (&output)[0xF0],uint32_t id,
                                   const float* root,float yaw) {
    if(!FullPlayerSpawnTransformValid(root,yaw)||!PrepareFullPlayerCopy(source,output,id))return false;
    std::memcpy(output+0x50,root,12);std::memset(output+0x5C,0,4);
    std::memcpy(output+0x60,&yaw,4);return true;
}

// Full native factory shared by local experiments and the admitted receiver.
// Each new attempt requires completed native context retirement after the
// previous body. Failure/generation replacement keeps reuse closed.
bool FullPlayerCopyArm(uint32_t id,const uint32_t pair[2],uint32_t generation,uintptr_t player);
bool FullPlayerCopyInstall();
// Called by FullPlayerCopyInstall: activates the gates CopyArm needs in one
// hook freeze, ahead of the admission frame (full_player_copy.cpp).
bool FullPlayerCopyPreinstallArmGates();
void FullPlayerCopyFactoryEnter(const void* descriptor);
void FullPlayerCopyFactoryExit(uintptr_t body);
void FullPlayerCopyPoll();
bool FullPlayerCopyCompleteRetirement();
// The copy is dead and its native death phase (full_player_death_retirement.h)
// has not completed and stabilized yet (at most 60 s; it took 28 s live): nothing it pins (identity,
// hiding graphs, equipment) may be cleared before.
// What keeps a copy whose partner left from being removed ("" when nothing does).
const char* FullPlayerCopyRetireBlocker();
// A level change does not wait 30 s (joinable::kLetGoMs) for a feature that is not done with the retiring copy: its body goes now. A grab
// is still waited for (the engine has the body in its hands); the change then goes on without this copy (net/drain_policy.h).
void FullPlayerCopyLetGo();
void FullPlayerCopyTwinStays();   // twin only: this copy's body is never removed in this world
// The next retirement leaves the NPC channel and its replicas alone: only the copy goes (net/local_swap.h).
void FullPlayerCopyNpcsStay(bool on);
// What is left of the last copy (net/joinable_policy.h Rest). Lost: it can never be retired in the ordinary way, because its world was
// replaced or its receipt failed. That used to keep every partner out of the process ("until it is started again"); now it is abandoned:
// FullPlayerCopyStartOver leaves everything of it allocated and untouched and gives the next copy contexts, catalog and bookkeeping of
// its own, as in a process that never had one. Never while its body is still in the engine's registry of this world. Returns "" when
// done, else the name of what refuses now (ask again).
FullPlayerCopyRest FullPlayerCopyRestRead();
bool FullPlayerCopyLost();
bool FullPlayerCopyAllowed(uint32_t generation);   // the next copy could be built now (walks the carried catalog: not every frame)
bool FullPlayerCopyNone();                         // there is no copy and nothing of the last one stands in the way
const char* FullPlayerCopyStartOver(const char* why);
const char* FullPlayerCopyRestName();   // the last answer, for the status
unsigned FullPlayerCopyStartOvers();
bool FullPlayerCopyDeathSettling();
const char* FullPlayerCopyLoopback(bool enable);
void FullPlayerCopyPairedInput(uintptr_t actor,uintptr_t callerRva);
void FullPlayerCopyPairedInputEnd(uintptr_t actor);
bool FullPlayerCopyOwnsBody(uintptr_t actor);
// actor is this process's own player (the one the copy was armed beside), in the current generation.
bool FullPlayerCopyIsLocalPlayer(uintptr_t actor);
struct FullPlayerNativeContext;
// Stable native DEAD phase only, after the observed native behavior exit.
// Returns the exact revoked lease whose private input readback was neutral.
uint32_t FullPlayerCopyNeutralizeExitedDeadInput(const FullPlayerNativeContext&,uintptr_t service,uint64_t exitSerial);
// [net] death_rejoin: the same, after stable native DEAD with the copy's input
// service unvisited since `inputEntry` (full_player_death_retirement.h Quiet).
uint32_t FullPlayerCopyNeutralizeQuietDeadInput(const FullPlayerNativeContext&,uintptr_t service,uint64_t inputEntry,const char** reason=nullptr);
// Read-only exact private logical input, available only while a native sample
// still has its original admitted lease. Zero means the caller must use neutral.
uintptr_t FullPlayerCopyPrivateInput(uintptr_t body);
bool FullPlayerCopyPresentedInput(uintptr_t body,full_player_input::Frame& out);
bool FullPlayerRemoteAimFailure(const FullPlayerAimIdentity&);
void FullPlayerRemoteSetGameplayReady(bool ready);
void FullPlayerBootstrapInputBegin(uint32_t generation);
void FullPlayerBootstrapInputEnd(uint32_t generation);
void FullPlayerBootstrapInputClear();
bool FullPlayerBootstrapInputHeld(uintptr_t body);

// Pointer-free state. Input sequence is the sender's sequence; native ingress
// remaps generation, lease and capturedMs to the admitted local lifetime/clock.
struct FullPlayerRemoteState {
    full_player_input::Frame input{};
    float root[3]{};
    bool rootValid=false;
    uint32_t transitionRevision=0;
    uint32_t equipmentRevision=0;
    FullPlayerEquipmentState equipment{}; // Source journal only; explicit wire codec.
};
struct FullPlayerInputTransition {uint32_t revision=0;FullPlayerRemoteState state{};};
// Every ordinary action-byte change/native bit0 sample is preserved before
// native consumption. Slot15 belongs to the separate paired-action incarnation
// channel. A stalled reader gets an explicit overflow, never an OR of samples.
template<unsigned Capacity=64> struct FullPlayerTransitionJournal {
    FullPlayerInputTransition rows[Capacity]{};FullPlayerRemoteState previous{};
    unsigned head=0,count=0;uint32_t revision=0,generation=0;
    bool enabled=false,havePrevious=false,overflow=false;
    void Begin(uint32_t gen){*this={};generation=gen;enabled=gen!=0;}
    void Capture(FullPlayerRemoteState& state){
        state.transitionRevision=revision;
        if(!enabled)return;
        if(state.input.generation!=generation){overflow=true;return;}
        bool pulse=false,actionsChanged=false;
        for(unsigned i=0;i<41;++i)if(i!=15){pulse|=(state.input.actions[i]&1)!=0;actionsChanged|=previous.input.actions[i]!=state.input.actions[i];}
        const bool changed=!havePrevious||previous.equipmentRevision!=state.equipmentRevision||previous.input.enabled!=state.input.enabled||
            actionsChanged;
        previous=state;havePrevious=true;
        if(!changed&&!pulse)return;
        if(revision==UINT32_MAX){overflow=true;return;}
        // The reader stands still. The newest row takes what holds now: presses are lost, the order and what is held at the end are not.
        if(count==Capacity){overflow=true;auto& last=rows[(head+count-1)%Capacity];state.transitionRevision=last.revision;last.state=state;return;}
        state.transitionRevision=++revision;
        rows[(head+count)%Capacity]={revision,state};++count;
    }
    bool Pop(FullPlayerInputTransition& out){if(!count)return false;out=rows[head];head=(head+1)%Capacity;--count;return true;}
};
// Captured only in the original controller callback. Present/cleanup never
// rereads retired body/controller pointers to reconstruct a failure.
struct FullPlayerRemotePhaseSnapshot {
    uint32_t atMs=0,lease=0,inputThread=0,physicsThread=0;
    uint32_t neutralSerial=0,neutralObserved=0,neutralLease=0,pendingAt=0;
    // Exact completed-neutral receipt selected under the correction drain.
    // Retained through verification; inputThread above is only the last entrant.
    uint32_t neutralReturnedMs=0,neutralThread=0,neutralReceiptSerial=0,neutralReceiptLease=0;
    uintptr_t neutralBody=0,neutralService=0,neutralLink=0;
    bool inputDrainAcquired=false,inputResetOverlap=false;
    uintptr_t moduleBase=0,body=0,link=0,service=0,entry=0,wrapper=0,physical=0;
    uintptr_t pinnedLink=0,pinnedService=0,pinnedEntry=0,pinnedWrapper=0,pinnedPhysical=0;
    uint32_t shapeMask=0,pinnedShapeMask=0,shapeChangedMask=0,shapeVtableChangedMask=0;
    uint32_t shapes[14]{},shapeVtables[14]{},pinnedShapes[14]{},pinnedShapeVtables[14]{};
    bool controllerRead=false,pinned=false,neutralPending=false,fresh=false;
};
struct FullPlayerRemoteSnapshot {
    uint32_t usesEnded=0;        // item uses of the copy that did not end by themselves
    uint32_t hands=0;            // copy_hands::Act: what the copy does with its hands, on its feet
    uint32_t sceneSteps=0;       // steps it followed its owner through a scene whose animation it cannot play here
    uint64_t peerId=0,epoch=0;
    uint32_t generation=0,actorId=0,received=0,applied=0,neutral=0;
    bool placed=false;            // baseline, but for the freshness of the owner's samples: the copy stands where it belongs
    bool peek=false;              // its owner leans (body+293)
    uint32_t stanceCorrections=0;      // crouched or stood up because its owner is, without a press
    uint32_t steered=0;               // samples whose stick was turned towards the owner's path (Steer)
    uint64_t ownerHeld=0,copyHeld=0;   // action slots that are not released (bit = slot)
    float ownerSpeed=0,copySpeed=0,ownerStick=0,copyStick=0;bool copySprints=false;
    uint32_t heldAgain=0;              // buttons the copy took up again after a correction let go of them (HoldsAgain)
    uint32_t stallHeld=0;         // updates on held buttons alone, the owner's samples being late (full_player_input::kStallHoldMs)
    uint32_t corrections=0,verified=0,physicsThread=0;
    float offPath=0,behind=0;     // of its owner's way (full_player_remote::Trail)
    uint32_t walkIns=0,why[7]{};  // last stretches walked after its owner stopped; corrections by full_player_remote::Why
    uint32_t transitionReceived=0,transitionApplied=0,transitionExpired=0,transitionQueued=0;
    // Diagnostics: the queued head transition held back by its equipment dependency.
    uint32_t transitionHeadRevision=0,transitionHeadEquipment=0,transitionEquipmentWaits=0;
    uint32_t transitionPaced=0;   // updates an edge waited for its owner's spacing (full_player_remote_policy.h EdgePacer)
    uint32_t transitionRetired=0,transitionRetiredSamples=0;
    bool pairedHeld=false,scriptedHeld=false;
    uint32_t heldMs=0,holdsEnded=0;const char* heldBy="nobody";const char* holdEnded="";   // copy_held.h
    uint32_t scriptedHold=0;
    bool transitionOverflow=false;
    bool active=false,bound=false,baseline=false,constructionAttempted=false;
    bool restartRequired=false,sourceReady=false,rootValid=false,physicsValid=false;
    bool inputRevoked=false,nativeDestroyDispatched=false;
    bool localDied=false; // player_death_restart_required came from this process's own player (health 0)
    bool cleanupDeferredForPaired=false,cleanupDeferredForNpc=false;
    bool cleanupDeferredForEquipment=false;
    bool cleanupDeferredForWorld=false;
    float root[3]{},physical[3]{},target[3]{},error=0;
    // Native relocations (lift ride, scripted teleport) of the owner or of this
    // copy: one correction outside the ordinary envelope each
    // (full_player_remote::RelocationLease).
    uint32_t controllersReplaced=0;          // the engine gave the body another controller, or froze it; it goes on with it
    uint32_t motionsRestored=0;              // ... of those: the same one, frozen because the body had left the physics world
    uint32_t relocationsGranted=0,relocationsApplied=0,relocationsVerified=0,relocationsRecovered=0,relocationsExpired=0;
    const char* relocationCause="none";
    float relocationJump=0;
    // LocalUnchanged() field that differed when the copy's ownership check
    // failed (diagnostic for native_actor_replaced_restart_required).
    const char* localChange="";
    char reason[96]{};
    FullPlayerRemotePhaseSnapshot phase{},firstFailurePhase{};
    uint32_t firstFailureAt=0;
    char firstFailureReason[96]{};
};
// Begin/clear/poll are Present/session-thread operations. Receipt only copies
// admitted data; it never calls a native service. Exactly one peer per process.
bool FullPlayerRemoteBegin(uint64_t peerId,uint64_t epoch,uint32_t localGeneration);
// receivedMs: the sample's mapped local capture time. leaseMs: how long it may
// drive the copy, the channel's frame-derived movement lease (>= 250 ms).
bool FullPlayerRemoteReceive(uint64_t peerId,uint64_t epoch,uint32_t localGeneration,
                            const FullPlayerRemoteState& state,uint32_t receivedMs,
                            uint32_t leaseMs=full_player_input::kMovementLeaseMs);
// Movement lease of the input currently driving the copy (remote sample or
// local loopback), for consumers that recheck a presented frame's age.
uint32_t FullPlayerCopyInputLeaseMs();
// The last input frame the copy's native update consumed under the current lease, up to the ordered-event window ago,
// also while its input is neutral (an edge waiting for its equipment revision, a late sample, a root correction).
// Only for the delayed native outcome of an edge already applied: a throw leaves the hand up to a second after its
// press. Never for new input. ageMs: since that frame was consumed.
bool FullPlayerCopyConsumedInput(uintptr_t body,full_player_input::Frame& out,uint32_t* ageMs=nullptr);
void FullPlayerRemoteClear();
// Terminal outcomes retain the native identity, but revoke all ordinary input
// immediately. This does not clear health queues or request body destruction.
bool FullPlayerRemoteNeutralizeTerminal(uint64_t peerId,uint64_t epoch,uint32_t generation);
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot();
// The partner's newest replicated flashlight level and aim for this exact copy
// body (full_player_torch.cpp). False while no admitted remote stream binds it;
// fresh reports whether that sample is still inside its movement lease.
bool FullPlayerRemoteTorchSample(uintptr_t body,uint8_t& torch,FullPlayerAimState& aim,bool& fresh);
// How its owner stands there now, for the sight points of this exact copy (copy_sight.h): its eye, its root, the age of both.
namespace copy_sight {struct Owner;}
bool FullPlayerRemoteSightSample(uintptr_t body,copy_sight::Owner& out);
// The partner's newest replicated scripted protection (full_player_protection.h bits) for
// this exact copy body; false while no admitted remote stream binds it.
bool FullPlayerRemoteProtectionSample(uintptr_t body,uint8_t& protection,bool& fresh);
// The newest replicated "hidden on its own screen" (full_player_input.h Frame::hidden, copy_hidden.h); same conditions.
bool FullPlayerRemoteHiddenSample(uintptr_t body,uint8_t& hidden,uint8_t& spot,bool& fresh);
// The own sample goes on from inside a hiding place, neutral, with that bit: the hiding channel has not told the partner of it.
void FullPlayerSourceHiddenBit(bool untold);
// The partner's newest admitted input frame for this exact copy body (traversal cue).
bool FullPlayerRemoteLatestFrame(uintptr_t body,full_player_input::Frame& out,bool& fresh);
// Whether the own player's movement is being taken for the partner, and if not, why.
std::string FullPlayerSourceCaptureJson();
// The session admitted gameplay and the remote copy is bound, baselined and verified.
bool FullPlayerRemoteGameplayAdmitted();
// Frame pass, source side, while the local player plays an authored traversal:
// re-publish the last capture if it is older than staleMs (full_player_copy.cpp).
bool FullPlayerSourceTraversalRefresh(uint32_t now,uint32_t staleMs);
// Frame pass, source side, while a scripted scene protects the local player and its action
// service stands still (no native capture for stallMs): re-publish the last capture with the
// body's protection, root and torch if it is older than staleMs (full_player_protection.cpp).
bool FullPlayerSourceProtectedRefresh(uint32_t now,uint32_t stallMs,uint32_t staleMs);
uint32_t FullPlayerSourceProtectedRefreshes();
// Source side, while the local player hides in a cupboard (no input update runs there):
// publish a neutral sample at its root if the last is staleMs old, built from the body
// when nothing was captured yet (a peer joining while we hide). full_player_copy.cpp.
// Player channel, every tick: a peer is being admitted (bound, gameplay not open yet).
void FullPlayerSourceHiddenAdmission(bool admitting);
// This game's own player walks to a point by its own stick, its player's input held meanwhile (at most `ms`; nullptr: no more).
void FullPlayerStepAside(const float point[3],uint32_t ms);
bool FullPlayerStepsAside();
bool FullPlayerSourceHiddenRefresh(uint32_t now,uint32_t staleMs);
// Frame trigger pass (door_trace.cpp): the hidden refresh plus the equipment journal.
void FullPlayerSourceHiddenPhase(uintptr_t module,void* manager,unsigned mode);
// maxAgeMs: oldest capture to return (the sender passes its frame-derived bound).
bool FullPlayerCaptureLocalState(FullPlayerRemoteState& out,uint32_t now,
                                 uint32_t maxAgeMs=full_player_input::kMovementLeaseMs);
void FullPlayerCaptureTransitions(bool enable);
unsigned FullPlayerDrainTransitions(FullPlayerInputTransition* out,unsigned capacity,bool& overflow);
bool FullPlayerRemoteTransition(uint64_t peerId,uint64_t epoch,uint32_t localGeneration,
                               const FullPlayerInputTransition& transition,uint32_t receivedMs);
// Paired native ownership supersedes ordinary input. Retirement has a separate
// acknowledgment/outcome; it is never reported as native input application.
void FullPlayerRemotePairedHold(bool active);
// The copy is still in a grab on this machine, but its owner is free (or no grab lasts that long): whoever has the pair ends it (copy_held.h).
bool FullPlayerRemoteGrabOver();
// While the copy is in a grab here: for how long its owner has been playing on by itself (0: not at all).
uint32_t FullPlayerRemoteOwnerPlaysMs();
// Exact native authored animation ownership, independent of NPC paired input.
// The caller retains the token through native cancellation/readback; releasing
// it requires the same peer/epoch/generation/token and starts a fresh baseline.
bool FullPlayerRemoteScriptedHold(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t token,bool active);
// Lets the copy go whatever state its link is in (token 0: any hold). Never ends the copy.
void FullPlayerRemoteScriptedForget(uint32_t token);
void FullPlayerRemoteTwinHeld(uint32_t ms);   // twin only: held by an animation while its owner is free
void FullPlayerRemoteTwinFall(bool oneController);    // twin only: the copy falls out of the world; oneController: a new controller is fatal, as before
void FullPlayerRemoteTwinDestroy();                   // twin only: its body is destroyed behind this mod's back
void FullPlayerRemoteTwinGrab(bool on,bool stuck);   // twin only: a grab hold whose end is lost; stuck: nothing here ends it either
void FullPlayerRemoteScriptedFailure();
uint32_t FullPlayerSourceTransitionRevision();
// releasedHold is only for an exact, bounded wire hold token already issued by
// this receiver; it retires a crossed cleanup packet without applying input.
bool FullPlayerRemoteRetireTransition(uint64_t peerId,uint64_t epoch,uint32_t generation,uint32_t revision,bool releasedHold=false);
// Existing RVA4031B0 controller-phase hook invokes this after native physics.
void FullPlayerRemotePhysicsTick();
uint32_t FullPlayerRemotePhysicsSteps();   // how often that ran (move_trace.cpp)
}
