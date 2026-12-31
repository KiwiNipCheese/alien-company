#pragma once
#include "game/alien_replica_owner.h"
#include "game/npc_replica_native.h"
#include "game/alien_motion_handoff.h"
#include "net/alien_traversal_wire.h"
#include "net/alien_drive.h"
#include "net/alien_relocation.h"
#include "net/alien_activity.h"
#include <string>
namespace aimp {
// Original authored factory receipt. This is a creation baseline, never a
// corrective reset or permission to refresh the source sample's lease.
struct AlienReplicaBirth {
    npc_position::State source;
    alien_activity::Sample activity;
    alien_drive::Sample drive;
    uint32_t sourceMode=0,receivedAt=0,factoryAt=0,factoryId=0,factoryGeneration=0;
    uintptr_t factoryBody=0;
    float factoryRoot[3]{},factoryPhysics[3]{};
};
struct AlienReplicaDrivePhase {
    uint32_t visits=0,claims=0,busy=0,sampledMs=0,thread=0;
    uint32_t mode=0,actionType=0,actionVtableRva=0,sourceMode=0,sourceAgeMs=0;
    bool read=false,ordinary=false,reset=false,alternate=false,contact=false,eligible=false,neutral=false;
    float engineDelta=0;
    uint32_t requestType=0,requestState=0;
    bool requestOwned=false;
    const char* reason="no_native_drive_phase";
    const char* ownerState="unclaimed";
};
// One immutable completed controller/physical observation. Scheduler targets
// and later packets cannot rewrite the position against which it is measured.
struct AlienReplicaApplication {
    bool valid=false,baseline=false;
    uint64_t token=0;
    uint32_t inputAt=0,returnedAt=0,readbackAt=0,receivedAt=0;
    uint32_t sourceActionRevision=0,nativeActionRevision=0,sourceMode=0;
    uint8_t sourceActionType=0,sourceHiddenFlags=0;
    npc_position::State source;
    float root[3]{},physics[3]{},bodyYaw=0;
    bool yawReadbackValid=false;
};
struct AlienReplicaDriveReservation {
    bool selected=false;
    uint32_t selections=0,atMs=0,sourceMs=0,queuedAt=0,firstAttemptedAt=0;
    double remainingMetres=0;
    float inputY=0,planarBefore[2]{},planarAfter[2]{};
};
// Read-only native support/solver operands pinned at the existing final setter
// invocation. Returned is set only after that exact original setter returns.
// This is not command credit, physical travel or permission to change support.
struct AlienReplicaSolverReceipt {
    bool valid=false,returned=false,filtered=false;
    uint8_t stateFlags15=0,stateFlags16=0;
    uint64_t token=0;
    uint32_t at=0,returnedAt=0,thread=0,id=0,generation=0,body=0,entry=0,packet=0;
    uint32_t context=0,registry=0,state=0,stateObject=0,vtableRva=0,updateRva=0,supportKind=0;
    float dt=0,input[3]{},output[3]{},up[3]{},normal[3]{},surfaceVelocity[3]{},gravity[3]{};
    float maxSpeed=0,maxAcceleration=0,filterGain=0;
};
struct AlienReplicaNativeSnapshot {
    bool available=false,movementAvailable=false,correctionAvailable=false,velocityAvailable=false,headingAvailable=false;
    bool busy=false,bound=false,baseline=false,failed=false,traversalAvailable=false,traversalOwned=false;
    alien_traversal::Event traversalApplied;
    alien_relocation::Event relocationApplied;
    uint32_t appliedSequence=0;
    AlienReplicaOwnerBinding binding;
    NpcReplicaNativeRow row;
    AlienMotionHandoff handoff;
    bool driveAvailable=false,driveValid=false,driveGravity=false;
    bool birthPending=false,birthVerified=false,birthControllerReturned=false;
    bool birthAlignmentRequired=false,birthAlignmentIssued=false,birthAlignmentReturned=false,birthAlignmentVerified=false;
    uint32_t birthAlignmentAt=0,birthAlignmentTicks=0;
    uint32_t birthSourceMs=0,birthFactoryAt=0,birthSequence=0,birthAction=0,birthActionRevision=0;
    uint32_t driveReturned=0,driveLimited=0,driveDebtIntervals=0;
    double driveDebtMetres=0,driveCreditedMetres=0,driveAcceptedMetres=0;
    uint32_t driveCalls=0,driveApplied=0,driveHolds=0,driveNeutral=0,driveSequence=0,driveSegment=0,driveSourceMs=0;
    float driveMetres=0,driveInputY=0,driveNativeResultY=0,driveNativeDt=0;
    AlienReplicaDrivePhase drivePhase;
    AlienReplicaApplication application;
    AlienReplicaDriveReservation driveReservation;
    AlienReplicaSolverReceipt solver,sourceSolver;
    alien_activity::Sample activity;
    alien_activity::Sample nativeActivity;
    bool activityReadbackValid=false;
    bool activityValid=false,hidden77Owned=false,activityTransition=false,scriptedOwned=false;
    bool nativeIncarnationValid=false,nativeTargetMatches=false,typedRequestOwned=false;
    uint32_t sourceMode=0,nativeMode=0;
    uint32_t activityEnterCalls=0,activityExitCalls=0,activityVerified=0;
    const char* state="unavailable";
};
void AlienReplicaNativeInstall();
bool AlienReplicaNativeAvailable();
bool AlienReplicaNativeSubmitBirth(const AlienReplicaOwnerBinding&,const AlienReplicaBirth&);
bool AlienReplicaNativeSubmit(const AlienReplicaOwnerBinding&,const npc_position::State&,uint32_t receivedAt,uint32_t sourceMode=0,uint32_t driveSequence=0,uint32_t driveSegment=0);
// A pending activity receipt must match the immediately submitted motion's
// original source timestamp. It cannot independently create movement authority.
bool AlienReplicaNativeSubmitActivity(const AlienReplicaOwnerBinding&,const alien_activity::Sample&,uint32_t receivedAt);
bool AlienReplicaNativeSubmitDrive(const AlienReplicaOwnerBinding&,const alien_drive::Sample&,uint32_t receivedAt);
bool AlienReplicaNativeSubmitRelocation(const AlienReplicaOwnerBinding&,const alien_relocation::Event&,uint32_t receivedAt);
void AlienReplicaNativeObserveSource(const NpcPositionActor*);
void AlienReplicaNativeSourceRelocated(const NpcPositionActor&);
bool AlienReplicaNativeCaptureDrive(const NpcPositionActor&,alien_drive::Sample&,bool* failed=nullptr);
// Call while the same CATHODE scope observes source root/activity. Requires the
// exact742850 start -> successful7411B0 world completion -> post4031B0 root
// checkpoint for this cursor. A newer command, reset or changed root refuses
// the association. This proves completed native phase, not unobstructed travel.
bool AlienReplicaNativeCaptureDriveAtRoot(const NpcPositionActor&,alien_drive::Sample&,bool* failed=nullptr);
// Existing sole785160 wrapper only. Candidate precedes CATHODE acquisition;
// begin/original/returned remain inside it. Tokens are exact one-use native
// outer3FEFE0 phases, never source timestamps or authority leases.
bool AlienReplicaNativeSourceVelocityCandidate(uintptr_t wrapper,uintptr_t caller);
uint64_t AlienReplicaNativeSourceVelocityBegin(uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt);
void AlienReplicaNativeSourceVelocityReturned(uint64_t token);
bool AlienReplicaNativeSubmitTraversal(const AlienReplicaOwnerBinding&,const alien_traversal::Event&,uint32_t receivedAt);
bool AlienReplicaNativeSubmitTraversalHeartbeat(const AlienReplicaOwnerBinding&,const alien_traversal::Event&,uint32_t receivedAt);
bool AlienReplicaNativePresentation(const NpcPositionActor&,npc_position::State&,uint32_t& presentationMs);
bool AlienReplicaNativeBeginPairedReady(const NpcPositionActor&);
// Baseline proof before a hiding-kill owner is published. An old ordinary
// steering request may still need to drain before the native command starts.
bool AlienReplicaNativeBeginHidingKillReady(const NpcPositionActor&);
void AlienReplicaNativeReset();
bool AlienReplicaNativeBusy();
void AlienReplicaNativeForget();   // partner_leftovers.cpp: the records of an Alien replica that does not end by itself
AlienReplicaNativeSnapshot AlienReplicaNativeRead();
std::string AlienReplicaNativeJson();
// Existing native dispatcher hooks only; no independent worker or extra phase.
void AlienReplicaNativeSchedulerTick(uintptr_t actor);
void AlienReplicaNativePhysicsTick();
void AlienReplicaNativeSetVelocityHook(bool available);
bool AlienReplicaNativeVelocityCandidate(uintptr_t wrapper,uintptr_t caller);
bool AlienReplicaNativePrepareVelocity(uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt,float replacement[4]);
// Sole785160 wrapper: one exact controller invocation, original once, then
// native velocity readback. The source stack pointer is never dereferenced
// after that invocation, and only a returned receipt retires commanded debt.
uint64_t AlienReplicaNativeVelocityBegin(uintptr_t wrapper,uintptr_t caller,const float* sourceVelocity,const float* sentVelocity,float dt);
void AlienReplicaNativeVelocityReturned(uint64_t token);
// Sole Character yaw hook brackets its original call and delegates the native
// stack-local operand. The returned token owns only this thread's invocation.
uintptr_t AlienReplicaNativeYawBegin(uintptr_t actor);
void AlienReplicaNativeYawOperand(uintptr_t actor,float* delta);
bool AlienReplicaNativeYawCommit(uintptr_t root,uintptr_t caller,float& yaw);
void AlienReplicaNativeYawEnd(uintptr_t token);
void AlienReplicaNativeSetYawHook(bool available);
}
