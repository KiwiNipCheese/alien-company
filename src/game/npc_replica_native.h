#pragma once
#include "game/npc_position_native.h"
#include "net/npc_position_wire.h"
#include <string>
namespace aimp {
// Read-only, same-phase evidence for the moving-facing consumer. Values describe
// the last pre-request-list visit BEFORE our next request refresh, not receipt
// time and not a claim that animation consumed or rendered the desired yaw.
struct NpcReplicaHeadingProbe {
    uint32_t sampledMs=0,thread=0,visits=0;
    bool bindingValid=false,owned=false,requestValid=false,steeringValid=false,actionValid=false;
    uint32_t requestType=0,requestState=0,request34=0,steering8=0,actionType=0;
    float requestYaw=0,steeringYaw=0,steeringRemaining=0,steeringFacing=0;
};
// Actual character-rotation phase readback, separate from request receipt and
// the pre-request-list diagnostic above. Only the native update stores yaw.
struct NpcReplicaMovingHeading {
    uint32_t passes=0,operandVisits=0,applied=0,verified=0,holds=0;
    uint32_t commitVisits=0,committed=0,commitHolds=0;
    uint32_t sampledMs=0,sourceTimeMs=0,sequence=0,actionType=0,requestType=0,steeringMode=0;
    bool selectedValid=false,readbackValid=false,converged=false,rotationEnabled=false;
    float targetYaw=0,delta=0,bodyYaw=0,error=0;
    const char* state="unvisited";
};
// Shared Character ordinary actions, identified by their retail constructors.
// Species admission, active request, native serial and actor lifetime remain
// the caller's responsibility. Scripted/pair/death actions are never included.
inline bool NpcReplicaOrdinaryYawAction(uintptr_t base,uint32_t type,uintptr_t vtable){
    const uintptr_t rva=type==1?0xDBB428:type==55?0xEABE00:type==56?0xEABF80:
        type==57?0xEAC040:type==59?0xEABEC0:0;
    return rva&&vtable==base+rva;
}
// Same native wrapper invocation and next-invocation displacement. These are
// receipts, not a simulation or proof that collision accepted the requested
// velocity. Native dt and QPC wall time deliberately remain separate units.
struct NpcReplicaVelocityProbe {
    uint32_t calls=0,returns=0,rejectedReturns=0,intervals=0;
    uint32_t clockHolds=0,nativeLimitCalls=0;
    uint32_t sampledMs=0,returnedMs=0,thread=0,wallIntervalMs=0;
    uint64_t wallIntervalUs=0,totalWallUs=0;
    double totalNativeSeconds=0,totalEngineSeconds=0,totalPresentationSeconds=0;
    double totalPhysicalTravel=0,totalRequestedStep=0,totalReturnedStep=0;
    float nativeDt=0,previousNativeDt=0,engineDelta=0,previousEngineDelta=0;
    float clockRatio=0,previousClockRatio=0,nativeRate=0,readNativeDt=0;
    uint32_t presentationClockMs=0,presentationElapsedMs=0,previousPresentationElapsedMs=0;
    bool clockNeeded=false,clockValid=false,clockHold=false,nativeLimited=false;
    bool replaced=false,returned=false,continuous=false,eligible=false;
    bool inputValid=false,beforeValid=false,returnedValid=false,deltaValid=false;
    float input[4]{},requested[4]{},beforeVelocity[4]{},returnedVelocity[4]{};
    float sourceRequested[3]{};
    float intervalRequested[4]{},intervalReturnedVelocity[4]{};
    float physicalBefore[3]{},physicalAfter[3]{},physicalDelta[3]{};
};
struct NpcReplicaVelocityToken {
    uint64_t serial=0;uintptr_t wrapper=0,body=0;
    uint32_t id=0,generation=0,receipt=0,slot=18;
};
struct NpcReplicaNativeRow {
    entity_path::Path path;
    uint32_t id=0,generation=0,incarnation=0,sequence=0;
    bool active=false,held=false,applied=false,converged=false,owned=false;
    uint32_t ownedRequests=0,appliedSamples=0;
    bool velocityValid=false;
    uint32_t velocityCalls=0,velocityHolds=0,predictionMs=0;
    uint32_t presentationTimeMs=0,extrapolationMs=0;bool interpolated=false,targetYawValid=false;
    float targetYaw=0;
    // Position convergence above remains separate from native heading readback.
    // A submitted request is not proof of a rendered turn or live convergence.
    bool headingRequested=false,yawReadbackValid=false,headingConverged=false;
    uint32_t headingSubmitted=0;
    float bodyYaw=0,headingError=0;
    NpcReplicaHeadingProbe headingProbe;
    NpcReplicaMovingHeading movingHeading;
    NpcReplicaVelocityProbe velocityProbe;
    float sourceVelocity[3]{},appliedVelocity[3]{};
    const char* state="unbound";
    // Host-driven show/hide (npc_kind::Drive::visibility): the replica's native
    // hidden state, how often the host's was applied (38B140), how often the
    // replica left the hidden-idle action natively, and resets accepted off
    // target (npc_kind::Drive::landingTolerant).
    bool hidden=false;uint32_t visibilityApplied=0,hiddenExits=0,hides=0,nativeHides=0,landedOffTarget=0;
    // Placements that came down nowhere near (no floor there: its zone not streamed in yet), each tried again after the
    // cooldown; and replicas placed anew after OutsideRebaselineMs outside the following envelope.
    uint32_t landingRetries=0,rebaselines=0;
    // The Character's own hidden state (3C0070 enter / 3C0220 leave: gravity and
    // collision off while hidden) and the resets that followed it hidden.
    uint32_t characterHides=0,characterShows=0,hiddenFollowResets=0,action18Aligns=0;bool gravityOff=false;
    // npc_kind::Drive::alignPairedBegin: resets onto the host's paired sample
    // before a replicated begin (the Alien's grab), and begins already in place.
    uint32_t pairedAligns=0,pairedInPlace=0;
    uint32_t submitted=0,corrected=0,correctionVerified=0,stops=0,releases=0,errors=0,abandoned=0;
    float target[3]{},root[3]{},physics[3]{},error=0,rootPhysicsError=0;
};
struct NpcReplicaNativeSnapshot {
    bool available=false,movementAvailable=false,correctionAvailable=false,velocityAvailable=false,headingAvailable=false,movingHeadingAvailable=false;
    const char* state="unavailable";
    uint32_t bound=0,active=0,held=0,activeOwners=0,ownedRequests=0,submitted=0,corrected=0,correctionVerified=0,errors=0;
    // The shared presentation clock (npc_timeline::Clock): confirmed jumps,
    // later re-anchors for drift/route changes, the ms they slewed and any
    // still pending.
    bool timelineReady=false;uint32_t timelineJumps=0,timelineSlews=0,timelineSlewedMs=0,timelineSlewPendingMs=0;
    int32_t timelineOffset=0; // host sample tick minus our tick at the anchor

