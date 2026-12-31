#pragma once
#include "game/alien_replica_owner.h"
#include "game/authored_alien.h"
#include "net/alien_activity.h"
#include "net/alien_drive.h"
namespace aimp {
struct AlienLifecycleCapture {
    bool logical=false,present=false,pending=false;
    uint32_t generation=0,entity=0,allocation=0,lifecycle=0,flags=0,request=0,tag=0;
    uint32_t sourceMode=0,sampledMs=0;
    alien_activity::Sample activity;
    alien_drive::Sample drive;
    bool driveAvailable=false,driveFailed=false;
    NpcPositionActor actor;
};
struct AlienLifecycleNativeSnapshot {
    bool available=false,primed=false,admitted=false,pending=false,present=false,registered=false,failed=false,cleaning=false,bootstrap=false;
    uint64_t authority=0,self=0,revision=0,appliedRevision=0;
    npc_position::Epoch epoch;
    uint32_t generation=0,incarnation=0,entity=0,allocation=0,body=0,id=0,tag=0,spawnCalls=0,despawnCalls=0;
    bool actionJournalFailed=false;
    uint32_t actionConstructedRevision=0,actionCaptureRejected=0,actionCaptureType=0;
    const char* actionCaptureReason="not_enrolled";
    bool birthQueued=false,birthClaimed=false,birthReturned=false,birthSubmitted=false,birthFailed=false;
    bool creationReturned=false,creationPhysicalReady=false;
    uint32_t creationBody=0,creationId=0,creationGraph=0;
    uint32_t birthSequence=0,birthSourceMs=0,birthReceivedAt=0,birthFactoryAt=0,birthBody=0,birthId=0;
    float birthRoot[3]{},birthPhysics[3]{};
    const char* birthReason="not_requested";
    const char* reason="idle";
};
// Prime before native checkpoint commit. Client owns authored lifecycle;
// host temporarily owns only decisions/requests until coordinated admission.
bool AlienLifecycleNativePrime(uint64_t authority,uint64_t self,uint32_t expectedGeneration);
bool AlienLifecycleNativeBegin(uint64_t authority,uint64_t self,const npc_position::Epoch&,uint32_t localGeneration);
bool AlienLifecycleNativeSubmit(uint64_t authority,const npc_position::Epoch&,uint32_t incarnation,uint64_t revision,bool present);
// A genuine current-lifetime Motion/Activity/Drive snapshot is supplied before
// native creation. It changes only the aligned native request's initial pose.
bool AlienLifecycleNativeSupplyBirth(uint64_t authority,uint64_t revision,const npc_position::State&,
    const alien_activity::Sample&,uint32_t sourceMode,const alien_drive::Sample&,uint32_t receivedAt);
// Sole existing3D0470 wrapper, after its original returned. No native dispatch.
void AlienLifecycleNativeFactoryReturned(uintptr_t manager,uintptr_t record,uintptr_t descriptor,uintptr_t body);
// Factory/scheduler phases retain identity and readiness without pinning an
// action that native initialization may still replace before controller input.
void AlienLifecycleNativeBirthActorPhase(uintptr_t body);
bool AlienLifecycleNativeBirthControllerPending(uintptr_t entry);
// Called only from the exact original3F6890 entry after its caller/ordinary
// operands are proved. Submission precedes that same original controller step.
void AlienLifecycleNativeBirthControllerPhase(uintptr_t entry);
bool AlienLifecycleNativeCapture(AlienLifecycleCapture&);
// Constructor journal receipt for this exact authored actor/action. Unlike the
// native byte serial this cannot alias after256 intermediate constructions.
bool AlienLifecycleNativeActionRevision(const NpcPositionActor&,uintptr_t action,uint32_t& revision);
// For an exact native destructor-entry receipt only: the containing complete
// transition may be in flight before its new constructor.
bool AlienLifecycleNativeActionRetirementRevision(const NpcPositionActor&,uintptr_t action,uint32_t& revision);
bool AlienLifecycleNativeBinding(AlienReplicaOwnerBinding&);
bool AlienLifecycleNativeBootstrapReady();
bool AlienLifecycleNativeCommitBootstrap(uint64_t authority,const npc_position::Epoch&,uint32_t generation);
// Abort only a provisional host recording/bootstrap lease. No source action,
// hiding owner, terminal journal, spawn or despawn is modified.
bool AlienLifecycleNativeCancelBootstrap(uint64_t authority,uint32_t generation);
AlienLifecycleNativeSnapshot AlienLifecycleNativeRead();
// Immediately revokes incoming intent. Native motion/pair cleanup and exact
// authored despawn drain at the ordinary engine phase; no replacement cleanup.
void AlienLifecycleNativeReset();
bool AlienLifecycleNativeQuiescent();
void AlienLifecycleNativeInstall();
bool AlienLifecycleNativeAllowFlags(uintptr_t subject,uintptr_t handle,uintptr_t trigger,uint32_t mask,uint32_t set);
void AlienLifecycleNativeTriggerPhase(void* manager,unsigned mode,uintptr_t base,
    AuthoredAssignFn,AuthoredAssignFn,AuthoredCallbackFn);
}