    NpcReplicaNativeRow rows[18];
};
void NpcReplicaNativeInstall();
bool NpcReplicaNativeAvailable();
std::string NpcReplicaNativeJson();
bool NpcReplicaNativeSubmit(const NpcPositionActor&,const npc_position::State&,uint32_t receivedAt);
// Read the exact motion timeline selected by the native receiver. Presentation
// adapters may query this outside their engine calls; no independent clock.
bool NpcReplicaNativePresentation(const NpcPositionActor&,npc_position::State& selected,uint32_t& presentationMs);
// The shared presentation clock alone (host sample ticks, playback delay
// already subtracted); false until the clock anchored. For host events stamped
// with the same GetTickCount() clock (npc_voice.cpp, npc_native_action.cpp).
bool NpcReplicaNativePresentationClock(uint32_t& hostMs);
// [net] adaptive_delay (net/playback_delay.h); off until the session says so. DelayMs: how late NPCs are shown now.
void NpcReplicaNativeAdaptiveDelay(bool on);
uint32_t NpcReplicaNativeDelayMs();
const char* NpcReplicaNativeDelayCommand(const char* text);   // twin only: twin-npc-delay:<ms>, a fixed delay; 0: by itself again
// Existing before-request-list phase only, after the movement slot committed
// cancellation. Admission does not construct or dispatch a native action.
bool NpcReplicaNativeBeginPairedReady(const NpcPositionActor&);
// The host's latest sample of this replica: how far off the replica stands, and whether the host's body is in a grab. False: no fresh sample.
bool NpcReplicaNativeHostPlace(const NpcPositionActor&,float& apart,bool& paired);
// This thread's last BeginPairedReady refusal ("none" when it was ready).
const char* NpcReplicaNativeBeginPairedRefusal();
// A host hiding kill (player_hiding_kill_native.cpp) may start on this exact
// replica: established, gated, visible, living, not in a pair or another kill.
// While the kill owns the replica (PlayerHidingKillNativeOwns) the drive holds
// and releases its own steering request; OwnsRequest reports that request.
bool NpcReplicaNativeBeginHidingKillReady(const NpcPositionActor&);
bool NpcReplicaNativeOwnsRequest(const NpcPositionActor&);
void NpcReplicaNativeReset();
void NpcReplicaNativeRemove(const entity_path::Path&);
// Retire exact movement requests but retain decision suppression until the
// lifecycle adapter proves the authoritative native despawn has completed.
void NpcReplicaNativeRemoveForLifecycle(const entity_path::Path&);
bool NpcReplicaNativeLifecycleQuiescent(const NpcPositionActor&);
// Call only from the existing before-request-list boundary (RVA288756).
void NpcReplicaNativeSchedulerTick(uintptr_t actor);
// Call after original controller phase RVA4031B0. Never install a second hook.
void NpcReplicaNativePhysicsTick();
void NpcReplicaNativeSetVelocityHook(bool available);
// Conservative ownership lookup before the existing wrapper takes CATHODE.
// A true result still requires full admission inside PrepareVelocity; a false
// result must not become an unfenced NPC interception later in that invocation.
bool NpcReplicaNativeVelocityCandidate(uintptr_t wrapper,uintptr_t caller);
// Existing wrapper785160 hook only, ordinary caller3FFB7C. Return an aligned
// temporary replacement to that original call; preserve Y/W and native collision.
bool NpcReplicaNativePrepareVelocity(uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt,float replacement[4],NpcReplicaVelocityToken* receipt=nullptr);
// Existing sole original wrapper has returned while its CATHODE fence remains
// held. A changed slot/body/generation cannot receive this old receipt.
void NpcReplicaNativeVelocityReturned(const NpcReplicaVelocityToken& receipt);
NpcReplicaNativeSnapshot NpcReplicaNativeRead();
}
