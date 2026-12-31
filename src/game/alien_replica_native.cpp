#include "game/alien_replica_native.h"
#include "game/npc_paired_native.h"
#include "game/character_spawn.h"
#include "game/alien_traversal_native.h"
#include "game/alien_relocation_native.h"
#include "game/alien_lifecycle_native.h"
#include "game/alien_activity_descriptor.h"
#include "game/player_hiding_kill_native.h"
#include "game/native_motion_clock.h"
#include "game/alien_drive_ledger.h"
#include "net/npc_timeline.h"
#include "core/hooks.h"
#include "core/lazy_tls.h"
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <cstring>
#include <sstream>
#include <iomanip>
namespace aimp {namespace {
// Retail executable SHA256 dde665...5819a90.
// E580's authored Alien gamepad
// branch constructs2823B0/type9; callback2813A0 is species independent.
// Native50710/50820 select ordinary cycle56/start55 for that request. No
// opaque constructor or graph completion is called by this adapter. Full
// native75/76/77 and authored18 transitions retain their original teardown. Kind1 is admitted
// only through the direct-M07 authored owner, never by relaxing the Joe binder.
uintptr_t motionBase=0;bool motionInstalled=false,motionVelocityInstalled=false;
bool motionYawInstalled=false;
bool motionDriveInstalled=false;
bool MotionDriveInstall();
using MotionRequestUpdate=void(__thiscall*)(void*);
MotionRequestUpdate originalRequestUpdate=nullptr;
void __fastcall MotionRequestUpdated(void*,void*);
void DriveSourcePhysicsCheckpoint();
SRWLOCK motionLock=SRWLOCK_INIT;
npc_timeline::Clock motionTimelineClock;
uint32_t motionPlaybackDelayMs=100;
// Bounded policy for ordinary ground motion. Alien controller persistence and
// grounding remain native acceptance requirements, not inherited Joe evidence.
constexpr float InitialBaselineMetres=16.f,FollowingCorrectionMetres=8.f;
struct MotionHandle {uint32_t request=0,control=0;};
using MotionCreate=MotionHandle*(__thiscall*)(void*,MotionHandle*);
using MotionSubmit=bool(__thiscall*)(void*);
using MotionStop=void(__thiscall*)(void*);
using MotionRelease=void(__thiscall*)(MotionHandle*);
using MotionReset=void(__thiscall*)(void*,const float*);
using MotionYawSet=void(__thiscall*)(void*,float);
MotionCreate motionCreate=nullptr,motionCreateHeading=nullptr;MotionSubmit motionSubmit=nullptr;MotionStop motionStop=nullptr;
MotionCreate motionCreatePath=nullptr,motionCreateActivity=nullptr;
using MotionPathTarget=void(__thiscall*)(void*,const float*);
MotionPathTarget motionPathTarget=nullptr;
MotionRelease motionRelease=nullptr;MotionReset motionReset=nullptr;
MotionYawSet motionYawSet=nullptr;
using MotionActionTransition=void(__thiscall*)(void*);
using MotionHiddenSet=void(__thiscall*)(void*,bool);
MotionActionTransition motionEnterHidden=nullptr,motionLeaveHidden=nullptr,motionIdleTransition=nullptr,motionCancelActivity=nullptr;
MotionHiddenSet motionHiddenSet=nullptr;
using MotionTargetTransition=void(__thiscall*)(void*,const float*);
using MotionSweepTransition=void(__thiscall*)(void*,const float*,uint32_t);
MotionTargetTransition motionTargetHidden=nullptr;MotionSweepTransition motionSweepHidden=nullptr;
uint32_t MotionClock(){return GetTickCount();}uint32_t(*motionNow)()=MotionClock;
bool MotionCopy(uintptr_t at,void* out,size_t n){
    __try{memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool MotionRead(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&MotionCopy(at,out,4);}
uint32_t MotionWord(uintptr_t at){uint32_t n=0;MotionRead(at,&n);return n;}
struct MotionExecution {
    CRITICAL_SECTION* section=nullptr;
    MotionExecution(){
        if(!motionBase)return;
        const auto manager=MotionWord(motionBase+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(motionBase+0x134EF48);
        EnterCriticalSection(candidate);
        if(MotionWord(motionBase+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}
        section=candidate;
    }
    ~MotionExecution(){if(section)LeaveCriticalSection(section);}
};
template<class T> bool MotionPut(uintptr_t at,const T& value){
    __try{memcpy(reinterpret_cast<void*>(at),&value,sizeof(value));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool MotionPoint(uintptr_t at,float out[3]){return MotionCopy(at,out,12)&&npc_position::ValidVector(out);}
struct MotionOwner {
    AlienReplicaOwnerBinding binding;NpcPositionActor actor;uint32_t player=0,playerId=0,playerLink=0;
    uint32_t leaf=0,parent=0,link=0,profile=0,executor=0,wrapper=0,steering=0,steeringControl=0;
    uint32_t shapes[14]{},shapeVtables[14]{};
};
struct MotionIntent {
    npc_position::State desired;uint32_t receivedAt=0;bool close=false,velocityValid=false;
    npc_position::State latest;uint32_t latestReceivedAt=0;
    uint32_t sourceMode=0;bool trajectorySupported=true;
    bool timelineValid=true,interpolated=false;uint32_t presentationTime=0,presentationClock=0,extrapolationMs=0;
    float velocity[3]{};
    alien_traversal::Event traversal;
    uint32_t traversalReceivedAt=0,traversalFirstAt=0;
    alien_drive::Selected drive;
    alien_relocation::Event relocation;uint32_t relocationReceivedAt=0;
    alien_activity::Sample activity;bool activityValid=false;
    alien_drive::Selected baselineDrive;
    uint32_t driveDependencySequence=0,driveDependencySegment=0,baselineDriveReceivedAt=0;
};
struct MotionDriveReceipt {
    bool pending=false,inflight=false,birth=false,horizontal=false,neutral=false,skipped=false,clockObserved=false;
    bool stationary=false;
    uint64_t token=0;
    uintptr_t packet=0,action=0;
    uint32_t thread=0,at=0,actionRevision=0,receivedAt=0,presentationTime=0;
    double offered=0;
    float sent[3]{},dt=0,inputDt=0;
    // Immutable target selected for this native input, never the next packet.
    // It becomes a physical receipt only after the final setter returns.
    npc_position::State selectedSource;
    alien_drive::Selected selectedDrive;
    uint32_t handoffCorrectedAt=0,handoffVerifiedAt=0,returnedAt=0;
    uint32_t sourceActionRevision=0,sourceMode=0;
    uint32_t sourceExtrapolationMs=0,sourcePredictionMs=0;
    uint8_t sourceActionType=0,sourceHiddenFlags=0;
    AlienReplicaSolverReceipt solver;
};
struct MotionActionHandoff {
    bool pending=false;
    uint64_t serial=0;
    npc_position::State before,after;
    alien_drive::Selected driveBefore,driveAfter;
    uintptr_t body=0,action=0;
    uint32_t generation=0,id=0,oldNativeRevision=0,nativeRevision=0,sourceRevision=0,previousClock=0;
    uint8_t sourceType=0;
    float root[3]{},physics[3]{};
};
struct MotionRuntime {
    MotionOwner owner;NpcReplicaNativeRow row;MotionHandle handle;
    uint64_t dispatchSerial=0;
    uint32_t requestType=0; // One exact request: movement9, turn4, path1 or activity5.
    bool gate=false,speedOwned=false,baseline=false,correctionPending=false,verifying=false,fault=false;
    uint32_t previousSpeed=0,correctionAt=0,lastCorrection=0,verificationTicks=0,lastAppliedSequence=0;
    bool haveAppliedSequence=false;
    NativeMotionClockCursor velocityClock;
    AlienMotionHandoff handoff;
    alien_drive::Selected handoffDrive,correctionDrive;
    npc_position::State commandAnchorSource;
    alien_drive::Selected commandAnchorDrive;
    bool commandAnchorValid=false;
    AlienDriveLedger driveCursor;
    MotionDriveReceipt driveReceipt;
    MotionDriveReceipt physicalStep;
    MotionDriveReceipt followStep;
    AlienReplicaApplication application;
    AlienReplicaSolverReceipt solver;
    MotionActionHandoff actionHandoff;
    float followRoot[3]{},followPhysics[3]{};
    AlienReplicaDriveReservation driveReservation;
    AlienReplicaBirth birth;
    bool birthPending=false,birthVerified=false,birthControllerReturned=false;
    bool birthAlignmentRequired=false,birthAlignmentIssued=false,birthAlignmentReturned=false,birthAlignmentVerified=false;
    uint32_t birthAlignmentAt=0,birthAlignmentTicks=0;
    uintptr_t birthAction=0;uint32_t birthActionRevision=0;
    uint32_t driveCalls=0,driveApplied=0,driveHolds=0,driveNeutral=0,driveSequence=0,driveSegment=0,driveSourceMs=0;
    bool driveValid=false,driveGravity=false;
    float driveMetres=0,driveInputY=0,driveNativeResultY=0,driveNativeDt=0;
    float correctionTarget[3]{};
    npc_position::State correctionSource;uint32_t correctionReceivedAt=0;
    alien_traversal::Event traversalApplied,traversalStarted;
    uint32_t traversalStartAt=0,traversalEndAt=0;
    bool traversalDraining=false;
    alien_relocation::Event relocationApplied;
    uint32_t relocationFloorMs=0;bool relocationFloor=false,relocationPending=false;
    alien_activity::Sample activity;
    alien_activity::Sample nativeActivity;bool activityReadbackValid=false;
    bool activityValid=false,hidden77Owned=false,activityTransition=false,activityCancelled=false;
    uintptr_t activityAction=0;uint8_t activitySerial=0;uint32_t activityMode=0,activityNativeRevision=0;
    bool scriptedOwned=false,nativeIncarnationValid=false,nativeTargetMatches=false,typedRequestOwned=false,activityApplied=false;
    uint32_t nativeMode=0;
    uint32_t activityAt=0,activityEnterCalls=0,activityExitCalls=0,activityVerified=0;
    bool driveBaselinePinned=false;
    bool movementRenewalPending=false;uint32_t movementRenewalAt=0;
};
bool MotionFinalDriveOwner(const MotionRuntime&,const MotionIntent&);
bool MotionFinalAction(const MotionRuntime&);
void MotionHandoffPhysicalReadback(MotionRuntime&,const MotionIntent&);
bool MotionPhysicalFollowing(const MotionRuntime&,const MotionIntent&);
bool MotionCompletedHorizontal(const MotionRuntime&,const MotionIntent&,float&,float&);
bool MotionActionHandoffAllows(const MotionRuntime&,const MotionIntent&);
bool MotionNativeSourceStep(const MotionDriveReceipt&,const MotionIntent&);
struct MotionActivityRow {alien_activity::Sample sample;uint32_t receivedAt=0,sourceMode=0;npc_position::State motion;uint32_t driveSequence=0,driveSegment=0;};
struct MotionSlot {bool allocated=false,busy=false;uint64_t serial=0;MotionIntent input;MotionRuntime runtime;npc_timeline::Buffer timeline;alien_drive::Buffer drive;alien_drive::Sample lastDrive;uint32_t driveReceivedAt=0;NpcReplicaMovingHeading movingHeading;AlienReplicaDrivePhase drivePhase;
    struct RawDrive {alien_drive::Sample sample;uint32_t receivedAt=0;};
    std::array<RawDrive,64> rawDrives{};unsigned rawDriveCount=0;
    MotionActivityRow pendingActivity;bool havePendingActivity=false;
    std::array<MotionActivityRow,32> activities{};unsigned activityCount=0;
};
MotionSlot motionSlots[1];uint64_t motionSerial=0,motionDriveReceiptSerial=0;
uint32_t totalSubmitted=0,totalCorrected=0,totalVerified=0,totalErrors=0;
bool MotionSame(const MotionOwner& o){
    const auto& a=o.actor;
    if(!a.generation||a.generation!=CharacterSpawnGeneration()||!a.body||!a.id||
       npc_position_native::NativePlayer(motionBase,MotionRead)!=o.player||!o.player||a.body==o.player||
       MotionWord(o.player+0x50)!=o.playerId||MotionWord(o.player+0x7C8)!=o.playerLink||
       MotionWord(a.body)!=motionBase+0xEF5D80||MotionWord(a.body+0x50)!=a.id||
       MotionWord(a.body+0x54)!=o.leaf||MotionWord(a.body+0x58)!=o.parent||MotionWord(a.body+0x7C8)!=o.link||
       MotionWord(a.body+0x64)!=o.profile||MotionWord(o.profile+4)!=1||
       MotionWord(a.entry)!=a.body||MotionWord(a.entry+12)!=o.wrapper||MotionWord(o.wrapper+16)!=a.physical||
       MotionWord(a.physical)!=motionBase+0x1013974||MotionWord(a.body+0x34D8)!=o.executor||
       MotionWord(o.executor)!=motionBase+0xEEDF24||MotionWord(o.executor+12)!=a.body||MotionWord(o.executor+16)!=a.id||
       MotionWord(a.body+0x2CD0)!=a.body||MotionWord(a.body+0x42A8)!=o.steering||
       MotionWord(a.body+0x42AC)!=o.steeringControl||o.steering==MotionWord(o.player+0x42A8))return false;
    unsigned matches=0,ids=0;
    for(unsigned i=0;i<18;++i){const auto body=MotionWord(motionBase+0x1307A48+i*0xB0);matches+=body==a.body;if(body)ids+=MotionWord(body+0x50)==a.id;}
    return matches==1&&ids==1&&AlienReplicaOwnerIdentity(o.binding,true);
}
bool MotionRequest5(uintptr_t body,uint32_t selector,uintptr_t expected=0){
    const auto manager=body+0x2CD0,sentinel=MotionWord(manager+4),head=MotionWord(sentinel);
    if(!MotionWord(manager+8)||!sentinel||!head||head==sentinel)return false;
    const auto request=MotionWord(head+8),control=MotionWord(head+12);uint8_t flags[3]{},active=0;
    return request&&(!expected||request==expected)&&request==control+12&&MotionWord(control)==motionBase+0xEC23C0&&
        MotionWord(control+4)>0&&MotionWord(request)==motionBase+0xEB198C&&MotionWord(request+0x10)==5&&
        MotionWord(request+0x14)==manager&&MotionWord(request+0xC)==2&&MotionWord(request+0x1C)==selector&&
        MotionCopy(request+0x18,&active,1)&&active==1&&MotionCopy(request+0x20,flags,3)&&
        !flags[0]&&flags[1]==(selector==76?1:0)&&flags[2]==1;
}
bool MotionNativeActivity(uintptr_t body,alien_activity::Sample& out){
    out={};const auto action=MotionWord(body+0x36C);uint8_t flags[2]{};
    if(!action||MotionWord(action+4)!=body||!MotionCopy(action+0x1A,&out.actionType,1)||
       !MotionCopy(body+0x2D9,flags,2)||flags[0]>1||flags[1]>1)return false;
    out.hiddenBody=flags[0]!=0;out.hiddenMode=flags[1]!=0;
    out.hidden77=out.actionType==77&&MotionWord(action)==motionBase+0xDBB1B8;
    if(out.actionType==77&&!out.hidden77)return false;
    if(out.actionType==18&&MotionWord(action)!=motionBase+0xEADB58)return false;
    if(alien_activity::Targeted(out)){
        if(MotionWord(action)!=motionBase+(out.actionType==75?0xDBB2A0:0xDBB360)||!MotionPoint(action+0x44,out.target))return false;
        if(out.actionType==76){out.speedIndex=MotionWord(action+0x50);if(out.speedIndex>2)return false;}
    }
    return MotionWord(body+0x36C)==action&&MotionWord(action+4)==body;
}
bool MotionHidden77(const alien_activity::Sample& a){return a.hidden77&&a.actionType==77&&a.hiddenBody&&a.hiddenMode;}
bool MotionHidden(const alien_activity::Sample& a){return a.hiddenBody&&a.hiddenMode&&(MotionHidden77(a)||alien_activity::Targeted(a));}
bool MotionVisible(const alien_activity::Sample& a){return !a.hiddenBody&&!a.hiddenMode;}
bool MotionVisibleInput(const alien_activity::Sample& a){return MotionVisible(a)&&
    (a.hidden77||a.actionType==1||a.actionType==55||a.actionType==56||a.actionType==57||a.actionType==59);}
bool MotionLiving(const MotionOwner& o){
    const auto body=o.actor.body;const auto mode=MotionWord(body+0x2CF0);alien_activity::Sample native;
    return (MotionWord(body+0x33C)&0xffff)&&!(MotionWord(body+0x294)>>24)&&
        (mode==1||mode==2||(mode==5&&MotionNativeActivity(body,native)&&
         ((MotionHidden(native)&&alien_activity::Targeted(native))||native.actionType==18)&&MotionRequest5(body,native.actionType)));
}
bool MotionModeSupported(const MotionIntent& in){return in.sourceMode==1||in.sourceMode==2||
    (in.sourceMode==5&&in.activityValid&&MotionHidden(in.activity)&&alien_activity::Targeted(in.activity));}
const char* MotionBirthRefusal(const MotionRuntime& r){
    if(!r.birthPending||r.fault||!r.gate||r.handle.control||r.requestType)return "native_birth_runtime_revoked";
    if(uint32_t(motionNow()-r.birth.factoryAt)>250)return "native_birth_factory_lease_expired";
    if(!MotionSame(r.owner)||!AlienReplicaOwnerIdentity(r.owner.binding))return "native_birth_owner_identity_changed";
    if(!(MotionWord(r.owner.actor.body+0x33C)&65535)||(MotionWord(r.owner.actor.body+0x294)>>24)||
       PlayerHidingKillNativeOwns(r.owner.actor)||NpcPairedNativeOwned(r.owner.actor))return "native_birth_outcome_owner_changed";
    const auto mode=MotionWord(r.owner.actor.body+0x2CF0),action=MotionWord(r.owner.actor.body+0x36C);
    uint32_t revision=0;uint8_t type=0;
    if(mode>2)return "native_birth_controller_mode_changed";
    if(action!=r.birthAction||MotionWord(action+4)!=r.owner.actor.body)return "native_birth_action_object_changed";
    if(!MotionCopy(action+0x1A,&type,1)||
       !((type==77&&MotionWord(action)==motionBase+0xDBB1B8)||(type==1&&MotionWord(action)==motionBase+0xEAD858)))
        return "native_birth_action_family_changed";
    if(!AlienLifecycleNativeActionRevision(r.owner.actor,action,revision))return "native_birth_constructor_receipt_lost";
    return revision==r.birthActionRevision?nullptr:"native_birth_action_revision_changed";
}
bool MotionBirthOwner(const MotionRuntime& r){return MotionBirthRefusal(r)==nullptr;}
bool MotionActivityDefinition(const alien_activity::Sample& a,const alien_activity::Sample& b){
    return a.actionType==b.actionType&&a.hiddenBody==b.hiddenBody&&a.hiddenMode==b.hiddenMode&&a.hidden77==b.hidden77&&
        a.speedIndex==b.speedIndex&&!memcmp(a.target,b.target,12);
}
bool MotionOwnedRequest(const MotionRuntime& r);
bool MotionHiddenOwner(const MotionRuntime& r){
    alien_activity::Sample native;uint8_t serial=0;
    if(!r.hidden77Owned||!r.activityValid||!MotionHidden(r.activity)||!r.gate||r.fault||r.traversalDraining||r.speedOwned||
       !MotionSame(r.owner)||!AlienReplicaOwnerIdentity(r.owner.binding)||!MotionLiving(r.owner)||
       !MotionNativeActivity(r.owner.actor.body,native)||!MotionActivityDefinition(r.activity,native)||
       !r.activityAction||MotionWord(r.owner.actor.body+0x36C)!=r.activityAction||
       !MotionCopy(r.activityAction+0x19,&serial,1)||serial!=r.activitySerial)return false;
    uint32_t revision=0;if(!AlienLifecycleNativeActionRevision(r.owner.actor,r.activityAction,revision)||revision!=r.activityNativeRevision)return false;
    return r.activityMode==5?(r.requestType==5&&MotionOwnedRequest(r)&&MotionRequest5(r.owner.actor.body,r.activity.actionType,r.handle.request)):
        (!r.requestType&&!r.handle.control);
}
bool MotionScriptedOwner(const MotionRuntime& r){
    if(!r.scriptedOwned||!r.activityValid||r.activity.actionType!=18||!r.gate||r.fault||r.requestType!=5||
       r.traversalDraining||r.speedOwned||!MotionSame(r.owner)||!MotionLiving(r.owner)||!AlienReplicaOwnerIdentity(r.owner.binding))return false;
    uint32_t revision=0;alien_activity::Sample native;
    return MotionNativeActivity(r.owner.actor.body,native)&&native.actionType==18&&
        MotionWord(r.owner.actor.body+0x36C)==r.activityAction&&
        AlienLifecycleNativeActionRevision(r.owner.actor,r.activityAction,revision)&&revision==r.activityNativeRevision&&
        AlienActivityAnimationMatches(r.owner.binding,r.activity.actionRevision)&&MotionOwnedRequest(r)&&
        MotionRequest5(r.owner.actor.body,18,r.handle.request);
}
bool MotionCancelledScriptedOwner(const MotionRuntime& r){
    if(!r.scriptedOwned||!r.activityValid||r.activity.actionType!=18||!r.activityCancelled||!r.gate||r.fault||
       r.handle.control||r.requestType||r.traversalDraining||r.speedOwned||!MotionSame(r.owner)||
       !AlienReplicaOwnerIdentity(r.owner.binding)||!(MotionWord(r.owner.actor.body+0x33C)&65535)||
       (MotionWord(r.owner.actor.body+0x294)>>24))return false;
    uint32_t revision=0;uint8_t flags=0;const auto action=MotionWord(r.owner.actor.body+0x36C);
    return action==r.activityAction&&MotionWord(action)==motionBase+0xEADB58&&
        AlienLifecycleNativeActionRevision(r.owner.actor,action,revision)&&revision==r.activityNativeRevision&&
        MotionCopy(action+8,&flags,1)&&(flags&6)==6&&AlienActivityAnimationMatches(r.owner.binding,r.activity.actionRevision);
}
bool MotionActivityOwner(const MotionRuntime& r){return MotionHiddenOwner(r)||MotionScriptedOwner(r);}
bool MotionRetainedActivityOwner(const MotionRuntime& r){
    if(r.scriptedOwned)return MotionScriptedOwner(r)||MotionCancelledScriptedOwner(r);
    if(!r.hidden77Owned||!r.activityValid||!r.gate||r.fault||r.traversalDraining||r.speedOwned||
       !MotionSame(r.owner)||!AlienReplicaOwnerIdentity(r.owner.binding)||
       !(MotionWord(r.owner.actor.body+0x33C)&65535)||(MotionWord(r.owner.actor.body+0x294)>>24))return false;
    alien_activity::Sample native;uint32_t revision=0;
    const auto mode=MotionWord(r.owner.actor.body+0x2CF0);
    return (mode==1||mode==2||mode==5)&&MotionNativeActivity(r.owner.actor.body,native)&&
        MotionActivityDefinition(r.activity,native)&&MotionWord(r.owner.actor.body+0x36C)==r.activityAction&&
        AlienLifecycleNativeActionRevision(r.owner.actor,r.activityAction,revision)&&revision==r.activityNativeRevision;
}
bool MotionPin(const AlienReplicaOwnerBinding& binding,MotionOwner& o){
    const auto& a=binding.actor;o={};o.binding=binding;o.actor=a;o.player=npc_position_native::NativePlayer(motionBase,MotionRead);
    o.playerId=MotionWord(o.player+0x50);o.playerLink=MotionWord(o.player+0x7C8);
    o.leaf=MotionWord(a.body+0x54);o.parent=MotionWord(a.body+0x58);o.link=MotionWord(a.body+0x7C8);
    o.profile=MotionWord(a.body+0x64);o.executor=MotionWord(a.body+0x34D8);o.wrapper=MotionWord(a.entry+12);
    o.steering=MotionWord(a.body+0x42A8);o.steeringControl=MotionWord(a.body+0x42AC);
    if(!o.leaf||!o.parent||!o.link||!o.profile||!o.executor||!o.wrapper||!o.steering||!o.steeringControl||
       !o.playerId||!o.playerLink||MotionWord(o.steering+0x194)>3||!MotionSame(o)||!(MotionWord(a.body+0x33C)&0xffff))return false;
    for(unsigned i=0;i<14;++i){const auto object=i==0?a.physical:(i==1?MotionWord(a.entry+0x44):MotionWord(a.entry+0x14+(i-2)*4));
        o.shapes[i]=static_cast<uint32_t>(object);o.shapeVtables[i]=object?MotionWord(object+0xE0):0;
    }
    return true;
}
bool MotionResetGuard(const MotionOwner& o){
    uint8_t enabled=0;if(!MotionSame(o)||!MotionLiving(o)||!MotionCopy(o.actor.entry+0xA8,&enabled,1)||!enabled)return false;
    for(unsigned i=0;i<14;++i){const auto object=i==0?o.actor.physical:(i==1?MotionWord(o.actor.entry+0x44):MotionWord(o.actor.entry+0x14+(i-2)*4));
        if(object!=o.shapes[i])return false;if(!object){if(i<2)return false;continue;}
        const auto vt=MotionWord(object+0xE0);
        if(!MotionWord(object+8)||!vt||vt!=o.shapeVtables[i]||!MotionWord(vt+0x30)||!MotionWord(vt+0x40))return false;
    }
    return true;
}
bool MotionVelocityGuard(const MotionOwner& o){
    uint8_t enabled=0;
    return MotionSame(o)&&MotionLiving(o)&&MotionCopy(o.actor.entry+0xA8,&enabled,1)&&enabled&&
        MotionWord(o.actor.physical+8)!=0;
}
bool MotionRetainedVelocityGuard(const MotionRuntime& r){
    if(MotionVelocityGuard(r.owner))return true;uint8_t enabled=0;
    return (MotionBirthOwner(r)||MotionRetainedActivityOwner(r))&&MotionCopy(r.owner.actor.entry+0xA8,&enabled,1)&&enabled&&
        MotionWord(r.owner.actor.physical+8)!=0;
}
bool MotionOwnedRequest(const MotionRuntime& r){const auto h=r.handle;
    const auto vtable=r.requestType==9?0xEB19AC:r.requestType==4?0xEB19CC:r.requestType==1?0xEB1A70:r.requestType==5?0xEB198C:0;
    return h.request&&h.control&&h.request==h.control+12&&MotionWord(h.control)==motionBase+0xEC23C0&&
        vtable&&MotionWord(h.control+4)>0&&MotionWord(h.request)==motionBase+vtable&&MotionWord(h.request+0x10)==r.requestType&&
        MotionWord(h.request+0x14)==r.owner.actor.body+0x2CD0;
}
void MotionReadHeadingProbe(MotionRuntime& r){
    NpcReplicaHeadingProbe p;p.sampledMs=motionNow();p.thread=GetCurrentThreadId();
    p.visits=r.row.headingProbe.visits+1;
    if(!MotionSame(r.owner)){r.row.headingProbe=p;return;}
    const auto body=r.owner.actor.body,steering=r.owner.steering;
    p.bindingValid=true;p.owned=r.gate&&AlienReplicaOwnerIdentity(r.owner.binding);
    // These are existing native steering fields: type9 callback2813A0 writes
    // +0/+4; ordinary type4 consumer50940 selects +8 and facing+1C.
    p.steeringValid=MotionCopy(steering,&p.steeringYaw,4)&&MotionCopy(steering+4,&p.steeringRemaining,4)&&
        MotionCopy(steering+8,&p.steering8,4)&&MotionCopy(steering+0x1C,&p.steeringFacing,4)&&
        std::isfinite(p.steeringYaw)&&std::isfinite(p.steeringRemaining)&&std::isfinite(p.steeringFacing);
    if(!p.steeringValid){p.steeringYaw=p.steeringRemaining=p.steeringFacing=0;p.steering8=0;}
    const auto request=r.handle.request;
    if(p.owned&&(r.requestType==4||r.requestType==9)&&MotionOwnedRequest(r)){
        p.requestType=r.requestType;
        // Type4 absolute yaw is+28 and its+34 is a dword mode. Type9 yaw is
        // +1C and+34 is one refresh byte; adjacent padding is not interpreted.
        uint8_t refresh=0;
        p.requestValid=MotionCopy(request+0xC,&p.requestState,4)&&
            MotionCopy(request+(r.requestType==4?0x28:0x1C),&p.requestYaw,4)&&std::isfinite(p.requestYaw)&&
            (r.requestType==4?MotionCopy(request+0x34,&p.request34,4):MotionCopy(request+0x34,&refresh,1));
        if(r.requestType==9)p.request34=refresh;
        p.requestValid=p.requestValid&&MotionOwnedRequest(r);
    }
    if(!p.requestValid){p.requestType=p.requestState=p.request34=0;p.requestYaw=0;}
    // Action identity is dynamic, unlike the pinned steering object. Sample
    // only a stable action pointer/vtable in the verified image; never retain
    // or call it. Type byte+1A is read by the native stationary-turn consumer.
    const auto action=MotionWord(body+0x36C),vtable=action?MotionWord(action):0;
    uint8_t actionType=0;
    p.actionValid=action&&vtable>=motionBase&&vtable<motionBase+0x1F81000&&
        MotionCopy(action+0x1A,&actionType,1)&&MotionWord(body+0x36C)==action&&MotionWord(action)==vtable;
    if(p.actionValid)p.actionType=actionType;
    if(!MotionSame(r.owner)){
        const auto visits=p.visits;p={};p.sampledMs=motionNow();p.thread=GetCurrentThreadId();p.visits=visits;
    }
    r.row.headingProbe=p;
}
bool MotionCreateCall(uintptr_t body,MotionHandle& h,uint32_t type){__try{
    const auto create=type==1?motionCreatePath:type==4?motionCreateHeading:type==5?motionCreateActivity:motionCreate;
    if(!create)return false;create(reinterpret_cast<void*>(body+0x2CD0),&h);return true;
}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionSubmitCall(uintptr_t request,bool& accepted){__try{accepted=motionSubmit(reinterpret_cast<void*>(request));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionStopCall(uintptr_t request){__try{motionStop(reinterpret_cast<void*>(request));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionReleaseCall(MotionHandle& h){__try{motionRelease(&h);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionResetCall(uintptr_t entry,const float* target){__try{motionReset(reinterpret_cast<void*>(entry),target);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionYawSetCall(uintptr_t body,float yaw){__try{motionYawSet(reinterpret_cast<void*>(body+0x70),yaw);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
void MotionHold(MotionRuntime& r,const char* why,bool preserveBaseline=false){
    r.application.valid=false;r.row.applied=false;
    r.velocityClock.Reset();
    r.physicalStep={};
    r.followStep={};
    r.actionHandoff={};
    if(!r.baseline&&!r.driveCursor.count&&!r.driveReceipt.pending&&!(preserveBaseline&&r.driveBaselinePinned&&r.handoff.pinned&&r.handoff.verified&&!r.handoff.failed&&
         uint32_t(motionNow()-r.handoff.verifiedAt)<=250)&&!r.birthPending){r.driveCursor.Reset();r.driveBaselinePinned=false;r.driveReceipt={};}
    r.row.state=why;r.row.held=true;r.row.converged=r.row.headingConverged=r.row.headingRequested=false;
}
void MotionFault(MotionRuntime& r,const char* why){if(!r.fault)++r.row.errors;r.fault=true;r.birthPending=r.commandAnchorValid=false;MotionHold(r,why);}
void MotionRestoreSpeed(MotionRuntime& r){
    if(!r.speedOwned)return;
    if(!MotionSame(r.owner)){r.speedOwned=false;return;}
    // Native vent producer30A940 owns these steering settings until the path
    // action retires. Do not restore them during its asynchronous transition.
    if(!MotionLiving(r.owner)&&(MotionWord(r.owner.actor.body+0x33C)&65535))return;
    if(MotionWord(r.owner.steering+0x190)!=0||MotionWord(r.owner.steering+0x194)!=3){MotionFault(r,"traversal_speed_owner_changed");return;}
    if(!MotionPut(r.owner.steering+0x194,r.previousSpeed)){MotionFault(r,"traversal_speed_restore_failed");return;}
    r.speedOwned=false;
}
bool MotionStopOwned(MotionRuntime& r){
    r.movementRenewalPending=false;
    r.velocityClock.Reset();
    r.physicalStep={};r.followStep={};
    r.actionHandoff={};
    r.row.headingRequested=false;
    if(!r.handle.control){r.requestType=0;MotionRestoreSpeed(r);return true;}
    // Retiring a request does not retire accepted source command history.
    // Native activity transitions can replace type5/9 while the same source
    // segment still has bounded, unaccepted command intervals.
    // No destructor call through an unloaded heap or a replaced control block.
    if(!MotionSame(r.owner)||!MotionOwnedRequest(r)){++r.row.abandoned;r.handle={};r.speedOwned=false;MotionFault(r,"owned_handle_lifetime_lost");return false;}
    const auto request=r.handle.request;
    if(!MotionStopCall(request)){MotionFault(r,"native_stop_exception_no_retry");r.handle={};++r.row.abandoned;return false;}
    ++r.row.stops;AlienReplicaOwnerForgetRequest(r.owner.actor.body,request);
    if(!MotionReleaseCall(r.handle)){MotionFault(r,"native_release_exception_no_retry");r.handle={};++r.row.abandoned;return false;}
    ++r.row.releases;r.handle={};r.requestType=0;MotionRestoreSpeed(r);return true;
}
bool MotionPathTargetCall(uintptr_t request,const float* target){__try{motionPathTarget(reinterpret_cast<void*>(request),target);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionMeasure(MotionRuntime& r);
// Returns true while the authored path owns movement (including native drain).
// It never feeds root/yaw/velocity correction through a vent action.
bool MotionTraversal(MotionRuntime& r,const MotionIntent& in){
    const auto& e=in.traversal;const auto now=motionNow();
    if(!e.revision)return false;
    if(r.traversalApplied.revision==e.revision&&r.traversalApplied.phase==alien_traversal::Phase::Ended)return false;
    if(!r.traversalStarted.revision||r.traversalStarted.revision!=e.revision){
        r.commandAnchorValid=false;
        // beganMs belongs to the real authored source. Neither a later Running
        // heartbeat nor reliable retransmission can turn a late path into a
        // fresh encounter. The existing motion clock maps that source epoch.
        const auto sourceNow=motionTimelineClock.At(now,0);
        if(e.phase!=alien_traversal::Phase::Running||uint32_t(e.sourceMs-e.beganMs)>250||
           uint32_t(now-in.traversalFirstAt)>250||int32_t(sourceNow-e.beganMs)>250){MotionFault(r,"traversal_start_expired_or_missed");return true;}
    }
    if(!r.baseline||r.verifying||r.correctionPending){
        if(!r.baseline&&!r.verifying&&!r.correctionPending){
            if(!MotionLiving(r.owner)||!MotionStopOwned(r)){MotionHold(r,"traversal_waiting_native_baseline");return true;}
            memcpy(r.row.target,e.origin,12);r.row.sequence=in.desired.sequence;r.row.incarnation=in.desired.incarnation;
            if(!MotionMeasure(r)||r.row.error>InitialBaselineMetres||std::fabs(e.origin[1]-r.row.root[1])>.75f){MotionFault(r,"traversal_origin_outside_baseline_envelope");return true;}
            r.correctionPending=true;
        }
        MotionHold(r,"traversal_waiting_native_baseline");return true;
    }
    if(NpcPairedNativeOwned(r.owner.actor)){MotionFault(r,"traversal_conflicts_with_native_pair");return true;}
    if(!r.traversalStarted.revision||r.traversalStarted.revision!=e.revision){
        if(e.phase!=alien_traversal::Phase::Running||uint32_t(now-in.traversalFirstAt)>250){MotionFault(r,"traversal_start_expired_or_missed");return true;}
        if(in.desired.paired){MotionFault(r,"traversal_start_after_authoritative_pair");return true;}
        if(!MotionLiving(r.owner)){MotionHold(r,"traversal_waiting_ordinary_action");return true;}
        if(!MotionStopOwned(r))return true;
        if(!MotionMeasure(r)||npc_position::Distance(r.row.root,e.origin)>.75f||r.row.rootPhysicsError>.1f){MotionFault(r,"traversal_start_root_not_matched");return true;}
        if(MotionWord(r.owner.steering+0x190)!=0||MotionWord(r.owner.steering+0x194)>3){MotionFault(r,"traversal_steering_not_quiet");return true;}
        r.previousSpeed=MotionWord(r.owner.steering+0x194);r.speedOwned=true;
        if(!MotionPut(r.owner.steering+0x194,e.speed)){MotionFault(r,"traversal_speed_write_failed");return true;}
        r.requestType=1;
        if(!MotionCreateCall(r.owner.actor.body,r.handle,1)||!MotionOwnedRequest(r)||!MotionPathTargetCall(r.handle.request,e.goal)){
            MotionFault(r,"traversal_factory_or_endpoint_failed");MotionStopOwned(r);return true;
        }
        const uint32_t mode=e.variant==alien_traversal::Variant::Back?0u:4u;
        const uint8_t active=1,flags=uint8_t(1|(e.variant==alien_traversal::Variant::Back?0x18:0));
        uint8_t flags2=0;bool prepared=MotionCopy(r.handle.request+0xB9,&flags2,1);
        flags2&=uint8_t(~0x10u);
        // Exact30A940 producer fields only. Front does not initialize94/98;
        // those bytes are deliberately absent rather than copied as padding.
        prepared=prepared&&MotionPut(r.handle.request+0x78,mode)&&MotionPut(r.handle.request+0x18,active)&&
            MotionPut(r.handle.request+0xB8,flags)&&MotionPut(r.handle.request+0xB9,flags2);
        if(e.variant==alien_traversal::Variant::Back){
            for(unsigned i=0;i<3;++i)prepared=prepared&&MotionPut(r.handle.request+0x80+4*i,e.avoidance[i]);
            for(unsigned i=0;i<4;++i)prepared=prepared&&MotionPut(r.handle.request+0x8C+4*i,e.parameters[i]);
        }
        bool accepted=false,called=false;
        if(prepared){AlienReplicaRequestPermit permit(r.owner.binding,r.handle.request);called=permit.Active()&&MotionSubmitCall(r.handle.request,accepted);}
        if(!called||!accepted){MotionFault(r,"traversal_native_submission_refused");MotionStopOwned(r);return true;}
        // The exact authored path now owns movement. Do not carry a previous
        // ordinary reset's deadline across its asynchronous lifetime.
        r.handoff.Cancel();
        ++r.row.submitted;r.traversalStarted=e;r.traversalStartAt=now;r.traversalEndAt=0;r.traversalDraining=false;
    }
    if(!alien_traversal::SameAction(r.traversalStarted,e)){MotionFault(r,"traversal_action_identity_changed");return true;}
    if(r.traversalDraining){
        MotionRestoreSpeed(r);
        if(!r.speedOwned&&(MotionLiving(r.owner)||!(MotionWord(r.owner.actor.body+0x33C)&65535))){
            r.traversalDraining=false;r.traversalApplied=e;r.row.state="native_traversal_retired";return true;
        }
        if(uint32_t(now-r.traversalEndAt)>3000)MotionFault(r,"traversal_native_retirement_timeout");
        else MotionHold(r,"waiting_native_traversal_retirement");return true;
    }
    if(!MotionOwnedRequest(r)){MotionFault(r,"traversal_request_lifetime_lost");return true;}
    const auto state=MotionWord(r.handle.request+0xC),pathState=MotionWord(r.handle.request+0x68);
    if(e.phase==alien_traversal::Phase::Ended){
        if(!r.traversalEndAt)r.traversalEndAt=now;
        if(e.end==alien_traversal::End::Completed&&state!=3){
            if(state==4||state==5||state==6||uint32_t(now-r.traversalEndAt)>3000)MotionFault(r,"traversal_native_completion_not_matched");
            else MotionHold(r,"waiting_native_traversal_completion");return true;
        }
        // Cancellation uses the request's original stop callback. An authority
        // failure is terminal and must not be acknowledged as local success.
        if(e.end==alien_traversal::End::Failed){MotionFault(r,"authoritative_traversal_failed");MotionStopOwned(r);return true;}
        if(!MotionStopOwned(r))return true;r.traversalDraining=true;
        MotionHold(r,"waiting_native_traversal_retirement");return true;
    }
    if(uint32_t(now-in.traversalReceivedAt)>250){MotionFault(r,"traversal_source_heartbeat_expired");MotionStopOwned(r);return true;}
    if(state==4||state==5||state==6){MotionFault(r,"native_traversal_failed_before_host");MotionStopOwned(r);return true;}
    // callback281270 changes the path object's native state when it attaches.
    // State3 may complete before the next host End arrives; retain its owner.
    if((state==1||state==2)&&pathState>=1&&pathState<=3){r.traversalApplied=e;r.row.state="following_native_authored_vent_path";}
    else if(state==3){r.traversalApplied=e;r.row.state="native_traversal_complete_waiting_host_end";}
    else if(uint32_t(now-r.traversalStartAt)>1000)MotionFault(r,"traversal_native_attachment_timeout");
    r.row.held=true;r.row.converged=r.row.headingConverged=false;return true;
}
bool MotionMeasure(MotionRuntime& r){
    if(!MotionPoint(r.owner.actor.body+0x70,r.row.root)||!MotionPoint(r.owner.actor.physical+0x120,r.row.physics))return false;
    r.row.error=npc_position::Distance(r.row.target,r.row.root);r.row.rootPhysicsError=npc_position::Distance(r.row.root,r.row.physics);
    r.row.converged=r.baseline&&!r.fault&&!r.row.held&&r.row.error<=.25f&&r.row.rootPhysicsError<=.10f;
    float yaw=0;r.row.yawReadbackValid=MotionCopy(r.owner.actor.body+0x174,&yaw,4)&&std::isfinite(yaw)&&std::fabs(yaw)<=6.283186f;
    r.row.bodyYaw=r.row.yawReadbackValid?yaw:0;
    r.row.headingError=r.row.yawReadbackValid&&r.row.targetYawValid?std::fabs(std::remainder(r.row.targetYaw-yaw,6.283185307f)):0;
    r.row.headingConverged=r.baseline&&!r.fault&&!r.row.held&&r.row.yawReadbackValid&&r.row.targetYawValid&&r.row.headingError<=.05f;
    return true;
}
// Caller holds motionLock. Both locomotion and yaw select from this one
// source clock; selection never renews receipt time or advances a packet lease.
bool MotionSameActivityPhase(const alien_activity::Sample& a,const alien_activity::Sample& b){
    return a.hiddenBody==b.hiddenBody&&a.hiddenMode==b.hiddenMode&&a.hidden77==b.hidden77&&
        alien_activity::SameAction(a,b);
}
npc_timeline::Sample MotionTimelineSelected(const MotionSlot& s,uint32_t tick,bool* boundary=nullptr){
    if(boundary)*boundary=false;
    for(unsigned i=1;i<s.activityCount;++i){const auto& a=s.activities[i-1];const auto& b=s.activities[i];
        if(a.sourceMode==b.sourceMode&&MotionSameActivityPhase(a.sample,b.sample))continue;
        const bool before=int32_t(tick-a.sample.sourceMs)>=0&&int32_t(tick-b.sample.sourceMs)<0;
        const bool last=i+1==s.activityCount&&int32_t(tick-b.sample.sourceMs)>=0;
        if(before||last){if(boundary)*boundary=before;const auto& held=before?a:b;npc_timeline::Sample out;out.state=held.motion;out.sourceTime=held.sample.sourceMs;
            out.valid=uint32_t(tick-held.sample.sourceMs)<=250;return out;}
    }
    auto out=s.timeline.At(tick,12.f,3.f);
    if(out.extrapolationMs&&s.input.driveDependencySequence){
        // Native command-backed motion can interpolate received intervals,
        // but prediction has no corresponding accepted host command. Hold
        // the latest real physical point and its exact command instead of
        // predicting a point that would unnecessarily neutralize this owner.
        // The real source/receipt clocks and any existing debt stay unchanged.
        out.state=s.input.desired;out.sourceTime=out.state.sampleTimeMs;
        out.extrapolationMs=0;out.interpolated=false;
        // The point has no future command, but the preceding received
        // interval still measures real host velocity. Keep that feed-forward
        // and request continuity; At already clears it after its100ms horizon.
    }
    return out;
}
alien_drive::Selected MotionRowDrive(const MotionSlot& s,const MotionActivityRow& row,uint32_t now){
    if(!row.driveSequence)return s.drive.At(row.motion.sampleTimeMs);
    for(unsigned i=0;i<s.rawDriveCount;++i){const auto& raw=s.rawDrives[i];const auto& d=raw.sample;
        if(d.sequence==row.driveSequence&&d.segment==row.driveSegment&&d.ordinary&&
           uint32_t(now-raw.receivedAt)<=250&&int32_t(row.motion.sampleTimeMs-d.sourceMs)>=0&&
           uint32_t(row.motion.sampleTimeMs-d.sourceMs)<=250)return {d,d.sourceMs,true,false};
    }
    return {};
}
alien_drive::Selected MotionSelectedDrive(const MotionSlot& s,const MotionIntent& in,uint32_t now){
    if(in.extrapolationMs)return {};
    for(unsigned i=0;i<s.activityCount;++i){const auto& b=s.activities[i];
        if(in.desired.sampleTimeMs==b.motion.sampleTimeMs)return MotionRowDrive(s,b,now);
        if(i&&int32_t(in.desired.sampleTimeMs-b.motion.sampleTimeMs)<0){const auto& a=s.activities[i-1];
            const auto elapsed=uint32_t(in.desired.sampleTimeMs-a.motion.sampleTimeMs),span=uint32_t(b.motion.sampleTimeMs-a.motion.sampleTimeMs);
            if(!elapsed||elapsed>=span||span>250||a.sourceMode!=b.sourceMode||!MotionSameActivityPhase(a.sample,b.sample))return {};
            // Interpolate the commands joined to these exact physical samples,
            // not a future native input whose earlier timestamp precedes the
            // current post-physics sample. Original receipt ages stay fixed.
            if(!a.driveSequence&&!b.driveSequence)return s.drive.At(in.desired.sampleTimeMs);
            const auto first=MotionRowDrive(s,a,now),last=MotionRowDrive(s,b,now);
            if(!first.valid||!last.valid||first.sample.segment!=last.sample.segment||
               int32_t(last.time-first.time)<0||uint32_t(last.time-first.time)>250)return {};
            const double alpha=double(elapsed)/span;auto out=first;
            out.sample.displacement+=alpha*(last.sample.displacement-first.sample.displacement);
            out.sample.simulationSeconds+=alpha*(last.sample.simulationSeconds-first.sample.simulationSeconds);
            out.time=first.time+uint32_t(alpha*uint32_t(last.time-first.time));out.interpolated=true;
            return out;
        }
    }
    // Legacy dependency-free observations retain their existing selection;
    // a missing declared native dependency is never replaced by a neighbour.
    return in.driveDependencySequence?alien_drive::Selected{}:s.drive.At(in.desired.sampleTimeMs);
}
MotionIntent MotionSelected(const MotionSlot& s,uint32_t now){
    auto intent=s.input;
    intent.latest=s.input.desired;intent.latestReceivedAt=s.input.receivedAt;
    intent.presentationClock=now;
    bool activityBoundary=false;
    if(motionPlaybackDelayMs&&!intent.close){
        intent.presentationClock=motionTimelineClock.At(now,motionPlaybackDelayMs);
        auto selected=MotionTimelineSelected(s,intent.presentationClock,&activityBoundary);
        intent.timelineValid=selected.valid;intent.interpolated=selected.interpolated;
        intent.presentationTime=selected.sourceTime;
        intent.extrapolationMs=selected.extrapolationMs;
        if(selected.valid){
            // Latest action/death observations halt immediately; they are not
            // interpolated or treated as authoritative native outcome writes.
            const auto health=intent.desired.health;const auto paired=intent.desired.paired;
            intent.desired=selected.state;intent.desired.health=health;intent.desired.paired=paired;
            intent.velocityValid=selected.velocityValid;memcpy(intent.velocity,selected.velocity,12);
            intent.trajectorySupported=npc_position::ValidVector(selected.velocity)&&std::hypot(selected.velocity[0],selected.velocity[2])<=12.f&&std::fabs(selected.velocity[1])<=3.f;
        }
    }
    // A held activity point can lag the presentation clock. Never spend a
    // newer command against that older physical target.
    if(uint32_t(now-s.driveReceivedAt)<=250)intent.drive=MotionSelectedDrive(s,intent,now);
    intent.baselineDrive={};
    if(intent.driveDependencySequence&&intent.driveDependencySegment){
        for(unsigned i=0;i<s.rawDriveCount;++i){const auto& raw=s.rawDrives[i];const auto& d=raw.sample;
            if(d.sequence==intent.driveDependencySequence&&d.segment==intent.driveDependencySegment&&d.ordinary&&
               uint32_t(now-raw.receivedAt)<=250&&int32_t(intent.latest.sampleTimeMs-d.sourceMs)>=0&&
               uint32_t(intent.latest.sampleTimeMs-d.sourceMs)<=250){
                intent.baselineDrive={d,d.sourceMs,true,false};intent.baselineDriveReceivedAt=raw.receivedAt;break;
            }
        }
    }
    // Activity has the same original clock as its raw motion receipt. Select
    // its last actual phase at the presentation clock; never interpolate a
    // hidden/visible boundary or borrow a newer phase for an older pose.
    intent.activityValid=false;
    const uint32_t activityClock=s.runtime.baseline?intent.presentationClock:intent.latest.sampleTimeMs;
    for(unsigned i=s.activityCount;i>0;--i){const auto& a=s.activities[i-1];
        if(int32_t(activityClock-a.sample.sourceMs)<0)continue;
        intent.activity=a.sample;intent.sourceMode=a.sourceMode;intent.activityValid=uint32_t(now-a.receivedAt)<=250&&uint32_t(activityClock-a.sample.sourceMs)<=250;break;
    }
    if(s.runtime.relocationFloor&&int32_t(intent.desired.sampleTimeMs-s.runtime.relocationFloorMs)<0)intent.timelineValid=false;
    // A received position slope alone never authorizes vertical input. Only a
    // genuine, same-lifetime final-command drive sample supports the vertical
    // part; X/Z keeps the existing admission cap and native collision result.
    if(intent.drive.valid&&npc_position::ValidVector(intent.velocity)&&std::hypot(intent.velocity[0],intent.velocity[2])<=12.f){
        intent.trajectorySupported=true;
        // Drive admits an otherwise measured slope beyond the ordinary Y
        // envelope. It is not evidence of a slope at a held activity boundary,
        // a first sample or an expired prediction endpoint (all have zero
        // velocity and deliberately retain velocityValid=false).
        if(std::fabs(intent.velocity[1])>3.f)intent.velocityValid=true;
    }
    if(MotionNativeSourceStep(s.runtime.followStep,intent)){
        intent.trajectorySupported=true;
        // A measured authored/hidden step uses its native simulation interval;
        // ordinary feed-forward still clamps X/Z to12 and native XYZ to100.
        const auto& previous=s.runtime.followStep.selectedSource;
        const float rate=1000.f/float(uint32_t(intent.desired.sampleTimeMs-previous.sampleTimeMs));
        for(unsigned axis=0;axis<3;++axis)intent.velocity[axis]=(intent.desired.root[axis]-previous.root[axis])*rate;
        intent.velocityValid=npc_position::ValidVector(intent.velocity);
    }
    return intent;
}
bool MotionTake(unsigned index,MotionRuntime& runtime,MotionIntent& intent,uint64_t& serial){
    AcquireSRWLockExclusive(&motionLock);auto& s=motionSlots[index];
    if(!s.allocated||s.busy){ReleaseSRWLockExclusive(&motionLock);return false;}
    s.busy=true;runtime=s.runtime;runtime.dispatchSerial=s.serial;intent=MotionSelected(s,motionNow());serial=s.serial;
    ReleaseSRWLockExclusive(&motionLock);return true;
}
void MotionCommit(unsigned index,uint64_t serial,const MotionRuntime& r,bool finished=false){
    AcquireSRWLockExclusive(&motionLock);auto& s=motionSlots[index];
    if(s.serial==serial&&s.busy){
        totalSubmitted+=r.row.submitted-s.runtime.row.submitted;totalCorrected+=r.row.corrected-s.runtime.row.corrected;
        totalVerified+=r.row.correctionVerified-s.runtime.row.correctionVerified;totalErrors+=r.row.errors-s.runtime.row.errors;
        s.runtime=r;s.busy=false;if(finished)s.allocated=false;
        if(r.relocationFloor){s.timeline.DiscardBefore(r.relocationFloorMs);}
    }
    ReleaseSRWLockExclusive(&motionLock);
}
bool MotionGate(MotionRuntime& r){
    if(!AlienReplicaOwnerIdentity(r.owner.binding)){MotionStopOwned(r);MotionHold(r,"alien_owner_revoked");return false;}
    if(!r.gate&&!AlienReplicaOwnerRead().requestsQuiet){MotionHold(r,"awaiting_alien_idle_request_quiescence");return false;}
    r.gate=true;return true;
}
bool MotionFresh(const MotionIntent& in,uint32_t now){return in.timelineValid&&uint32_t(now-in.receivedAt)<=250;}
bool MotionMissingDrive(const MotionIntent& in){return in.driveDependencySequence&&!in.drive.valid;}
void MotionDeriveVelocity(MotionIntent& next,const MotionIntent& previous){
    next.velocityValid=false;memset(next.velocity,0,sizeof(next.velocity));
    if(!(next.desired.epoch==previous.desired.epoch)||next.desired.incarnation!=previous.desired.incarnation)return;
    const auto delta=uint32_t(next.desired.sampleTimeMs-previous.desired.sampleTimeMs);
    if(!delta){
        if(npc_position::Distance(next.desired.root,previous.desired.root)<.001f){next.velocityValid=previous.velocityValid;memcpy(next.velocity,previous.velocity,12);}return;
    }
    // Source time, never arrival spacing. A long gap or a position discontinuity
    // is not a measured velocity and must not become feed-forward motion.
    if(delta<40||delta>250)return;
    for(unsigned axis=0;axis<3;++axis)next.velocity[axis]=(next.desired.root[axis]-previous.desired.root[axis])*(1000.0f/float(delta));
    const float horizontal=std::hypot(next.velocity[0],next.velocity[2]);
    if(!npc_position::ValidVector(next.velocity)||horizontal>12.0f){memset(next.velocity,0,12);return;}
    next.velocityValid=std::fabs(next.velocity[1])<=3.f;
    next.trajectorySupported=next.velocityValid;
}
void MotionTarget(MotionRuntime& r,const MotionIntent& in,uint32_t now){
    memcpy(r.row.target,in.desired.root,12);r.row.velocityValid=in.velocityValid;memcpy(r.row.sourceVelocity,in.velocity,12);
    // Bounded between-packet prediction. This does not estimate network transit
    // time and is not a claim of a synchronized host/client clock mapping.
    r.row.presentationTimeMs=in.presentationTime;r.row.interpolated=in.interpolated;r.row.extrapolationMs=in.extrapolationMs;
    r.row.targetYaw=in.desired.yaw;r.row.targetYawValid=in.desired.yawValid;
    r.row.predictionMs=!motionPlaybackDelayMs&&in.velocityValid?(std::min)(uint32_t(now-in.receivedAt),100u):0;
    r.row.target[0]+=in.velocity[0]*(r.row.predictionMs*.001f);
    r.row.target[2]+=in.velocity[2]*(r.row.predictionMs*.001f);
}
void MotionDesiredHorizontal(const MotionRuntime& r,const MotionIntent& in,float& x,float& z){
    const float gain=r.handoff.CorrectionGain(motionNow());
    x=(in.velocityValid?in.velocity[0]:0.0f)+gain*(r.row.target[0]-r.row.root[0]);
    z=(in.velocityValid?in.velocity[2]:0.0f)+gain*(r.row.target[2]-r.row.root[2]);
    const float speed=std::hypot(x,z);
    // Explicit ordinary-ground-motion admission envelope, not recovered Alien
    // tuning. Keep the native speed/animation policy; controller collision and
    // vertical velocity remain native. Traversal requires a separate owner.
    if(speed>12.0f){x*=12.0f/speed;z*=12.0f/speed;}
}
bool MotionHandoffCommandRemainder(const MotionRuntime&,const MotionIntent&);
AlienMotionHandoff::Decision MotionSelectHandoff(MotionRuntime& r,const MotionIntent& in,uint32_t now){
    const bool drive=r.handoffDrive.valid&&in.drive.valid&&
        r.handoffDrive.sample.segment==in.drive.sample.segment&&
        int32_t(in.drive.time-r.handoffDrive.time)>=0&&uint32_t(in.drive.time-r.handoffDrive.time)<=500;
    const auto selected=r.handoff.Select(in.desired,r.owner.actor.generation,now,in.receivedAt,in.velocityValid,in.velocity,r.row.root,r.row.rootPhysicsError,
        drive,drive?in.drive.sample.displacement-r.handoffDrive.sample.displacement:0);
    // An activity boundary deliberately has no interpolated velocity. That
    // cannot revoke an already-returned command's capped remainder. The new
    // exact hidden owner may submit that same bounded work through the normal
    // controller; original return and physical readback still finish it.
    if(selected==AlienMotionHandoff::Decision::Wait&&MotionHandoffCommandRemainder(r,in)){
        r.handoff.state="native_follow_command_remainder";return AlienMotionHandoff::Decision::Following;
    }
    return selected;
}
void MotionPinCommandAnchor(MotionRuntime& r,const npc_position::State& source,const alien_drive::Selected& drive){
    r.commandAnchorValid=npc_position::Valid(source)&&drive.valid&&!drive.interpolated&&alien_drive::Valid(drive.sample)&&
        source.epoch==r.owner.binding.epoch&&source.incarnation==r.owner.binding.incarnation&&
        npc_position::SamePath(source.path,r.owner.actor.path)&&int32_t(source.sampleTimeMs-drive.time)>=0&&
        uint32_t(source.sampleTimeMs-drive.time)<=250&&r.driveCursor.primed&&r.driveCursor.segment==drive.sample.segment;
    if(r.commandAnchorValid){r.commandAnchorSource=source;r.commandAnchorDrive=drive;}
}
bool MotionCommandPhase(const MotionRuntime& r,const MotionIntent& in){
    return r.baseline&&!r.verifying&&!r.correctionPending&&!r.fault&&!in.close&&r.gate&&
        MotionFresh(in,motionNow())&&in.desired.health&&!in.desired.paired&&in.activityValid&&
        MotionModeSupported(in)&&in.trajectorySupported&&!r.traversalDraining&&!r.speedOwned&&
        alien_activity::SameAction(r.activity,in.activity)&&MotionActivityDefinition(r.activity,in.activity)&&
        r.activityMode==in.sourceMode&&MotionActivityOwner(r)&&MotionVelocityGuard(r.owner)&&
        !NpcPairedNativeOwned(r.owner.actor)&&!PlayerHidingKillNativeOwns(r.owner.actor);
}
bool MotionCommandSelection(const MotionIntent& in){
    return in.drive.valid&&alien_drive::Valid(in.drive.sample)&&!in.extrapolationMs&&
        int32_t(in.desired.sampleTimeMs-in.drive.time)>=0&&uint32_t(in.desired.sampleTimeMs-in.drive.time)<=250;
}
void MotionQueueCommand(MotionRuntime& r,const MotionIntent& in){
    if(r.commandAnchorValid&&in.drive.valid&&(in.drive.sample.segment!=r.commandAnchorDrive.sample.segment||
       (r.driveCursor.primed&&int32_t(in.drive.time-r.driveCursor.time)>250)))r.commandAnchorValid=false;
    if(!MotionCommandPhase(r,in)||!MotionCommandSelection(in))return;
    // Offer records authentic source work; only the final original native
    // velocity return can Accept it. Repeated scheduling cannot renew a debt.
    double ignored=0;r.driveCursor.Offer(in.drive,motionNow(),ignored);
    if(r.driveCursor.failed)MotionFault(r,r.driveCursor.reason);
}
bool MotionCommandAdmission(const MotionRuntime& r,const MotionIntent& in,bool handoffRemainder=false){
    if(!r.commandAnchorValid||(r.handoff.pinned&&!handoffRemainder)||!MotionCommandPhase(r,in)||!MotionCommandSelection(in)||
       !r.driveCursor.primed||r.driveCursor.failed||!r.driveCursor.count||
       r.driveCursor.segment!=r.commandAnchorDrive.sample.segment||r.driveCursor.segment!=in.drive.sample.segment||
       r.driveCursor.time!=in.drive.time||r.driveCursor.displacement!=in.drive.sample.displacement||
       uint32_t(motionNow()-r.driveCursor.pending[0].queuedAt)>250||
       r.row.rootPhysicsError>.10f||r.row.error>FollowingCorrectionMetres)return false;
    const auto& anchor=r.commandAnchorSource;
    if(anchor.epoch!=in.desired.epoch||anchor.incarnation!=in.desired.incarnation||
       !npc_position::SamePath(anchor.path,in.desired.path)||int32_t(in.drive.time-r.commandAnchorDrive.time)<0)return false;
    const double advance=in.drive.sample.displacement-r.commandAnchorDrive.sample.displacement;
    if(std::fabs((double(in.desired.root[1])-anchor.root[1])-advance)>.35)return false;
    // Remove only unaccepted authentic command, with its sign. Credit never
    // means world travel: any accepted-but-blocked movement remains in this
    // residual. Raw error and the .25m convergence test stay unchanged.
    const double unpaid=r.driveCursor.Debt();
    if(!std::isfinite(unpaid)||std::fabs(unpaid)<=AlienDriveLedger::CommandEpsilon)return false;
    const double x=double(r.row.target[0])-r.row.root[0],z=double(r.row.target[2])-r.row.root[2];
    const double y=(double(r.row.target[1])-r.row.root[1])-unpaid;
    return std::isfinite(y)&&std::sqrt(x*x+y*y+z*z)<=.75;
}
bool MotionHandoffCommandRemainder(const MotionRuntime& r,const MotionIntent& in){
    const auto& h=r.handoff;const auto now=motionNow();
    if(!h.pinned||!h.verified||!h.active||h.used||h.failed||in.velocityValid||
       !MotionHidden(in.activity)||in.interpolated||in.extrapolationMs||r.row.predictionMs||
       uint32_t(now-h.verifiedAt)>250||uint32_t(now-h.correctedAt)>500||
       h.generation!=r.owner.actor.generation||h.origin.epoch!=in.desired.epoch||
       h.origin.incarnation!=in.desired.incarnation||!npc_position::SamePath(h.origin.path,in.desired.path)||
       int32_t(in.desired.sampleTimeMs-h.origin.sampleTimeMs)<=0||uint32_t(in.desired.sampleTimeMs-h.origin.sampleTimeMs)>500||
       !r.handoffDrive.valid||!in.drive.valid||r.handoffDrive.sample.segment!=in.drive.sample.segment||
       !r.driveCursor.returned||!r.driveCursor.count||!r.driveCursor.pending[0].attempted||
       !npc_position::ValidVector(in.velocity)||in.velocity[0]||in.velocity[1]||in.velocity[2])return false;
    return MotionCommandAdmission(r,in,true);
}
void MotionApplied(MotionRuntime& r,uint32_t sequence){
    r.row.applied=true;if(!r.haveAppliedSequence||sequence!=r.lastAppliedSequence){++r.row.appliedSamples;r.lastAppliedSequence=sequence;r.haveAppliedSequence=true;}
}
void MotionPublishApplication(MotionRuntime& r,const npc_position::State& source,uint32_t receivedAt,
    uint32_t inputAt,uint32_t returnedAt,uint64_t token,bool baseline,
    uint32_t sourceRevision,uint8_t sourceType,uint8_t flags,uint32_t sourceMode,uint32_t nativeRevision){
    auto& a=r.application;a={};a.valid=true;a.baseline=baseline;a.token=token;
    a.source=source;a.receivedAt=receivedAt;a.inputAt=inputAt;a.returnedAt=returnedAt;a.readbackAt=motionNow();
    a.sourceActionRevision=sourceRevision;a.sourceActionType=sourceType;a.sourceHiddenFlags=flags;
    a.sourceMode=sourceMode;a.nativeActionRevision=nativeRevision;
    memcpy(a.root,r.row.root,12);memcpy(a.physics,r.row.physics,12);
    a.bodyYaw=r.row.bodyYaw;a.yawReadbackValid=r.row.yawReadbackValid;
    MotionApplied(r,source.sequence);
}
bool MotionActivityCall(MotionActionTransition fn,uintptr_t object){__try{if(!fn)return false;fn(reinterpret_cast<void*>(object));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionHiddenCall(uintptr_t body,bool value){__try{if(!motionHiddenSet)return false;motionHiddenSet(reinterpret_cast<void*>(body),value);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool DriveOrdinaryAction(uintptr_t body);
bool MotionRequestsEmpty(uintptr_t body){
    for(const auto offset:{4u,16u}){uint32_t list[2]{},head=0;
        if(!MotionCopy(body+0x2CD0+offset,list,sizeof(list))||!list[0]||list[1]||
           !MotionCopy(list[0],&head,4)||head!=list[0])return false;}
    return true;
}
bool MotionActivityCurrent(const MotionRuntime& r,const MotionIntent& in,bool retiring=false){
    AcquireSRWLockShared(&motionLock);const auto& s=motionSlots[0];
    const bool current=s.allocated&&s.busy&&!s.input.close&&s.serial==r.dispatchSerial&&s.runtime.owner.actor.body==r.owner.actor.body&&
        s.runtime.owner.binding.authority==r.owner.binding.authority&&s.runtime.owner.binding.self==r.owner.binding.self&&
        s.runtime.owner.binding.epoch==r.owner.binding.epoch&&s.runtime.owner.binding.incarnation==r.owner.binding.incarnation&&
        s.input.desired.sequence==in.latest.sequence&&s.input.desired.sampleTimeMs==in.latest.sampleTimeMs&&
        s.input.desired.health&&!s.input.desired.paired;
    ReleaseSRWLockShared(&motionLock);
    const auto body=r.owner.actor.body,mode=MotionWord(body+0x2CF0);
    return current&&MotionFresh(in,motionNow())&&AlienReplicaOwnerIdentity(r.owner.binding)&&MotionSame(r.owner)&&
        (MotionWord(body+0x33C)&65535)&&!(MotionWord(body+0x294)>>24)&&
        (mode==1||mode==2||(mode==5&&((r.requestType==5&&MotionOwnedRequest(r))||
            (retiring&&!r.requestType&&!r.handle.control&&MotionRetainedActivityOwner(r)&&MotionRequestsEmpty(body)))))&&
        !NpcPairedNativeOwned(r.owner.actor)&&!PlayerHidingKillNativeOwns(r.owner.actor);
}
bool MotionTargetHiddenCall(uintptr_t action,const alien_activity::Sample& source){__try{
    if(source.actionType==75){if(!motionTargetHidden)return false;motionTargetHidden(reinterpret_cast<void*>(action),source.target);}
    else if(source.actionType==76){if(!motionSweepHidden)return false;motionSweepHidden(reinterpret_cast<void*>(action),source.target,source.speedIndex);}
    else return false;return true;
}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool MotionActivityPin(MotionRuntime& r,const MotionIntent& in,const alien_activity::Sample& native){
    r.activity=in.activity;r.activityValid=true;r.hidden77Owned=MotionHidden(in.activity);r.activityMode=in.sourceMode;
    r.activityAction=MotionWord(r.owner.actor.body+0x36C);MotionCopy(r.activityAction+0x19,&r.activitySerial,1);
    if(!AlienLifecycleNativeActionRevision(r.owner.actor,r.activityAction,r.activityNativeRevision)){MotionFault(r,"native_activity_incarnation_receipt_missing");return false;}
    r.scriptedOwned=in.activity.actionType==18;
    r.nativeActivity=native;r.nativeActivity.sourceMs=motionNow();r.nativeActivity.actionRevision=r.activityNativeRevision;
    r.activityReadbackValid=true;r.activityTransition=r.activityCancelled=false;return true;
}
// A native action change is not a physical discontinuity. Preserve the exact
// already-pinned full-command cursor while retiring only this request. The
// same actor's presentation clock also survives successful native retirement;
// real neutral input phases discard paused intervals. Neither clock survives
// a failed transition, authority/lifetime loss or stale source lease.
bool MotionStopForActivity(MotionRuntime& r,const MotionIntent& in){const auto cursor=r.driveCursor;const bool pinned=r.driveBaselinePinned;
    const auto clock=r.velocityClock;
    const bool keepClock=clock.primed&&clock.epoch==in.desired.epoch&&clock.incarnation==in.desired.incarnation&&
        clock.generation==r.owner.actor.generation&&MotionActivityCurrent(r,in,true);
    if(r.activityValid&&((r.hidden77Owned&&alien_activity::Targeted(r.activity))||r.scriptedOwned)){
        // Native319EC4/62455 cancel the exact75/76 action through VT34 before
        // its next full transition, including navigation75 without a type5
        // request. Stop283DB0 alone leaves action+8 unfinished
        // and287AF0 vetoes mode5 exit indefinitely. Preserve the complete
        // original cancellation; never assign action flags or Character mode.
        if(!MotionRetainedActivityOwner(r)||
           MotionWord(MotionWord(r.activityAction)+0x34)!=motionBase+0x16E0){
            MotionFault(r,"native_activity_cancel_owner_lost");return false;}
        const auto action=r.activityAction,revision=r.activityNativeRevision;uint32_t after=0;uint8_t flags=0;
        // A stale hold may already have retired our request. The exact action
        // remains ours, and the cancellation receipt outlives request release
        // until the original manager update admits the next action. Never
        // repeat cancellation while waiting for that native continuation.
        if(!r.activityCancelled&&(!MotionActivityCurrent(r,in,true)||
           !MotionActivityCall(motionCancelActivity,action)||!MotionActivityCurrent(r,in,true))){
            MotionFault(r,"native_activity_cancel_readback_failed");return false;}
        if(!MotionRetainedActivityOwner(r)||
           MotionWord(r.owner.actor.body+0x36C)!=action||
           !AlienLifecycleNativeActionRevision(r.owner.actor,action,after)||after!=revision||
           !MotionCopy(action+8,&flags,1)||(flags&6)!=6){
            MotionFault(r,"native_activity_cancel_readback_failed");return false;}
        r.activityCancelled=true;
    }
    if(!MotionStopOwned(r))return false;
    r.driveCursor=cursor;r.driveBaselinePinned=pinned;
    if(keepClock&&!r.fault&&MotionActivityCurrent(r,in,true))r.velocityClock=clock;
    return true;}
bool MotionActivityRequest(MotionRuntime& r,const MotionIntent& in){
    if(in.sourceMode!=5&&in.activity.actionType!=18)return !r.handle.control;
    if(r.handle.control)return r.requestType==5&&MotionOwnedRequest(r)&&
        MotionWord(r.handle.request+0x1C)==in.activity.actionType;
    r.requestType=5;
    if(!MotionCreateCall(r.owner.actor.body,r.handle,5)||!MotionOwnedRequest(r)){MotionFault(r,"activity_request_factory_failed");return false;}
    // Native313030 supplies75/76. Authored animation producer286010 uses the
    // same factory282410/submit283CE0 with selector18,+22/+18=1 before its
    // full2579F0 transition. The request keeps interruptible18 out of idle.
    // Native manager insertion/mode changes remain original.
    const uint32_t selector=in.activity.actionType;const uint8_t active=1,interrupt=selector==76?1:0;
    if(!MotionPut(r.handle.request+0x1C,selector)||!MotionPut(r.handle.request+0x21,interrupt)||
       !MotionPut(r.handle.request+0x22,active)||!MotionPut(r.handle.request+0x18,active)){
        MotionFault(r,"activity_request_description_failed");return false;}
    bool accepted=false,ok=false;
    {AlienReplicaRequestPermit permit(r.owner.binding,r.handle.request);ok=permit.Active()&&MotionSubmitCall(r.handle.request,accepted);}
    if(!ok||!accepted||!MotionActivityCurrent(r,in)){MotionFault(r,"activity_native_request_refused");return false;}
    ++r.row.submitted;return true;
}
bool MotionActionHandoffCapture(MotionRuntime& r,const MotionIntent& in,MotionActionHandoff& out){
    out={};
    // A new authored18 or hidden75/76 action can move at its first point,
    // where interpolation deliberately supplies no slope. Prove the last
    // applied hidden/authored point physically and its exact source command, then
    // permit only this successor's first original input phase.
    const bool successor=(in.activity.actionType==18&&AlienActivityDescriptorValid(in.activity.descriptor))||
        (MotionHidden(in.activity)&&alien_activity::Targeted(in.activity));
    if(!r.baseline||r.verifying||r.correctionPending||r.fault||r.handoff.pinned||r.driveReceipt.pending||
       !r.haveAppliedSequence||!r.activityValid||
       !(MotionHiddenOwner(r)||MotionScriptedOwner(r)||MotionCancelledScriptedOwner(r))||!in.activityValid||!successor||
       !MotionActivityCurrent(r,in)||!MotionFresh(in,motionNow())||!MotionCommandSelection(in)||
       in.drive.interpolated||!r.driveCursor.primed||r.driveCursor.count||r.driveCursor.failed||
       !r.velocityClock.primed||in.extrapolationMs||r.row.predictionMs||!MotionMeasure(r)||r.row.rootPhysicsError>.10f)return false;
    MotionActionHandoff proof;
    AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];
    if(slot.allocated&&slot.busy&&slot.serial==r.dispatchSerial){
        for(unsigned i=1;i<slot.activityCount;++i){const auto& a=slot.activities[i-1];const auto& b=slot.activities[i];
            if(!(MotionHidden(a.sample)||(a.sample.actionType==18&&AlienActivityDescriptorValid(a.sample.descriptor)))||
               !alien_activity::SameAction(a.sample,r.activity)||
               !alien_activity::SameAction(b.sample,in.activity)||b.sample.sourceMs!=in.desired.sampleTimeMs||
               b.motion.sequence!=in.desired.sequence||a.motion.sequence!=r.lastAppliedSequence)continue;
            proof.before=a.motion;proof.after=b.motion;proof.driveBefore=MotionRowDrive(slot,a,motionNow());break;
        }
    }
    ReleaseSRWLockShared(&motionLock);
    const auto elapsed=uint32_t(proof.after.sampleTimeMs-proof.before.sampleTimeMs);
    const auto& prior=proof.driveBefore;
    if(!npc_position::Valid(proof.before)||!npc_position::Valid(proof.after)||!elapsed||elapsed>250||
       uint32_t(motionNow()-proof.before.sampleTimeMs)>250||!proof.before.health||proof.before.paired||
       proof.before.epoch!=r.owner.binding.epoch||proof.before.incarnation!=r.owner.binding.incarnation||
       !npc_position::SamePath(proof.before.path,r.owner.actor.path)||proof.after.epoch!=proof.before.epoch||
       proof.after.incarnation!=proof.before.incarnation||!npc_position::SamePath(proof.after.path,proof.before.path)||
       npc_position::Distance(proof.before.root,r.row.root)>.75f||!prior.valid||prior.interpolated||
       prior.sample.segment!=in.drive.sample.segment||r.driveCursor.segment!=prior.sample.segment||
       r.driveCursor.time!=prior.time||r.driveCursor.displacement!=prior.sample.displacement||
       r.velocityClock.epoch!=proof.before.epoch||r.velocityClock.incarnation!=proof.before.incarnation||
       r.velocityClock.generation!=r.owner.actor.generation||
       std::hypot(proof.after.root[0]-proof.before.root[0],proof.after.root[2]-proof.before.root[2])>12.f*(elapsed*.001f)+.001f||
       std::fabs((double(proof.after.root[1])-proof.before.root[1])-(in.drive.sample.displacement-prior.sample.displacement))>.35)return false;
    proof.pending=true;proof.serial=r.dispatchSerial;proof.body=r.owner.actor.body;
    proof.id=r.owner.actor.id;proof.generation=r.owner.actor.generation;
    proof.oldNativeRevision=r.activityNativeRevision;proof.sourceRevision=in.activity.actionRevision;
    proof.sourceType=in.activity.actionType;
    proof.previousClock=r.velocityClock.previousMs;proof.driveAfter=in.drive;
    memcpy(proof.root,r.row.root,12);memcpy(proof.physics,r.row.physics,12);out=proof;return true;
}
bool MotionActionHandoffAllows(const MotionRuntime& r,const MotionIntent& in){
    const auto& p=r.actionHandoff;const auto& s=in.desired;const auto now=motionNow();
    if(!p.pending||p.serial!=r.dispatchSerial||p.body!=r.owner.actor.body||p.id!=r.owner.actor.id||
       p.generation!=r.owner.actor.generation||p.action!=r.activityAction||p.nativeRevision!=r.activityNativeRevision||
       p.oldNativeRevision==p.nativeRevision||p.sourceRevision!=in.activity.actionRevision||p.sourceType!=in.activity.actionType||
       !MotionCommandPhase(r,in)||!MotionCommandSelection(in)||!MotionActivityOwner(r)||r.handoff.pinned||
       in.drive.interpolated||in.extrapolationMs||r.row.predictionMs||r.row.rootPhysicsError>.10f||
       r.row.error>FollowingCorrectionMetres||!r.velocityClock.primed||r.velocityClock.previousMs!=p.previousClock||
       r.velocityClock.epoch!=s.epoch||r.velocityClock.incarnation!=s.incarnation||r.velocityClock.generation!=p.generation||
       uint32_t(now-p.before.sampleTimeMs)>250||uint32_t(now-p.after.sampleTimeMs)>250||
       memcmp(p.root,r.row.root,12)||memcmp(p.physics,r.row.physics,12)||
       s.epoch!=p.after.epoch||s.incarnation!=p.after.incarnation||!npc_position::SamePath(s.path,p.after.path)||
       s.sequence!=p.after.sequence||s.sampleTimeMs!=p.after.sampleTimeMs||memcmp(s.root,p.after.root,12)||
       in.drive.time!=p.driveAfter.time||!alien_drive::Same(in.drive.sample,p.driveAfter.sample)||
       !r.driveCursor.primed||r.driveCursor.failed||r.driveCursor.segment!=in.drive.sample.segment||
       r.driveCursor.time!=in.drive.time||r.driveCursor.displacement!=in.drive.sample.displacement)return false;
    // This grants dispatch, never accepted-command or world-travel credit.
    // No earlier debt existed at capture: only this successor's authentic
    // interval can be outstanding, under its original queue deadline.
    const double delta=p.driveAfter.sample.displacement-p.driveBefore.sample.displacement;
    if(std::fabs(delta)<=AlienDriveLedger::CommandEpsilon)return !r.driveCursor.count;
    return r.driveCursor.count==1&&!r.driveCursor.pending[0].attempted&&
        r.driveCursor.pending[0].sourceMs==in.drive.time&&uint32_t(now-r.driveCursor.pending[0].queuedAt)<=250&&
        std::fabs(r.driveCursor.Debt()-delta)<=AlienDriveLedger::CommandEpsilon;
}
bool MotionScriptedVisibility(MotionRuntime& r,const MotionIntent& in){
    alien_activity::Sample native;
    if(!MotionScriptedOwner(r)||!MotionActivityCurrent(r,in)||!MotionFresh(in,motionNow())||
       !MotionNativeActivity(r.owner.actor.body,native))return false;
    if(!MotionVisible(in.activity)||MotionVisible(native))return true;
    // Original authored18 update256BE0 calls38B140(false) at256C20.
    // Apply that same visibility operation when the exact host18 is already
    // visible. Keep its action, descriptor, manager request and physics policy;
    // the ordinary hidden-exit/idle transition would destroy this animation.
    if(native.actionType!=18||!native.hiddenBody||!native.hiddenMode||native.hidden77)return false;
    ++r.activityExitCalls;
    return MotionHiddenCall(r.owner.actor.body,false)&&MotionActivityCurrent(r,in)&&MotionScriptedOwner(r)&&
        MotionNativeActivity(r.owner.actor.body,native)&&native.actionType==18&&MotionVisible(native)&&!native.hidden77;
}
bool MotionActivity(MotionRuntime& r,const MotionIntent& in){
    r.activityReadbackValid=false;
    if(!in.activityValid){MotionStopOwned(r);MotionHold(r,"awaiting_exact_native_activity");return false;}
    alien_activity::Sample native;
    if(!MotionNativeActivity(r.owner.actor.body,native)){MotionFault(r,"native_activity_identity_unreadable");return false;}
    native.sourceMs=motionNow();r.nativeActivity=native;r.activityReadbackValid=true;
    const auto body=r.owner.actor.body;
    const bool hidden=MotionHidden(in.activity),targeted=hidden&&alien_activity::Targeted(in.activity),visible=MotionVisibleInput(in.activity);
    const bool scripted=in.activity.actionType==18&&AlienActivityDescriptorValid(in.activity.descriptor)&&(in.sourceMode==1||in.sourceMode==2);
    if(!hidden&&!visible&&!scripted){MotionStopOwned(r);MotionHold(r,"awaiting_supported_native_activity");return false;}
    if(scripted&&r.activityValid&&alien_activity::SameAction(r.activity,in.activity)&&MotionScriptedOwner(r)){
        if(!MotionScriptedVisibility(r,in)){MotionFault(r,"native_scripted_visibility_readback_failed");return false;}
        r.activity=in.activity;r.nativeActivity.actionRevision=r.activityNativeRevision;return true;
    }
    if(hidden&&r.activityValid&&r.activity.actionRevision==in.activity.actionRevision&&r.activityMode==in.sourceMode&&
       MotionActivityDefinition(r.activity,in.activity)){
        if(MotionHiddenOwner(r)){r.activity=in.activity;r.nativeActivity.actionRevision=r.activityNativeRevision;return true;}
        uint8_t serial=0;uint32_t revision=0;
        const bool incarnation=r.activityAction&&MotionWord(body+0x36C)==r.activityAction&&MotionCopy(r.activityAction+0x19,&serial,1)&&
           serial==r.activitySerial&&AlienLifecycleNativeActionRevision(r.owner.actor,r.activityAction,revision)&&revision==r.activityNativeRevision&&
           MotionActivityDefinition(in.activity,native);
        if(incarnation&&r.requestType==5&&MotionOwnedRequest(r)&&MotionWord(r.handle.request+0xC)==1){
            if(uint32_t(motionNow()-r.activityAt)>250){MotionFault(r,"native_activity_request_attachment_expired");return false;}
            r.row.held=true;r.row.state="awaiting_native_activity_request_attachment";return false;}
        MotionFault(r,incarnation?"native_activity_request_lost_before_host":"native_activity_incarnation_lost_before_host");return false;
    }
    // An issued fixed-point operation completes before a different source
    // activity can construct/cancel its native action. Neutral input retains
    // the old exact owner during this bounded, immutable receipt interval.
    if(r.verifying){r.row.state="native_activity_waiting_baseline_receipt";return false;}
    if(visible&&MotionVisible(native)&&!MotionHidden(r.activity)&&native.actionType!=77&&
       !alien_activity::Targeted(native)&&native.actionType!=18){
        r.activity=in.activity;r.activityMode=in.sourceMode;r.activityValid=true;r.hidden77Owned=r.activityTransition=r.scriptedOwned=false;return true;
    }
    MotionActionHandoff handoff;MotionActionHandoffCapture(r,in,handoff);
    r.row.held=true;r.row.state="native_activity_waiting_prior_request";r.activityTransition=true;
    if(!MotionStopForActivity(r,in))return false;
    if(!MotionNativeActivity(body,native)){MotionFault(r,"native_activity_changed_during_request_drain");return false;}
    const auto action=MotionWord(body+0x36C);
    if(r.traversalDraining||r.speedOwned||NpcPairedNativeOwned(r.owner.actor)||PlayerHidingKillNativeOwns(r.owner.actor)||
       (!MotionLiving(r.owner)&&!MotionCancelledScriptedOwner(r))||
       (!MotionHidden(native)&&!DriveOrdinaryAction(body)&&!MotionScriptedOwner(r)&&!MotionCancelledScriptedOwner(r))){MotionHold(r,"native_activity_waiting_owner");return false;}
    const auto condition=MotionWord(body+0x31C);uint8_t special=0;
    if(condition&&(!MotionCopy(condition+0x48,&special,1)||special)){MotionHold(r,"native_activity_waiting_special_condition");return false;}
    if(!MotionActivityCurrent(r,in))return false;
    r.activityTransition=true;r.activityAt=motionNow();bool ok=false;
    if(r.scriptedOwned&&!scripted)AlienActivityAnimationRetire();
    if(scripted){
        if(!MotionActivityRequest(r,in))return false;
        ++r.activityEnterCalls;ok=AlienActivityAnimationApply(r.owner.binding,in.activity.actionRevision,in.activity.descriptor);
    }else if(targeted){
        //76's director submits5 before its full native transition;75's
        // director submits afterward. Hidden navigation's mode2 uses the same
        // complete75 transition with no manufactured mode5 request.
        if(in.activity.actionType==76&&!MotionActivityRequest(r,in))return false;
        if(!MotionActivityCurrent(r,in))return false;
        ++r.activityEnterCalls;ok=MotionTargetHiddenCall(action,in.activity);
        if(ok&&MotionActivityCurrent(r,in)&&in.activity.actionType==75)ok=MotionActivityRequest(r,in);
    }else if(hidden){
        // Initial exact77 is adopted; a later source transition invokes its
        // native complete transition, including previous action destruction.
        ok=MotionHidden77(native)&&!r.activityValid;
        if(!ok){++r.activityEnterCalls;ok=MotionActivityCall(motionEnterHidden,action);}
    }else{
        ++r.activityExitCalls;
        ok=MotionHiddenCall(body,false)&&MotionActivityCurrent(r,in)&&MotionWord(body+0x36C)==action&&
            MotionActivityCall(motionLeaveHidden,body)&&MotionActivityCurrent(r,in)&&
            MotionWord(body+0x36C)==action&&MotionActivityCall(motionIdleTransition,action);
    }
    if(!ok||!MotionActivityCurrent(r,in)||!MotionNativeActivity(body,native)||
       (scripted?(native.actionType!=18||!AlienActivityAnimationMatches(r.owner.binding,in.activity.actionRevision)):
        hidden?!MotionActivityDefinition(in.activity,native):(!MotionVisible(native)||native.actionType!=1||MotionWord(MotionWord(body+0x36C))!=motionBase+0xEAD858))){
        MotionFault(r,"native_activity_transition_readback_failed");return false;
    }
    if(!MotionActivityPin(r,in,native))return false;++r.activityVerified;
    if(scripted&&!MotionScriptedVisibility(r,in)){MotionFault(r,"native_scripted_visibility_readback_failed");return false;}
    if(handoff.pending&&r.activityNativeRevision!=handoff.oldNativeRevision&&r.velocityClock.primed&&
       r.velocityClock.previousMs==handoff.previousClock&&MotionMeasure(r)&&
       !memcmp(handoff.root,r.row.root,12)&&!memcmp(handoff.physics,r.row.physics,12)){
        handoff.action=r.activityAction;handoff.nativeRevision=r.activityNativeRevision;r.actionHandoff=handoff;
    }
    if(!scripted)AlienActivityAnimationBusy(); // releases only after the original old18 destructor receipt
    if(in.sourceMode==5&&!MotionHiddenOwner(r)){r.row.held=true;r.row.state="awaiting_native_activity_request_attachment";return false;}
    return true;
}
bool MotionStopSteering(MotionRuntime& r){return r.requestType==5&&MotionActivityOwner(r)?true:MotionStopOwned(r);}
bool MotionCancelAnimationForClose(MotionRuntime& r){
    uintptr_t action=0;uint32_t revision=0,after=0;uint8_t flags=0;
    if(!AlienActivityAnimationRetirementTarget(r.owner.binding,action,revision))return true;
    if(MotionWord(r.owner.actor.body+0x36C)!=action||MotionWord(action)!=motionBase+0xEADB58||
       MotionWord(motionBase+0xEADB58+0x34)!=motionBase+0x16E0||!MotionCopy(action+8,&flags,1)){
        MotionFault(r,"closing_native_animation_cancel_identity_changed");return false;}
    // Authored286010 uses the original action VT34 before its next complete
    // transition. This also unblocks mode5's original287AF0 exit guard.
    if((flags&6)!=6&&!MotionActivityCall(motionCancelActivity,action)){
        MotionFault(r,"closing_native_animation_cancel_failed");return false;}
    if(!MotionSame(r.owner)||MotionWord(r.owner.actor.body+0x36C)!=action||
       !AlienLifecycleNativeActionRevision(r.owner.actor,action,after)||after!=revision||
       !MotionCopy(action+8,&flags,1)||(flags&6)!=6){MotionFault(r,"closing_native_animation_cancel_readback_failed");return false;}
    r.activityCancelled=true;return true;
}
void MotionStationaryHeading(MotionRuntime& r){
    // Authored ActionIdleTimeFacingTarget producer308CC0 uses factory282450,
    // request+28 radians,+30=1 (absolute heading),+2C angular tolerance, then
    // submit283CE0 and active+18=1. Dispatcher286F20 and target279A50 consume
    // these fields normally; no actor yaw/action/animation memory is written.
    if(r.handle.control&&r.requestType!=4&&!MotionStopOwned(r))return;
    if(!r.row.targetYawValid||!r.row.yawReadbackValid){
        if(!MotionStopOwned(r))return;r.row.state="following_idle_no_heading";return;
    }
    if(!motionCreateHeading){
        if(!MotionStopOwned(r))return;r.row.headingConverged=false;r.row.state="heading_unavailable";return;
    }
    if(r.handle.control){
        if(!MotionOwnedRequest(r)){MotionFault(r,"heading_handle_lifetime_lost");MotionStopOwned(r);return;}
        const auto state=MotionWord(r.handle.request+0xC);
        if(state!=1&&state!=2){if(!MotionStopOwned(r))return;}
    }
    if(!r.handle.control){
        if(r.row.headingConverged){r.row.state="following_idle_heading_verified";return;}
        r.requestType=4;
        if(!MotionCreateCall(r.owner.actor.body,r.handle,4)||!MotionOwnedRequest(r)){
            MotionFault(r,"heading_factory_failed");MotionStopOwned(r);return;
        }
        // This is a requested acceptance tolerance, not a recovered constant.
        // Native authored producers supply their own threshold in this field.
        const float tolerance=.05f;const uint32_t absolute=1;
        if(!MotionPut(r.handle.request+0x28,r.row.targetYaw)||!MotionPut(r.handle.request+0x2C,tolerance)||!MotionPut(r.handle.request+0x30,absolute)){
            MotionFault(r,"owned_heading_write_failed");MotionStopOwned(r);return;
        }
        bool accepted=false,ok=false;const auto& a=r.owner.actor;
        {AlienReplicaRequestPermit permit(r.owner.binding,r.handle.request);ok=permit.Active()&&MotionSubmitCall(r.handle.request,accepted);}
        if(!ok||!accepted){MotionFault(r,"native_heading_submission_refused");MotionStopOwned(r);return;}
        ++r.row.submitted;++r.row.headingSubmitted;const uint8_t active=1;
        if(!MotionPut(r.handle.request+0x18,active)){MotionFault(r,"heading_activation_write_failed");MotionStopOwned(r);return;}
    }else if(!MotionPut(r.handle.request+0x28,r.row.targetYaw)){
        MotionFault(r,"heading_refresh_failed");MotionStopOwned(r);return;
    }
    r.row.headingRequested=true;r.row.state="following_native_stationary_heading";
}
void MotionSchedule(MotionRuntime& r,const MotionIntent& in,bool afterRequestUpdate=false){
    const auto& a=r.owner.actor;const auto now=motionNow();
    r.row.headingRequested=false;r.row.headingConverged=false;
    if(!MotionSame(r.owner)){if(r.handle.control)++r.row.abandoned;r.handle={};r.requestType=0;r.speedOwned=false;MotionFault(r,"actor_lifetime_changed_no_native_calls");return;}
    if(in.close){
        r.birthPending=r.commandAnchorValid=false;r.driveReceipt={};r.driveCursor.Reset();
        r.handoff.Cancel();
        if(!PlayerHidingKillNativeOwns(a)&&!NpcPairedNativeOwned(a)&&!MotionCancelAnimationForClose(r))return;
        if(!MotionStopOwned(r))return;
        if(r.speedOwned){MotionHold(r,"closing_native_traversal_cleanup");return;}
        // Pair cleanup follows this movement commit and can span several
        // native phases. Keep autonomous decisions fenced until both exact
        // participants have left the native grab/break lifetime, including
        // HP0 while the original death callbacks are still releasing it.
        if(PlayerHidingKillNativeOwns(a)){
            r.correctionPending=false;r.row.active=true;
            MotionHold(r,"closing_native_hiding_kill_cleanup");return;
        }
        if(NpcPairedNativeOwned(a)){
            r.correctionPending=false;r.row.active=true;
            MotionHold(r,"closing_native_pair_cleanup");return;
        }
        // Initialization can fail after the real18 constructor but before
        // MotionActivityPin. The helper's exact construction receipt, not an
        // applied-state flag, owns that action and its retained references.
        AlienActivityAnimationRetire();
        uintptr_t cleanupAction=0;uint32_t cleanupRevision=0,revision=0;
        if(AlienActivityAnimationRetirementTarget(r.owner.binding,cleanupAction,cleanupRevision)){
            const auto condition=MotionWord(a.body+0x31C);uint8_t special=0;
            const bool ordinaryCondition=!condition||(MotionCopy(condition+0x48,&special,1)&&!special);
            const bool cancelledMode5=MotionWord(a.body+0x2CF0)==5&&r.activityCancelled&&!r.handle.control&&!r.requestType&&MotionRequestsEmpty(a.body);
            if((MotionLiving(r.owner)||cancelledMode5)&&ordinaryCondition&&MotionWord(a.body+0x36C)==cleanupAction&&
               AlienLifecycleNativeActionRevision(a,cleanupAction,revision)&&revision==cleanupRevision&&
               MotionWord(cleanupAction)==motionBase+0xEADB58){
                if(!MotionActivityCall(motionIdleTransition,cleanupAction)){MotionFault(r,"closing_native_animation_transition_failed");return;}
            }
        }
        if(AlienActivityAnimationBusy()){MotionHold(r,"closing_native_animation_cleanup");return;}
        r.scriptedOwned=false;
        r.gate=false;r.row.active=false;r.row.state="released";return;
    }
    // The authored two-command hiding kill owns the actor's root, animation
    // and heading, including its asynchronous attachment and cleanup phases.
    // Retire only this adapter's old request; never cancel the kill command.
    if(PlayerHidingKillNativeOwns(a)){
        r.commandAnchorValid=false;
        r.handoff.Cancel();
        MotionStopOwned(r);r.correctionPending=false;
        MotionHold(r,"native_hiding_kill_owns_motion");return;
    }
    if(r.fault){MotionStopOwned(r);return;}
    if(!r.driveCursor.Check(now)){MotionFault(r,r.driveCursor.reason);MotionStopOwned(r);return;}
    if(in.relocation.revision>r.relocationApplied.revision){
        r.commandAnchorValid=false;
        // This event owns the native operation independently of ordinary
        // position packets. It can establish the first exact physical state.
        r.handoff.Cancel();r.verifying=r.correctionPending=false;
        if(!MotionGate(r))return;
        if(uint32_t(now-in.relocationReceivedAt)>250){MotionFault(r,"native_relocation_dispatch_expired");MotionStopOwned(r);return;}
        // A completed source path can precede this event in the same network
        // poll. Permit only that already-owned path's matching terminal drain;
        // never start or renew a traversal ahead of a queued relocation.
        if((r.requestType==1||r.traversalDraining||r.speedOwned)&&r.traversalStarted.revision&&
           alien_traversal::SameAction(r.traversalStarted,in.traversal)&&
           in.traversal.phase==alien_traversal::Phase::Ended){
            MotionTraversal(r,in);if(r.fault)return;
        }
        if(r.requestType==1||r.traversalDraining||r.speedOwned||NpcPairedNativeOwned(a)){
            MotionHold(r,"native_relocation_waiting_activity_owner");return;
        }
        if(!MotionStopOwned(r))return;
        MotionHold(r,"awaiting_native_relocation_phase");
        r.relocationPending=int32_t(in.presentationClock-in.relocation.sourceMs)>=0;return;
    }
    if(!MotionFresh(in,now)||!in.desired.health){
        if(!in.desired.health){r.handoff.Cancel();r.commandAnchorValid=false;}
        if(!MotionFresh(in,now)&&(r.requestType==1||r.traversalDraining))MotionFault(r,"traversal_motion_source_expired");
        MotionStopOwned(r);MotionHold(r,MotionFresh(in,now)?"authoritative_death_hold":"stale_input_hold");return;
    }
    if(!MotionGate(r))return;
    if(r.birthPending){
        if(const auto refusal=MotionBirthRefusal(r)){MotionFault(r,refusal);return;}
        memcpy(r.row.target,r.birth.source.root,12);r.row.sequence=r.birth.source.sequence;
        MotionMeasure(r);r.row.held=true;r.row.state="awaiting_native_birth_controller_receipt";return;
    }
    if(MotionTraversal(r,in))return;
    if(!in.desired.paired&&r.handoff.DeadlineExpired(now)){MotionFault(r,"baseline_follow_handoff_expired");MotionStopOwned(r);return;}
    if(r.baseline&&!r.verifying&&!r.correctionPending&&!in.desired.paired&&MotionMissingDrive(in)){
        // Prediction has no native command of its own. A reordered dependency
        // or short prediction interval waits under the existing exact owner;
        // preserve any old debt and its original deadline without offering an
        // invalid sample to the ledger or executing autonomous local input.
        MotionHold(r,"awaiting_native_drive_dependency",true);return;
    }
    if(!in.desired.paired&&(!MotionModeSupported(in)||!in.trajectorySupported)){
        MotionStopOwned(r);r.correctionPending=false;MotionHold(r,"awaiting_authored_traversal_owner");return;
    }
    if(!in.desired.paired&&!MotionActivity(r,in))return;
    if(in.desired.paired&&r.baseline&&!r.verifying){
        r.commandAnchorValid=false;
        r.handoff.Cancel();
        // Native paired begin needs an established physical baseline and the
        // old steering request fully retired. A not-yet-executed correction is
        // obsolete; an already executed reset must finish its readback first.
        MotionStopOwned(r);r.correctionPending=false;MotionHold(r,"paired_action_owns_motion");return;
    }
    if(!MotionLiving(r.owner)){MotionStopOwned(r);MotionHold(r,"waiting_native_action_quiescence");return;}
    if(r.verifying){MotionMeasure(r);return;}
    // A second scheduler visit cannot replace or renew the immutable source
    // receipt already waiting for the native controller phase.
    if(r.correctionPending){r.row.state="awaiting_controller_baseline";return;}
    if(r.row.incarnation&&r.row.incarnation!=in.desired.incarnation){MotionStopOwned(r);r.baseline=r.commandAnchorValid=false;}
    r.row.held=false;r.row.sequence=in.desired.sequence;r.row.incarnation=in.desired.incarnation;
    MotionTarget(r,in,now);
    // A fixed baseline uses a real received physical point, not the delayed
    // presentation point. The presentation clock catches up while the same
    // immutable point undergoes its unchanged100ms native proof.
    if(!r.baseline){memcpy(r.row.target,in.latest.root,12);r.row.sequence=in.latest.sequence;}
    if(!MotionMeasure(r)){MotionFault(r,"position_read_failed");MotionStopOwned(r);return;}
    if(r.row.rootPhysicsError>.5f){MotionFault(r,"root_physics_diverged");MotionStopOwned(r);return;}
    MotionQueueCommand(r,in);if(r.fault)return;
    const float vertical=std::fabs(r.row.target[1]-r.row.root[1]);
    if(r.row.error>(r.baseline?FollowingCorrectionMetres:InitialBaselineMetres)){MotionStopSteering(r);MotionHold(r,"baseline_outside_correction_envelope");return;}
    const auto handoff=MotionSelectHandoff(r,in,now);
    if(handoff==AlienMotionHandoff::Decision::Expired){MotionFault(r,"baseline_follow_handoff_expired");MotionStopOwned(r);return;}
    if(handoff==AlienMotionHandoff::Decision::Wait){MotionStopSteering(r);MotionHold(r,"awaiting_exact_source_handoff",true);return;}
    const bool followingHandoff=handoff==AlienMotionHandoff::Decision::Following;
    const bool followingCommand=MotionCommandAdmission(r,in);
    const bool followingPhysical=MotionPhysicalFollowing(r,in);
    const bool followingAction=MotionActionHandoffAllows(r,in);
    if(vertical>.75f&&!followingHandoff&&!followingCommand&&!followingPhysical&&!followingAction){MotionStopSteering(r);MotionHold(r,"baseline_outside_correction_envelope");return;}
    if(!r.baseline||(r.row.error>.75f&&!followingHandoff&&!followingCommand&&!followingPhysical&&!followingAction)){
        r.physicalStep={};r.followStep={};
        if(r.driveCursor.count){MotionFault(r,"native_reset_with_unaccepted_command");return;}
        if((in.driveDependencySequence||(r.baseline&&r.driveCursor.primed))&&!in.baselineDrive.valid){r.row.state="awaiting_exact_baseline_drive_dependency";return;}
        if(!MotionStopSteering(r))return;
        if(!r.verifying&&(!r.lastCorrection||uint32_t(now-r.lastCorrection)>=1000)){
            r.correctionSource=in.latest;r.correctionReceivedAt=in.latestReceivedAt;r.correctionDrive=in.baselineDrive;
            if(in.baselineDrive.valid&&uint32_t(now-in.baselineDriveReceivedAt)>uint32_t(now-r.correctionReceivedAt))r.correctionReceivedAt=in.baselineDriveReceivedAt;
            r.correctionPending=true;
        }
        if(!r.correctionPending&&!r.verifying)MotionHold(r,"awaiting_native_correction_interval",true);
        else r.row.state=r.verifying?"verifying_native_baseline":"awaiting_controller_baseline";
        return;
    }
    if(r.verifying||r.correctionPending){MotionStopSteering(r);return;}
    if(MotionActivityOwner(r)){
        // Native backstage75/76/77 and authored18 retain their own action
        // update/lifecycle. Feed the exact host controller command under this
        // typed owner; request9/4 would supersede the wrong action.
        r.row.state=r.scriptedOwned?"following_native_animation_movement":"following_native_hidden_movement";
        return;
    }
    const float dx=r.row.target[0]-r.row.root[0],dz=r.row.target[2]-r.row.root[2];const float horizontal=std::sqrt(dx*dx+dz*dz);
    const bool hostMoving=in.velocityValid&&std::hypot(in.velocity[0],in.velocity[2])>.05f;
    // Reaching one moving sample is not an authoritative stop. Retaining the
    // same request avoids stop/deceleration/restart at every packet boundary.
    const bool verticalDrive=in.drive.valid&&(std::fabs(in.velocity[1])>.05f||r.driveCursor.count);
    if(horizontal<=.10f&&!hostMoving&&!verticalDrive){MotionStationaryHeading(r);return;}
    // A single lease switches from native turn to movement only after the old
    // request's exact native cancel/release. It never owns both concurrently.
    if(r.handle.control&&r.requestType!=9&&!MotionStopOwned(r))return;
    if(MotionWord(r.owner.steering+0x190)!=0||MotionWord(r.owner.steering+0x194)>3){
        MotionStopOwned(r);MotionFault(r,"steering_ownership_changed");return;
    }
    float desiredX=0,desiredZ=0;MotionDesiredHorizontal(r,in,desiredX,desiredZ);
    const float yaw=std::atan2(desiredX,desiredZ);
    if(r.movementRenewalPending){
        if(uint32_t(now-r.movementRenewalAt)>250){MotionFault(r,"native_movement_renewal_phase_expired");return;}
        if(!afterRequestUpdate){r.row.state="awaiting_native_movement_renewal_phase";return;}
        r.movementRenewalPending=false;
    }
    if(r.handle.control){
        const auto state=MotionWord(r.handle.request+0xC);
        if(!MotionOwnedRequest(r)){MotionStopOwned(r);return;}
        if(state!=1&&state!=2){
            // Retire the exact completed9 now, but create its successor only
            // after the original288510 request-manager update returns.206's
            // immediate replacement enters input already terminal(state3),
            // repeatedly stalls and forces corrections. A factory/submit
            // return is not proof that the native manager accepted ownership.
            const auto clock=r.velocityClock;const auto physical=r.followStep;
            if(!MotionStopOwned(r))return;
            r.velocityClock=clock;r.followStep=physical;
            // The existing input guard rechecks the old physical/action proof
            // against the new actual action. A changed constructor or root
            // cannot borrow it, and no old controller interval is replayed.
            if(!afterRequestUpdate){r.movementRenewalPending=true;r.movementRenewalAt=now;
                r.row.state="awaiting_native_movement_renewal_phase";return;}
            // If this exact request completed inside the original manager,
            // that required phase has already returned. Create below now;
            // waiting for another full manager pass would add a neutral gap.
        }
    }
    if(!r.handle.control){
        // MotionLiving admits idle/decelerating modes 1/2; the gate already
        // proves no competing movement request. Type9's native predicate
        // AA70F0 returns true. Let the real manager accept/refuse this request
        // instead of waiting for animation mode1 as the old diagnostic did.
        r.requestType=9;
        if(!MotionCreateCall(a.body,r.handle,9)||!MotionOwnedRequest(r)){MotionFault(r,"movement_factory_failed");MotionStopOwned(r);return;}
        // E580 proves this request's Alien consumer. Do not guess a speed
        // enum from metres/second: preserve this actor's native speed policy.
        const float one=1.0f,distance=.8f;const uint8_t refresh=1;
        if(!MotionPut(r.handle.request+0x1C,yaw)||!MotionPut(r.handle.request+0x20,one)||!MotionPut(r.handle.request+0x24,distance)||!MotionPut(r.handle.request+0x34,refresh)){
            MotionFault(r,"owned_request_write_failed");MotionStopOwned(r);return;
        }
        bool accepted=false,ok=false;
        {AlienReplicaRequestPermit permit(r.owner.binding,r.handle.request);ok=permit.Active()&&MotionSubmitCall(r.handle.request,accepted);}
        if(!ok||!accepted){MotionFault(r,"native_movement_submission_refused");MotionStopOwned(r);return;}
        ++r.row.submitted;if(!MotionPut(r.handle.request+0x18,refresh)){MotionFault(r,"request_activation_write_failed");MotionStopOwned(r);return;}
        if(followingHandoff)++r.handoff.nativeRequests;
    }else{
        const uint8_t refresh=1;if(!MotionPut(r.handle.request+0x1C,yaw)||!MotionPut(r.handle.request+0x34,refresh)){MotionFault(r,"steering_refresh_failed");MotionStopOwned(r);return;}
    }
    r.row.state=followingHandoff?"following_native_baseline_handoff":"following_native_movement";
}
void MotionPhysics(MotionRuntime& r,const MotionIntent& in){
    const auto& a=r.owner.actor;const auto now=motionNow();
    if(!MotionSame(r.owner)){if(r.handle.control)++r.row.abandoned;r.handle={};r.speedOwned=false;r.row.active=false;MotionFault(r,"actor_lifetime_changed_no_native_calls");return;}
    // A released/expired command must not freeze diagnostic readback. Continue
    // observing coast, collision and falling while all mutation guards hold.
    if(!MotionMeasure(r)){if(!r.fault)MotionFault(r,"physics_read_failed");return;}
    if(in.relocation.revision>r.relocationApplied.revision){
        if(in.close||r.fault)return;
        if(uint32_t(now-in.relocationReceivedAt)>250){MotionFault(r,"native_relocation_dispatch_expired");return;}
        if(!r.relocationPending)return;
        if(!r.gate||!AlienReplicaOwnerIdentity(r.owner.binding)||r.handle.control||r.requestType||r.traversalDraining||r.speedOwned||
           PlayerHidingKillNativeOwns(a)||NpcPairedNativeOwned(a)||!MotionResetGuard(r.owner)){
            MotionFault(r,"native_relocation_owner_or_phase_changed");return;
        }
        const auto& e=in.relocation;
        const float limit=r.baseline?.75f:InitialBaselineMetres;
        if(npc_position::Distance(e.origin,r.row.root)>limit||std::fabs(e.origin[1]-r.row.root[1])>.75f||r.row.rootPhysicsError>.10f){
            MotionFault(r,"native_relocation_origin_not_matched");return;
        }
        alignas(16) float target[4]={e.target[0],e.target[1],e.target[2],0};r.relocationPending=false;
        if(!MotionResetCall(a.entry,target)||!MotionSame(r.owner)||!MotionMeasure(r)||
           npc_position::Distance(e.target,r.row.root)>.10f||npc_position::Distance(e.target,r.row.physics)>.10f){
            MotionFault(r,"native_relocation_readback_failed_no_retry");return;
        }
        // Native14C0(root=Character+70,yaw),RET4 normalizes and stores its
        // +104 field: Character+174. The existing scoped hook delegates this
        // explicit call to the original; no action or raw yaw write is used.
        if(e.yawValid){
            float yaw=0;
            if(!motionYawInstalled||!motionYawSet||!MotionYawSetCall(a.body,e.yaw)||!MotionSame(r.owner)||
               !MotionCopy(a.body+0x174,&yaw,4)||!std::isfinite(yaw)||std::fabs(std::remainder(yaw-e.yaw,6.28318530718f))>.001f){
                MotionFault(r,"native_relocation_yaw_readback_failed_no_retry");return;
            }
        }
        r.relocationApplied=e;r.relocationFloorMs=e.sourceMs;r.relocationFloor=true;r.driveCursor.Reset();r.commandAnchorValid=false;
        r.baseline=true;r.row.state="native_relocation_applied";r.row.held=true;
        r.row.converged=false;r.row.applied=false;return;
    }
    if(in.close&&!r.handle.control){
        MotionRestoreSpeed(r);if(r.speedOwned){MotionHold(r,"closing_native_traversal_cleanup");return;}
        if(PlayerHidingKillNativeOwns(a)){
            r.correctionPending=false;r.row.active=true;
            MotionHold(r,"closing_native_hiding_kill_cleanup");return;
        }
        if(NpcPairedNativeOwned(a)){
            r.correctionPending=false;r.row.active=true;
            MotionHold(r,"closing_native_pair_cleanup");return;
        }
        // No native request remains. Releasing the software gate/slot needs no
        // request-list callback once exact native pair ownership also ended.
        AlienActivityAnimationRetire();
        if(AlienActivityAnimationBusy()){
            // Only the actor scheduler may dispatch the native action
            // transition. Physics retains this owner until that callback's
            // original destructor has completed.
            MotionHold(r,"closing_native_animation_cleanup");return;
        }
        r.scriptedOwned=false;
        r.gate=false;r.row.active=false;r.row.state="released";return;
    }
    if(PlayerHidingKillNativeOwns(a)){
        r.correctionPending=false;
        MotionHold(r,"native_hiding_kill_owns_motion");return;
    }
    if(r.birthPending){
        if(in.close||r.fault)return;
        if(!in.desired.health||in.desired.paired){MotionFault(r,"native_birth_source_outcome_changed");return;}
        if(const auto refusal=MotionBirthRefusal(r)){MotionFault(r,refusal);return;}
        if(!MotionFresh(in,now)){MotionFault(r,"native_birth_source_lease_expired");return;}
        if(!r.birthControllerReturned)return;
        if(r.birthAlignmentRequired&&!r.birthAlignmentIssued){
            // The native factory may adjust the requested height. Preserve
            // that original receipt, then use the existing controller reset
            // only from this post-physics phase and before accepting birth.
            // The factory/source clock and exact idle constructor stay pinned.
            if(uint32_t(now-r.birth.receivedAt)>250||!MotionResetGuard(r.owner)||
               r.driveReceipt.pending||r.driveCursor.count||r.row.rootPhysicsError>.10f||
               npc_position::Distance(r.row.root,r.birth.factoryRoot)>.10f||
               npc_position::Distance(r.row.physics,r.birth.factoryPhysics)>.10f||
               std::hypot(r.row.root[0]-r.birth.source.root[0],r.row.root[2]-r.birth.source.root[2])>.10f||
               std::fabs(r.row.root[1]-r.birth.source.root[1])>.75f){
                MotionFault(r,"native_birth_alignment_guard");return;
            }
            alignas(16) float target[4]={r.birth.source.root[0],r.birth.source.root[1],r.birth.source.root[2],0};
            r.birthAlignmentIssued=true;r.birthAlignmentAt=now;++r.row.corrected;
            if(!MotionResetCall(a.entry,target)){MotionFault(r,"native_birth_alignment_exception_no_retry");return;}
            r.birthAlignmentReturned=true;r.birthControllerReturned=false;r.physicalStep={};
            if(const auto refusal=MotionBirthRefusal(r)){MotionFault(r,refusal);return;}
            r.row.state="awaiting_native_birth_alignment_receipt";return;
        }
        if(r.row.rootPhysicsError>.10f||npc_position::Distance(r.row.root,r.birth.source.root)>.10f||
           npc_position::Distance(r.row.physics,r.birth.source.physics)>.10f){MotionFault(r,"native_birth_physical_readback_diverged");return;}
        if(r.birthAlignmentRequired){
            // A reset return is not a physical receipt. Require another exact
            // ordinary controller return and two post-step reads over100ms,
            // still inside the original250ms factory lease. Never retry.
            const auto elapsed=uint32_t(now-r.birthAlignmentAt);
            if(!r.birthAlignmentReturned||elapsed>250){MotionFault(r,"native_birth_alignment_readback_expired");return;}
            if(elapsed<50)return;
            ++r.birthAlignmentTicks;if(elapsed<100||r.birthAlignmentTicks<2)return;
            r.birthAlignmentVerified=true;++r.row.correctionVerified;
        }
        r.birthPending=false;r.birthVerified=true;r.baseline=true;
        r.handoffDrive={r.birth.drive,r.birth.drive.sourceMs,true,false};
        MotionPinCommandAnchor(r,r.birth.source,r.handoffDrive);
        r.handoff.Pin(r.birth.source,a.generation,r.birth.factoryAt,true);r.handoff.Verified(now);
        r.row.held=true;r.row.state="native_birth_baseline_verified";
        // Direct creation needs only the native controller/physical receipt;
        // an adjusted factory additionally completes the reset proof above.
        // Source/presentation clocks remain exactly those admitted at birth.
        return;
    }
    // Receipt may occur after scheduler queued correctionPending, or while a
    // reset awaits readback. Latest host outcome guards apply in this phase as
    // well; neither placement nor verification may run from the older sample.
    if(!in.desired.health||(in.desired.paired&&r.baseline&&!r.verifying)){
        MotionHold(r,in.desired.health?"paired_action_owns_motion":"authoritative_death_hold");return;}
    // An issued reset owns one fixed-point receipt, not the next source
    // activity. A newer75/76 sample must not suspend this proof until a later
    //77 arrives and then claim verification seconds after the native reset.
    // No source packet, activity change or duplicate renews this deadline.
    if(r.verifying){
        if(in.close||r.fault||!r.gate||!AlienReplicaOwnerIdentity(r.owner.binding))return;
        const auto elapsed=uint32_t(now-r.correctionAt);
        if(elapsed>250){MotionFault(r,"native_baseline_readback_expired");r.verifying=false;return;}
        if(r.requestType==1||r.traversalDraining||r.speedOwned||NpcPairedNativeOwned(a))return;
        if(!MotionFresh(in,now)||elapsed<50)return;
        if(!MotionLiving(r.owner)||r.row.rootPhysicsError>.10f||npc_position::Distance(r.row.root,r.correctionTarget)>.35f){MotionFault(r,"native_baseline_readback_diverged");r.verifying=false;return;}
        ++r.verificationTicks;
        if(elapsed>=100&&r.verificationTicks>=2){r.verifying=false;r.baseline=true;r.handoff.Verified(now);
            MotionPinCommandAnchor(r,r.correctionSource,r.correctionDrive);
            MotionPublishApplication(r,r.correctionSource,r.correctionReceivedAt,r.correctionAt,r.correctionAt,0,true,
                r.activity.actionRevision,r.activity.actionType,uint8_t(r.activity.hiddenBody|(r.activity.hiddenMode<<1)|(r.activity.hidden77<<2)),
                r.activityMode,r.activityNativeRevision);
            ++r.row.correctionVerified;r.row.state="native_baseline_verified";}
        return;
    }
    // This is the post4031B0 body/physics readback. The next scheduler target
    // can already have advanced; only the actual returned native step may
    // spend its one-use handoff against the target that step selected.
    MotionHandoffPhysicalReadback(r,in);
    const bool initialTraversal=in.traversal.revision&&!r.baseline&&in.traversal.phase==alien_traversal::Phase::Running&&
        in.traversal.revision!=r.traversalStarted.revision;
    if(r.requestType==1||r.traversalDraining||
       (!initialTraversal&&in.traversal.revision&&in.traversal.revision!=r.traversalApplied.revision)){
        r.correctionPending=false;r.row.converged=r.row.headingConverged=false;return;
    }
    if(in.close||r.fault||!MotionFresh(in,now)||!r.gate||!AlienReplicaOwnerIdentity(r.owner.binding)||
       (!initialTraversal&&!in.desired.paired&&(!MotionModeSupported(in)||!in.trajectorySupported))){
        r.row.converged=false;r.row.headingConverged=false;return;
    }
    if(!initialTraversal&&!in.desired.paired&&(!in.activityValid||!r.activityValid||
       (in.activity.actionType==18?!MotionScriptedOwner(r):MotionHidden(in.activity)?!MotionHiddenOwner(r):!MotionVisible(in.activity))))return;
    if(!r.correctionPending||(r.handle.control&&!(r.requestType==5&&MotionHiddenOwner(r))))return;
    if(r.driveCursor.count){MotionFault(r,"native_reset_with_unaccepted_command");r.correctionPending=false;return;}
    // The authoritative sample itself supplies a previously observed actor point.
    // Sixteen metres for initial placement, eight for correction; neither is
    // a grounding guarantee. All shape/phase and persistent readback checks stay.
    const auto& source=r.correctionSource;
    if(!initialTraversal&&(!npc_position::Valid(source)||source.epoch!=r.owner.binding.epoch||
       source.incarnation!=r.owner.binding.incarnation||!npc_position::SamePath(source.path,a.path)||
       !source.health||source.paired||uint32_t(now-r.correctionReceivedAt)>250)){
        MotionFault(r,"native_baseline_source_expired_or_changed");r.correctionPending=false;return;
    }
    const float* baselineTarget=initialTraversal?in.traversal.origin:source.root;
    if(!MotionResetGuard(r.owner)||npc_position::Distance(baselineTarget,r.row.root)>(r.baseline?FollowingCorrectionMetres:InitialBaselineMetres)||
       std::fabs(baselineTarget[1]-r.row.root[1])>.75f){MotionFault(r,"controller_reset_guard");r.correctionPending=false;return;}
    // Align the command cursor with this actual physical baseline receipt.
    // Without its source clock/segment, priming later discards real vertical
    // displacement during verification. A stationary/unsupported lane may
    // baseline without a drive anchor; a moving vertical lane must wait.
    if(!initialTraversal&&std::fabs(in.velocity[1])>.05f&&!r.correctionDrive.valid){r.row.state="awaiting_baseline_drive_anchor";return;}
    memcpy(r.correctionTarget,baselineTarget,12);memcpy(r.row.target,baselineTarget,12);
    alignas(16) float target[4]={r.correctionTarget[0],r.correctionTarget[1],r.correctionTarget[2],0};
    r.correctionPending=false;r.correctionAt=r.lastCorrection=now;++r.row.corrected;
    if(!MotionResetCall(a.entry,target)){MotionFault(r,"native_reset_exception_no_retry");return;}
    r.driveCursor.Reset();r.driveBaselinePinned=r.commandAnchorValid=false;
    r.handoffDrive=r.correctionDrive;
    if(!initialTraversal&&r.correctionDrive.valid){double ignored=0;r.driveCursor.Spend(r.correctionDrive,ignored);r.driveBaselinePinned=r.driveCursor.primed;}
    if(initialTraversal)r.handoff.Cancel();else r.handoff.Pin(source,a.generation,now);
    r.verifying=true;r.verificationTicks=0;r.row.state="verifying_native_baseline";
}
}

void AlienReplicaNativeInstall(){
    if(motionInstalled)return;motionBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t factory[]={0x51,0x56,0x8B,0x74,0x24,0x0C,0x56};
    const uint8_t submit[]={0x8B,0x06,0x8B,0x50,0x04,0xFF,0xD2},cancel[]={0x83,0x7E,0x0C,0x00,0xC6,0x46,0x18,0x00};
    const uint8_t release[]={0x56,0x8B,0x71,0x04,0x85,0xF6,0x74,0x34},reset[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x44,0x53,0x56};
    auto matches=[](uintptr_t rva,const uint8_t* expected,size_t size){uint8_t actual[24]{};return size<=sizeof(actual)&&MotionCopy(motionBase+rva,actual,size)&&!memcmp(actual,expected,size);};
    const uint8_t endpoint[]={0x8B,0x44,0x24,0x04};
    const uint8_t transition[]={0x6A,0xFF},leaveHidden[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    const uint8_t hiddenSet[]={0x53,0x8B,0x5C,0x24,0x08,0x56,0x8B,0xF1,0x8D,0x8E,0xF0,0x03};
    const uint8_t requestUpdate[]={0x83,0xEC,0x10,0x56,0x8B,0xF1,0x8B,0x0E};
    const uint8_t requestUpdateCaller[]={0xE8,0xB3,0xFD,0xFF,0xFF};
    const uint8_t cancelActivity[]={0x8A,0x41,0x08,0xA8,0x06,0x75,0x05,0x0C,0x10,0x88,0x41,0x08,0x80,0x49,0x08,0x26,0xC3};
    if(!matches(0x282410,factory,sizeof(factory))||!matches(0x2823B0,factory,sizeof(factory))||!matches(0x282450,factory,sizeof(factory))||!matches(0x283BF0,factory,sizeof(factory))||
       !matches(0x2777B0,endpoint,sizeof(endpoint))||
       !matches(0x283CFB,submit,sizeof(submit))||!matches(0x283DCB,cancel,sizeof(cancel))||
       !matches(0xD770,release,sizeof(release))||!matches(0x3ECCA0,reset,sizeof(reset))||
       MotionWord(motionBase+0xEB198C)!=motionBase+0x27F830||MotionWord(motionBase+0xEB1990)!=motionBase+0x2777A0||
       MotionWord(motionBase+0xEB1994)!=motionBase+0x2799F0||MotionWord(motionBase+0xEB1998)!=motionBase+0x74D3F0||
       MotionWord(motionBase+0xDBB2A0+0x20)!=motionBase+0x2310||MotionWord(motionBase+0xDBB2A0+0x60)!=motionBase+0x1FC0||
       MotionWord(motionBase+0xDBB360+0x20)!=motionBase+0x2640||MotionWord(motionBase+0xDBB360+0x60)!=motionBase+0x2000||
       MotionWord(motionBase+0xDBB2A0+0x34)!=motionBase+0x16E0||MotionWord(motionBase+0xDBB360+0x34)!=motionBase+0x16E0||
       !matches(0x16E0,cancelActivity,sizeof(cancelActivity))||
       !matches(0x24A8A0,transition,sizeof(transition))||MotionWord(motionBase+0x24A8A3)!=motionBase+0xD23FC1||
       !matches(0x24A930,transition,sizeof(transition))||MotionWord(motionBase+0x24A933)!=motionBase+0xD23FC1||
       MotionWord(motionBase+0xEB19AC)!=motionBase+0x27F830||MotionWord(motionBase+0xEB19B0)!=motionBase+0xAA70F0||
       MotionWord(motionBase+0xEB19B4)!=motionBase+0x2815A0||MotionWord(motionBase+0xEB19B8)!=motionBase+0x2813A0||
       MotionWord(motionBase+0xEB19CC)!=motionBase+0x27F830||MotionWord(motionBase+0xEB19D0)!=motionBase+0xAA70F0||
       MotionWord(motionBase+0xEB19D4)!=motionBase+0x2777E0||MotionWord(motionBase+0xEB19D8)!=motionBase+0x74D3F0||
       MotionWord(motionBase+0xEB1A70)!=motionBase+0x282B10||MotionWord(motionBase+0xEB1A74)!=motionBase+0xAA70F0||
       MotionWord(motionBase+0xEB1A78)!=motionBase+0x281270||MotionWord(motionBase+0xEB1A7C)!=motionBase+0x279A30||
       MotionWord(motionBase+0xDBB1B8+0x20)!=motionBase+0x15E0||MotionWord(motionBase+0xDBB1B8+0x60)!=motionBase+0x15A0||
       MotionWord(motionBase+0xEF5D80+0x1C)!=motionBase+0xA4610||
       !matches(0x24A9C0,transition,sizeof(transition))||MotionWord(motionBase+0x24A9C3)!=motionBase+0xD23FC1||
       !matches(0x25BDD0,transition,sizeof(transition))||MotionWord(motionBase+0x25BDD3)!=motionBase+0xD2D932||
       !matches(0x3C0220,leaveHidden,sizeof(leaveHidden))||!matches(0x38B140,hiddenSet,sizeof(hiddenSet))||
       !matches(0x288510,requestUpdate,sizeof(requestUpdate))||!matches(0x288758,requestUpdateCaller,sizeof(requestUpdateCaller))||
       !AlienActivityAnimationInstall(motionBase)||!AlienTraversalNativeInstall(motionBase)||!AlienRelocationNativeInstall(motionBase)||!MotionDriveInstall())return;
    if(!HookFunction(reinterpret_cast<void*>(motionBase+0x288510),reinterpret_cast<void*>(&MotionRequestUpdated),
                     reinterpret_cast<void**>(&originalRequestUpdate)))return;
    motionCreateActivity=reinterpret_cast<MotionCreate>(motionBase+0x282410);
    motionTargetHidden=reinterpret_cast<MotionTargetTransition>(motionBase+0x24A8A0);
    motionSweepHidden=reinterpret_cast<MotionSweepTransition>(motionBase+0x24A930);
    motionCreate=reinterpret_cast<MotionCreate>(motionBase+0x2823B0);motionCreateHeading=reinterpret_cast<MotionCreate>(motionBase+0x282450);
    motionCreatePath=reinterpret_cast<MotionCreate>(motionBase+0x283BF0);motionPathTarget=reinterpret_cast<MotionPathTarget>(motionBase+0x2777B0);
    motionSubmit=reinterpret_cast<MotionSubmit>(motionBase+0x283CE0);motionStop=reinterpret_cast<MotionStop>(motionBase+0x283DB0);
    motionRelease=reinterpret_cast<MotionRelease>(motionBase+0xD770);motionReset=reinterpret_cast<MotionReset>(motionBase+0x3ECCA0);
    motionYawSet=reinterpret_cast<MotionYawSet>(motionBase+0x14C0);
    motionEnterHidden=reinterpret_cast<MotionActionTransition>(motionBase+0x24A9C0);
    motionLeaveHidden=reinterpret_cast<MotionActionTransition>(motionBase+0x3C0220);
    motionIdleTransition=reinterpret_cast<MotionActionTransition>(motionBase+0x25BDD0);
    motionHiddenSet=reinterpret_cast<MotionHiddenSet>(motionBase+0x38B140);
    motionCancelActivity=reinterpret_cast<MotionActionTransition>(motionBase+0x16E0);
    motionInstalled=true;
}
bool AlienReplicaNativeAvailable(){return motionInstalled&&motionVelocityInstalled&&motionYawInstalled&&motionDriveInstalled&&AlienReplicaOwnerRead().available;}
namespace {
bool ActorSame(const NpcPositionActor& a,const NpcPositionActor& b){return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&a.entry==b.entry&&a.physical==b.physical&&npc_position::SamePath(a.path,b.path);}
bool MotionBirthSame(const AlienReplicaBirth& a,const AlienReplicaBirth& b){
    return a.factoryBody==b.factoryBody&&a.factoryId==b.factoryId&&a.factoryGeneration==b.factoryGeneration&&
        a.factoryAt==b.factoryAt&&a.receivedAt==b.receivedAt&&a.sourceMode==b.sourceMode&&
        a.source.epoch==b.source.epoch&&a.source.incarnation==b.source.incarnation&&a.source.sequence==b.source.sequence&&
        a.source.sampleTimeMs==b.source.sampleTimeMs&&npc_position::SamePath(a.source.path,b.source.path)&&
        !memcmp(a.source.root,b.source.root,12)&&!memcmp(a.source.physics,b.source.physics,12)&&
        a.source.health==b.source.health&&a.source.paired==b.source.paired&&a.source.yawValid==b.source.yawValid&&a.source.yaw==b.source.yaw&&
        alien_activity::Same(a.activity,b.activity)&&alien_drive::Same(a.drive,b.drive)&&
        !memcmp(a.factoryRoot,b.factoryRoot,12)&&!memcmp(a.factoryPhysics,b.factoryPhysics,12);
}
}
bool AlienReplicaNativeSubmitBirth(const AlienReplicaOwnerBinding& binding,const AlienReplicaBirth& birth){
    const auto& a=binding.actor;const auto now=motionNow();
    if(!AlienReplicaNativeAvailable()||!npc_position::Valid(birth.source)||!alien_activity::Valid(birth.activity)||
       birth.activity.sourceMs!=birth.source.sampleTimeMs||birth.source.epoch!=binding.epoch||birth.source.incarnation!=binding.incarnation||
       !npc_position::SamePath(a.path,birth.source.path)||!birth.source.health||birth.source.paired||
       birth.factoryBody!=a.body||birth.factoryId!=a.id||birth.factoryGeneration!=a.generation||
       !npc_position::ValidVector(birth.factoryRoot)||!npc_position::ValidVector(birth.factoryPhysics)||
       std::hypot(birth.factoryRoot[0]-birth.source.root[0],birth.factoryRoot[2]-birth.source.root[2])>.10f||
       std::fabs(birth.factoryRoot[1]-birth.source.root[1])>.75f||
       npc_position::Distance(birth.factoryRoot,birth.factoryPhysics)>.10f)return false;
    MotionExecution execution;if(!execution.section||!AlienReplicaOwnerIdentity(binding))return false;
    AcquireSRWLockShared(&motionLock);const auto& current=motionSlots[0];
    const bool existing=current.allocated&&current.runtime.birth.factoryBody;
    const bool duplicate=existing&&!current.input.close&&!current.runtime.fault&&ActorSame(a,current.runtime.owner.actor)&&
        current.runtime.owner.binding.authority==binding.authority&&current.runtime.owner.binding.self==binding.self&&
        current.runtime.owner.binding.epoch==binding.epoch&&current.runtime.owner.binding.incarnation==binding.incarnation&&
        MotionBirthSame(current.runtime.birth,birth);
    ReleaseSRWLockShared(&motionLock);if(existing)return duplicate;
    // A moving creation must carry its actual native cumulative command anchor;
    // neither a later sample nor a made-up zero can stand in for that receipt.
    if(uint32_t(now-birth.receivedAt)>250||uint32_t(now-birth.factoryAt)>250||
       !alien_drive::Valid(birth.drive)||!birth.drive.ordinary||
       int32_t(birth.source.sampleTimeMs-birth.drive.sourceMs)<0||uint32_t(birth.source.sampleTimeMs-birth.drive.sourceMs)>250)return false;
    if(!AlienReplicaNativeSubmitActivity(binding,birth.activity,birth.receivedAt)||
       !AlienReplicaNativeSubmit(binding,birth.source,birth.receivedAt,birth.sourceMode,birth.drive.sequence,birth.drive.segment)||
       !AlienReplicaNativeSubmitDrive(binding,birth.drive,birth.receivedAt))return false;
    MotionRuntime r;MotionIntent in;uint64_t serial=0;if(!MotionTake(0,r,in,serial))return false;
    const auto action=MotionWord(a.body+0x36C);uint32_t revision=0;
    bool accepted=!r.baseline&&!r.verifying&&!r.correctionPending&&!r.handle.control&&!r.requestType&&!r.fault&&
        AlienLifecycleNativeActionRevision(a,action,revision)&&MotionMeasure(r)&&
        npc_position::Distance(r.row.root,birth.factoryRoot)<=.10f&&npc_position::Distance(r.row.physics,birth.factoryPhysics)<=.10f;
    if(accepted){r.birth=birth;r.birthPending=true;r.birthAction=action;r.birthActionRevision=revision;r.gate=true;
        r.birthAlignmentRequired=npc_position::Distance(birth.factoryRoot,birth.source.root)>.10f||
            npc_position::Distance(birth.factoryPhysics,birth.source.physics)>.10f;
        accepted=MotionBirthOwner(r);
        if(accepted){alien_drive::Selected anchor{birth.drive,birth.drive.sourceMs,true,false};double ignored=0;
            r.driveCursor.Reset();r.driveCursor.Spend(anchor,ignored);r.driveBaselinePinned=true;
            memcpy(r.row.target,birth.source.root,12);r.row.sequence=birth.source.sequence;r.row.held=true;r.row.state="native_birth_receipt_queued";
        }else MotionFault(r,"native_birth_action_not_quiescent");
    }
    MotionCommit(0,serial,r);return accepted;
}
bool AlienReplicaNativeSubmitActivity(const AlienReplicaOwnerBinding& binding,const alien_activity::Sample& sample,uint32_t receivedAt){
    if(!AlienReplicaNativeAvailable()||!alien_activity::Valid(sample)||uint32_t(motionNow()-receivedAt)>250||
       !AlienReplicaOwnerIdentity(binding))return false;
    MotionExecution execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&motionLock);auto& s=motionSlots[0];
    if(s.allocated){
        if(s.input.close||s.runtime.fault||!ActorSame(binding.actor,s.runtime.owner.actor)||s.runtime.owner.binding.authority!=binding.authority||
           s.runtime.owner.binding.self!=binding.self||s.runtime.owner.binding.epoch!=binding.epoch||s.runtime.owner.binding.incarnation!=binding.incarnation){ReleaseSRWLockExclusive(&motionLock);return false;}
    }else{
        MotionOwner owner;if(!MotionPin(binding,owner)){ReleaseSRWLockExclusive(&motionLock);return false;}
        s={};s.allocated=true;s.serial=++motionSerial;s.runtime.owner=owner;
        auto& row=s.runtime.row;row.path=binding.actor.path;row.id=binding.actor.id;row.generation=binding.actor.generation;
        row.incarnation=binding.incarnation;row.active=true;row.state="awaiting_activity_motion_receipt";
    }
    if(s.havePendingActivity&&s.pendingActivity.sample.sourceMs==sample.sourceMs){const bool same=alien_activity::Same(sample,s.pendingActivity.sample);ReleaseSRWLockExclusive(&motionLock);return same;}
    if(s.activityCount&&int32_t(sample.sourceMs-s.activities[s.activityCount-1].sample.sourceMs)<0){ReleaseSRWLockExclusive(&motionLock);return false;}
    s.pendingActivity={sample,receivedAt};s.havePendingActivity=true;ReleaseSRWLockExclusive(&motionLock);return true;
}
bool AlienReplicaNativeSubmit(const AlienReplicaOwnerBinding& binding,const npc_position::State& desired,uint32_t receivedAt,uint32_t sourceMode,uint32_t driveSequence,uint32_t driveSegment){
    const auto& a=binding.actor;
    if(!AlienReplicaNativeAvailable()||!npc_position::Valid(desired)||!(desired.epoch==binding.epoch)||desired.incarnation!=binding.incarnation||
       !npc_position::SamePath(a.path,desired.path)||a.generation!=CharacterSpawnGeneration()||!AlienReplicaOwnerIdentity(binding)||
       !a.id||!a.body||uint32_t(motionNow()-receivedAt)>250||((driveSequence==0)!=(driveSegment==0)))return false;
    MotionExecution execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&motionLock);auto& slot=motionSlots[0];
    if(!slot.allocated||!slot.havePendingActivity||slot.pendingActivity.sample.sourceMs!=desired.sampleTimeMs||
       slot.pendingActivity.receivedAt!=receivedAt){ReleaseSRWLockExclusive(&motionLock);return false;}
    if(slot.allocated){
        if(slot.input.close||!ActorSame(slot.runtime.owner.actor,a)||!(slot.runtime.owner.binding.epoch==desired.epoch)||
           slot.runtime.owner.binding.incarnation!=desired.incarnation||
           (slot.input.desired.incarnation&&!npc_position::Newer(desired.sequence,slot.input.desired.sequence))||
           (slot.runtime.relocationFloor&&int32_t(desired.sampleTimeMs-slot.runtime.relocationFloorMs)<0)){
            ReleaseSRWLockExclusive(&motionLock);return false;}
    }else{
        MotionOwner owner;if(!MotionPin(binding,owner)){ReleaseSRWLockExclusive(&motionLock);return false;}
        slot={};slot.allocated=true;slot.serial=++motionSerial;slot.runtime.owner=owner;
        auto& row=slot.runtime.row;row.path=a.path;row.id=a.id;row.generation=a.generation;row.incarnation=binding.incarnation;
        row.active=true;row.state="alien_baseline_queued";
    }
    if(slot.activityCount){const auto& previous=slot.activities[slot.activityCount-1].sample;const auto& next=slot.pendingActivity.sample;
        if(next.actionRevision<previous.actionRevision||(next.actionRevision==previous.actionRevision&&!alien_activity::SameAction(next,previous))){
            ReleaseSRWLockExclusive(&motionLock);return false;}
    }
    auto clock=motionTimelineClock;
    if(!clock.Observe(desired.epoch,desired.sampleTimeMs,receivedAt)||!slot.timeline.Push(desired)){
        ReleaseSRWLockExclusive(&motionLock);return false;}
    motionTimelineClock=clock;MotionIntent next;next.desired=desired;next.receivedAt=receivedAt;next.sourceMode=sourceMode;
    next.driveDependencySequence=driveSequence;next.driveDependencySegment=driveSegment;
    next.activity=slot.pendingActivity.sample;next.activityValid=true;
    if(slot.activityCount==slot.activities.size()){std::move(slot.activities.begin()+1,slot.activities.end(),slot.activities.begin());--slot.activityCount;}
    slot.pendingActivity.motion=desired;slot.pendingActivity.sourceMode=sourceMode;
    slot.pendingActivity.driveSequence=driveSequence;slot.pendingActivity.driveSegment=driveSegment;
    slot.activities[slot.activityCount++]=slot.pendingActivity;slot.havePendingActivity=false;
    next.relocation=slot.input.relocation;next.relocationReceivedAt=slot.input.relocationReceivedAt;
    next.traversal=slot.input.traversal;next.traversalReceivedAt=slot.input.traversalReceivedAt;next.traversalFirstAt=slot.input.traversalFirstAt;
    MotionDeriveVelocity(next,slot.input);slot.input=next;ReleaseSRWLockExclusive(&motionLock);return true;
}
bool AlienReplicaNativeSubmitTraversal(const AlienReplicaOwnerBinding& binding,const alien_traversal::Event& event,uint32_t receivedAt){
    if(!AlienReplicaNativeAvailable()||!AlienTraversalNativeAvailable()||!alien_traversal::Valid(event)||uint32_t(motionNow()-receivedAt)>250)return false;
    MotionExecution execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&motionLock);auto& slot=motionSlots[0];auto& in=slot.input;auto& r=slot.runtime;
    bool accepted=false;
    if(slot.allocated&&!in.close&&!r.fault&&ActorSame(r.owner.actor,binding.actor)&&r.owner.binding.authority==binding.authority&&
       r.owner.binding.self==binding.self&&r.owner.binding.epoch==binding.epoch&&r.owner.binding.incarnation==binding.incarnation&&
       MotionSame(r.owner)&&AlienReplicaOwnerIdentity(binding)){
        if(in.traversal.revision==event.revision){
            if(!alien_traversal::SameAction(in.traversal,event))MotionFault(r,"traversal_reused_revision_changed_input");
            else if(in.traversal.sequence==event.sequence){
                accepted=in.traversal.phase==event.phase&&in.traversal.end==event.end&&in.traversal.sourceMs==event.sourceMs;
            }else if(event.phase==alien_traversal::Phase::Running&&in.traversal.phase==alien_traversal::Phase::Running&&
                !npc_position::Newer(event.sequence,in.traversal.sequence)){
                accepted=true; // Old pinned Begin after a newer live heartbeat; no lease renewal.
            }else if(npc_position::Newer(event.sequence,in.traversal.sequence)&&
                (npc_position::Newer(event.sourceMs,in.traversal.sourceMs)||(event.sourceMs==in.traversal.sourceMs&&event.phase==alien_traversal::Phase::Ended))&&
                in.traversal.phase!=alien_traversal::Phase::Ended){
                if(event.phase==alien_traversal::Phase::Ended&&r.traversalStarted.revision!=event.revision)MotionFault(r,"traversal_ended_before_native_dispatch");
                else{in.traversal=event;in.traversalReceivedAt=receivedAt;accepted=true;}
            }
        }else if(event.phase==alien_traversal::Phase::Running&&event.revision>in.traversal.revision&&
           (!in.traversal.revision||(r.traversalApplied.revision==in.traversal.revision&&r.traversalApplied.phase==alien_traversal::Phase::Ended))){
            in.traversal=event;in.traversalReceivedAt=in.traversalFirstAt=receivedAt;accepted=true;
        }
    }
    ReleaseSRWLockExclusive(&motionLock);return accepted;
}
bool AlienReplicaNativeSubmitTraversalHeartbeat(const AlienReplicaOwnerBinding& binding,const alien_traversal::Event& event,uint32_t receivedAt){
    if(!AlienReplicaNativeAvailable()||!alien_traversal::Valid(event)||event.phase!=alien_traversal::Phase::Running||uint32_t(motionNow()-receivedAt)>250)return false;
    MotionExecution execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&motionLock);auto& slot=motionSlots[0];auto& r=slot.runtime;auto& in=slot.input;
    const bool valid=slot.allocated&&!slot.busy&&!in.close&&!r.fault&&!r.traversalDraining&&r.requestType==1&&MotionOwnedRequest(r)&&
        ActorSame(r.owner.actor,binding.actor)&&r.owner.binding.authority==binding.authority&&r.owner.binding.self==binding.self&&r.owner.binding.epoch==binding.epoch&&
        r.owner.binding.incarnation==binding.incarnation&&AlienReplicaOwnerIdentity(binding)&&MotionSame(r.owner)&&
        alien_traversal::SameAction(r.traversalStarted,event)&&alien_traversal::SameAction(in.traversal,event)&&
        in.traversal.phase==alien_traversal::Phase::Running&&npc_position::Newer(event.sequence,in.traversal.sequence)&&npc_position::Newer(event.sourceMs,in.traversal.sourceMs);
    if(valid){in.traversal=event;in.traversalReceivedAt=receivedAt;}
    ReleaseSRWLockExclusive(&motionLock);return valid;
}
bool AlienReplicaNativePresentation(const NpcPositionActor& actor,npc_position::State& selected,uint32_t& presentationMs){
    selected={};presentationMs=0;if(PlayerHidingKillNativeOwns(actor))return false;
    bool valid=false;const bool paired=NpcPairedNativeOwned(actor);
    AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];const auto& r=slot.runtime;
    if(slot.allocated&&!slot.input.close&&ActorSame(r.owner.actor,actor)&&r.baseline&&!r.fault&&r.gate&&MotionSame(r.owner)&&AlienReplicaOwnerIdentity(r.owner.binding)&&MotionFresh(slot.input,motionNow())&&
       (paired||r.requestType==1||r.traversalDraining||MotionModeSupported(slot.input))){
        const auto sample=MotionTimelineSelected(slot,motionTimelineClock.At(motionNow(),motionPlaybackDelayMs));
        if(sample.valid&&(!sample.state.paired||paired)){selected=sample.state;presentationMs=sample.sourceTime;valid=true;}
    }
    ReleaseSRWLockShared(&motionLock);return valid;
}
bool AlienReplicaNativeBeginPairedReady(const NpcPositionActor& actor){
    if(PlayerHidingKillNativeOwns(actor))return false;
    AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];const auto& r=slot.runtime;
    const bool ready=slot.allocated&&!slot.busy&&!slot.input.close&&ActorSame(actor,r.owner.actor)&&r.baseline&&!r.fault&&r.gate&&
        !r.scriptedOwned&&!r.handle.control&&!r.handle.request&&!r.correctionPending&&!r.verifying&&!r.traversalDraining&&!r.speedOwned&&slot.input.desired.paired&&slot.input.desired.health&&
        MotionSame(r.owner)&&AlienReplicaOwnerIdentity(r.owner.binding)&&MotionLiving(r.owner)&&MotionFresh(slot.input,motionNow());
    ReleaseSRWLockShared(&motionLock);return ready;
}
bool AlienReplicaNativeBeginHidingKillReady(const NpcPositionActor& actor){
    if(PlayerHidingKillNativeOwns(actor)||NpcPairedNativeOwned(actor))return false;
    AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];const auto& r=slot.runtime;
    const bool ready=slot.allocated&&!slot.busy&&!slot.input.close&&ActorSame(actor,r.owner.actor)&&
        r.baseline&&!r.fault&&r.gate&&!r.scriptedOwned&&!r.correctionPending&&!r.verifying&&!r.traversalDraining&&
        !r.speedOwned&&r.requestType!=1&&!slot.input.desired.paired&&slot.input.desired.health&&
        MotionSame(r.owner)&&AlienReplicaOwnerIdentity(r.owner.binding)&&MotionLiving(r.owner)&&MotionFresh(slot.input,motionNow());
    ReleaseSRWLockShared(&motionLock);return ready;
}
void AlienReplicaNativeReset(){
    MotionExecution execution;AlienActivityAnimationRetire();AcquireSRWLockExclusive(&motionLock);auto& slot=motionSlots[0];
    if(slot.allocated){slot.input.close=true;slot.runtime.correctionPending=false;
        // Without a live CATHODE manager only invalid bookkeeping may retire.
        // No native destructor or controller call through an old allocation.
        if(!execution.section&&!MotionSame(slot.runtime.owner)){slot.runtime.handle={};slot.runtime.row.active=false;slot.allocated=false;}}
    ReleaseSRWLockExclusive(&motionLock);
}
void AlienReplicaNativeForget(){
    MotionExecution execution;AlienActivityAnimationForget();
    AcquireSRWLockExclusive(&motionLock);auto& slot=motionSlots[0];if(slot.allocated&&!slot.busy)slot={};ReleaseSRWLockExclusive(&motionLock);
}
bool AlienReplicaNativeBusy(){AcquireSRWLockShared(&motionLock);const bool busy=motionSlots[0].allocated||motionSlots[0].busy;ReleaseSRWLockShared(&motionLock);return AlienActivityAnimationBusy()||busy;}
namespace {
void MotionActivityReadback(MotionRuntime& r){
    r.activityReadbackValid=r.nativeIncarnationValid=r.nativeTargetMatches=r.typedRequestOwned=r.activityApplied=false;
    if(!MotionSame(r.owner))return;alien_activity::Sample native;
    if(!MotionNativeActivity(r.owner.actor.body,native))return;
    const auto action=MotionWord(r.owner.actor.body+0x36C);uint32_t revision=0;
    const bool journal=AlienLifecycleNativeActionRevision(r.owner.actor,action,revision);
    native.sourceMs=motionNow();native.actionRevision=journal?revision:0;
    r.nativeActivity=native;r.nativeMode=MotionWord(r.owner.actor.body+0x2CF0);r.activityReadbackValid=true;
    r.nativeIncarnationValid=journal&&((r.hidden77Owned||r.scriptedOwned)?(action==r.activityAction&&revision==r.activityNativeRevision):true);
    r.nativeTargetMatches=alien_activity::Targeted(r.activity)&&MotionActivityDefinition(r.activity,native);
    r.typedRequestOwned=r.requestType==5&&MotionOwnedRequest(r)&&MotionRequest5(r.owner.actor.body,r.activity.actionType,r.handle.request);
    r.activityApplied=r.activityValid&&!r.fault&&r.nativeIncarnationValid&&
        (r.scriptedOwned?(MotionScriptedOwner(r)&&r.activity.hiddenBody==native.hiddenBody&&r.activity.hiddenMode==native.hiddenMode):
         r.hidden77Owned?MotionHiddenOwner(r):MotionVisible(native));
}
}
namespace {
void MotionRequestUpdateRun(void* component,uintptr_t caller){
    // Native288640 calls282900 (our pre-list scheduler), then288510 which
    // computes the mode through286F20/6AA50. Stop283DB0 removes a type5
    // request synchronously but does not recompute that mode. Resume only an
    // pending transition or this exact ordinary request's completion after
    // the original continuation. A successor cannot exist during that update.
    uint64_t serial=0;uintptr_t body=0,request=0,control=0;
    if(motionInstalled&&caller==motionBase+0x28875D){
        AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];
        if(slot.allocated&&!slot.busy&&!slot.input.close&&!slot.runtime.fault&&
           (slot.runtime.activityTransition||slot.runtime.movementRenewalPending||
            (slot.runtime.requestType==9&&slot.runtime.handle.control))&&
           reinterpret_cast<uintptr_t>(component)==slot.runtime.owner.actor.body+0x2CD0){
            serial=slot.serial;body=slot.runtime.owner.actor.body;
            if(slot.runtime.requestType==9){request=slot.runtime.handle.request;control=slot.runtime.handle.control;}
        }
        ReleaseSRWLockShared(&motionLock);
    }
    originalRequestUpdate(component); // exactly once, with the native receiver
    if(!serial)return;MotionExecution execution;if(!execution.section)return;
    AcquireSRWLockShared(&motionLock);const bool current=motionSlots[0].allocated&&motionSlots[0].serial==serial;
    ReleaseSRWLockShared(&motionLock);if(!current)return;
    MotionRuntime r;MotionIntent in;uint64_t taken=0;if(!MotionTake(0,r,in,taken))return;
    const bool completed=request&&control&&r.requestType==9&&r.handle.request==request&&r.handle.control==control&&
        MotionOwnedRequest(r)&&MotionWord(request+0xC)!=1&&MotionWord(request+0xC)!=2;
    if(taken==serial&&r.owner.actor.body==body&&(r.activityTransition||r.movementRenewalPending||completed)&&!in.close&&!r.fault&&MotionSame(r.owner)){
        MotionSchedule(r,in,true);MotionActivityReadback(r);
    }
    MotionCommit(0,taken,r);
}
void __fastcall MotionRequestUpdated(void* component,void*){
    MotionRequestUpdateRun(component,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
}
void AlienReplicaNativeSchedulerTick(uintptr_t actor){
    AlienReplicaOwnerActorPhase(actor);
    AlienLifecycleNativeBirthActorPhase(actor);
    if(!motionInstalled)return;MotionExecution execution;if(!execution.section)return;
    MotionRuntime r;MotionIntent in;uint64_t serial=0;if(!MotionTake(0,r,in,serial))return;
    if(r.owner.actor.body==actor){MotionReadHeadingProbe(r);MotionSchedule(r,in);}
    MotionActivityReadback(r);const bool vanished=!MotionSame(r.owner);
    if(vanished){if(r.handle.control)++r.row.abandoned;r.handle={};r.row.active=false;MotionFault(r,"alien_lifetime_changed_no_native_calls");}
    MotionCommit(0,serial,r,vanished||(in.close&&r.owner.actor.body==actor&&!r.row.active));
}
void AlienReplicaNativePhysicsTick(){
    if(!motionInstalled)return;MotionExecution execution;if(!execution.section)return;
    DriveSourcePhysicsCheckpoint();
    MotionRuntime r;MotionIntent in;uint64_t serial=0;if(!MotionTake(0,r,in,serial))return;
    MotionPhysics(r,in);MotionActivityReadback(r);MotionCommit(0,serial,r,!r.row.active);
}
void AlienReplicaNativeSetVelocityHook(bool available){motionVelocityInstalled=available;}
void AlienReplicaNativeSetYawHook(bool available){motionYawInstalled=available;}
bool AlienReplicaNativeVelocityCandidate(uintptr_t wrapper,uintptr_t caller){
    if(!motionInstalled||!motionVelocityInstalled||!wrapper||caller!=motionBase+0x3FFB7C)return false;
    AcquireSRWLockShared(&motionLock);const bool found=motionSlots[0].allocated&&motionSlots[0].runtime.owner.wrapper==wrapper;ReleaseSRWLockShared(&motionLock);return found;
}
bool AlienReplicaNativePrepareVelocity(uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt,float replacement[4]){
    if(!motionInstalled||!motionVelocityInstalled||!velocity||!replacement||caller!=motionBase+0x3FFB7C||!std::isfinite(dt)||dt<=0||dt>.1f)return false;
    float incoming[4]{};if(!MotionCopy(reinterpret_cast<uintptr_t>(velocity),incoming,sizeof(incoming)))return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(incoming[i]))return false; // W is native metadata, never an acceptance lane.
    MotionRuntime r;MotionIntent in;uint64_t serial=0;if(!MotionTake(0,r,in,serial))return false;bool replace=false;
    if(r.owner.wrapper==wrapper&&r.requestType!=1&&!r.traversalDraining&&!r.speedOwned&&!PlayerHidingKillNativeOwns(r.owner.actor)&&!NpcPairedNativeOwned(r.owner.actor)&&MotionRetainedVelocityGuard(r)&&!in.close&&r.gate&&AlienReplicaOwnerIdentity(r.owner.binding)){
        const auto now=motionNow();
        const auto& receipt=r.driveReceipt;
        const bool observed=!r.fault&&receipt.clockObserved&&(receipt.neutral||receipt.skipped)&&
            receipt.pending&&!receipt.inflight&&receipt.thread==GetCurrentThreadId()&&uint32_t(now-receipt.at)<=250&&
            receipt.packet>=0x280&&reinterpret_cast<uintptr_t>(velocity)==receipt.packet-0x280&&dt==receipt.inputDt&&
            MotionFresh(in,now)&&MotionFinalDriveOwner(r,in)&&MotionFinalAction(r);
        if(r.fault||r.verifying||r.correctionPending){
            // The exact owned reset must earn an unchanged fixed-point proof.
            // Keeping75/76's native action alive must not let its autonomous
            // horizontal command move that point while following is closed.
            // Vertical collision/gravity and the fourth native lane stay intact.
            // Only the actual input phase can discard a genuine presentation
            // interval. A standalone/replaced setter still holds and resets.
            if(!observed)r.velocityClock.Reset();memcpy(replacement,incoming,sizeof(incoming));
            replacement[0]=replacement[2]=0;replace=true;
            ++r.row.velocityCalls;++r.row.velocityHolds;
            r.row.appliedVelocity[0]=r.row.appliedVelocity[2]=0;r.row.appliedVelocity[1]=incoming[1];
            auto& p=r.row.velocityProbe;p.clockNeeded=p.clockValid=p.nativeLimited=false;p.clockHold=observed;
            if(!observed)p.presentationElapsedMs=0;memset(p.sourceRequested,0,sizeof(p.sourceRequested));
        }else if(!r.fault&&r.baseline){
            // Following was selected once in the exact3F6890 input phase.
            // Preserve original support/solver/norm-limited XYZ here. A second
            // post-solver replacement would bypass collision and spend a new
            // presentation interval against this older controller invocation.
            const auto& receipt=r.driveReceipt;
            if(!receipt.pending||receipt.inflight||receipt.thread!=GetCurrentThreadId()||
               uint32_t(now-receipt.at)>250||receipt.packet<0x280||
               reinterpret_cast<uintptr_t>(velocity)!=receipt.packet-0x280||dt!=receipt.inputDt||
               !MotionFinalDriveOwner(r,in)||!MotionFinalAction(r)){
                MotionFault(r,"native_horizontal_input_receipt_missing_or_changed");
                memcpy(replacement,incoming,sizeof(incoming));replacement[0]=replacement[2]=0;replace=true;
                ++r.row.velocityHolds;
            }
            ++r.row.velocityCalls;
            memcpy(r.row.appliedVelocity,replace?replacement:incoming,12);
        }else if(!r.birthPending||!observed)r.velocityClock.Reset();
        // Input clock fields were pinned before the solver. This is the
        // original final tuple, and the actual tuple passed to785160, only.
        auto& p=r.row.velocityProbe;const auto previous=p;
        ++p.calls;p.sampledMs=now;p.thread=GetCurrentThreadId();p.nativeDt=dt;p.previousNativeDt=previous.nativeDt;
        p.replaced=replace;p.inputValid=true;
        memcpy(p.input,incoming,sizeof(p.input));memcpy(p.requested,replace?replacement:incoming,sizeof(p.requested));
    }else if(r.owner.wrapper==wrapper)r.velocityClock.Reset();
    MotionCommit(0,serial,r);return replace;
}
namespace {
struct YawScope {
    CRITICAL_SECTION* section=nullptr;uint64_t serial=0;MotionRuntime runtime;MotionIntent input;
    uintptr_t action=0;uint8_t actionSerial=0,actionType=0;bool eligible=false,visited=false,replaced=false,selected=false;
    uint32_t requestType=0,steeringMode=0,commitVisits=0,committed=0,commitHolds=0;bool rotationEnabled=false;
    float target=0,delta=0;
};
// 16 x ~15 KB: allocated by the threads that run rotation updates, not by every
// thread of the process (core/lazy_tls.h). size() is 0 until allocated.
thread_local LazyScopeStack<YawScope,16> yawFrames;thread_local unsigned yawDepth=0;
bool YawAction(const YawScope& s){uint8_t identity[2]{};const auto& o=s.runtime.owner;
    return s.action&&MotionWord(o.actor.body+0x36C)==s.action&&MotionWord(s.action+4)==o.actor.body&&MotionCopy(s.action+0x19,identity,2)&&
        identity[0]==s.actionSerial&&identity[1]==s.actionType&&
        NpcReplicaOrdinaryYawAction(motionBase,s.actionType,MotionWord(s.action));
}
bool YawOwner(const MotionRuntime& r){return r.gate&&r.baseline&&!r.fault&&!r.correctionPending&&!r.verifying&&!r.traversalDraining&&
    (r.requestType==4||r.requestType==9)&&
    AlienReplicaOwnerIdentity(r.owner.binding)&&MotionVelocityGuard(r.owner)&&MotionOwnedRequest(r)&&MotionWord(r.handle.request+0xC)==2;}
bool YawCurrent(const YawScope& s){
    AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];
    const bool current=slot.allocated&&!slot.busy&&!slot.input.close&&slot.serial==s.serial&&
        slot.input.desired.epoch==s.input.desired.epoch&&slot.input.desired.incarnation==s.input.desired.incarnation&&
        slot.input.desired.health&&!slot.input.desired.paired&&MotionModeSupported(slot.input)&&slot.input.trajectorySupported&&
        (!slot.input.traversal.revision||slot.input.traversal.revision==slot.runtime.traversalApplied.revision)&&
        slot.runtime.requestType==s.requestType&&slot.runtime.handle.request==s.runtime.handle.request&&slot.runtime.handle.control==s.runtime.handle.control;
    ReleaseSRWLockShared(&motionLock);return current&&!PlayerHidingKillNativeOwns(s.runtime.owner.actor)&&YawOwner(s.runtime)&&YawAction(s)&&!NpcPairedNativeOwned(s.runtime.owner.actor);
}
}
uintptr_t AlienReplicaNativeYawBegin(uintptr_t actor){
    yawFrames.Ensure();
    const auto token=++yawDepth;if(token>std::size(yawFrames))return token;
    auto& s=yawFrames[token-1];s={};if(!motionInstalled||!motionYawInstalled)return token;
    AcquireSRWLockShared(&motionLock);const auto& candidate=motionSlots[0];const bool found=candidate.allocated&&candidate.runtime.owner.actor.body==actor;
    ReleaseSRWLockShared(&motionLock);if(!found)return token;
    const auto manager=MotionWord(motionBase+0x134EF40);if(!manager)return token;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(motionBase+0x134EF48);EnterCriticalSection(section);
    if(MotionWord(motionBase+0x134EF40)!=manager){LeaveCriticalSection(section);return token;}s.section=section;
    AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];
    const bool current=slot.allocated&&!slot.busy&&!slot.input.close&&slot.runtime.owner.actor.body==actor;
    if(current){s.runtime=slot.runtime;s.input=MotionSelected(slot,motionNow());s.serial=slot.serial;}
    ReleaseSRWLockShared(&motionLock);if(!current||PlayerHidingKillNativeOwns(s.runtime.owner.actor)||!YawOwner(s.runtime)||NpcPairedNativeOwned(s.runtime.owner.actor))return token;
    s.requestType=s.runtime.requestType;s.steeringMode=MotionWord(s.runtime.owner.steering+8);
    uint8_t rotation=0;s.rotationEnabled=MotionCopy(actor+0x261,&rotation,1)&&rotation!=0;
    s.action=MotionWord(actor+0x36C);uint8_t identity[2]{};if(!s.action||!MotionCopy(s.action+0x19,identity,2))return token;
    s.actionSerial=identity[0];s.actionType=identity[1];s.eligible=YawAction(s);return token;
}
void AlienReplicaNativeYawOperand(uintptr_t actor,float* delta){
    if(!yawDepth||yawDepth>std::size(yawFrames))return;auto& s=yawFrames[yawDepth-1];
    if(!s.eligible||s.runtime.owner.actor.body!=actor)return;s.visited=true;if(!YawCurrent(s))return;
    float yaw=0;if(!MotionCopy(actor+0x174,&yaw,4)||!std::isfinite(yaw)||std::fabs(yaw)>6.283186f)return;
    s.selected=MotionFresh(s.input,motionNow())&&s.input.desired.health&&!s.input.desired.paired&&s.input.desired.yawValid;
    s.target=s.selected?s.input.desired.yaw:yaw;s.delta=s.selected?std::remainder(s.target-yaw,6.283185307f):0;
    s.replaced=MotionPut(reinterpret_cast<uintptr_t>(delta),s.delta);
}
bool AlienReplicaNativeYawCommit(uintptr_t root,uintptr_t caller,float& yaw){
    if(!yawDepth||yawDepth>std::size(yawFrames))return false;auto& s=yawFrames[yawDepth-1];
    if(!s.eligible||root!=s.runtime.owner.actor.body+0x70||
       (caller!=motionBase+0x3C6E49&&caller!=motionBase+0x3C6FFC))return false;
    ++s.commitVisits;
    // Only continue an angular operand that the native261 branch actually
    // admitted. Traversal/pair/hiding and replaced native actions never enter.
    if(!s.visited||!s.replaced||!YawCurrent(s))return false;
    if(!MotionFresh(s.input,motionNow())){
        float current=0;if(!MotionCopy(s.runtime.owner.actor.body+0x174,&current,4)||!std::isfinite(current)||std::fabs(current)>6.283186f)return false;
        s.selected=false;s.target=current;
    }
    yaw=s.target;++s.committed;s.commitHolds+=!s.selected;return true;
}
void AlienReplicaNativeYawEnd(uintptr_t token){
    if(!token||token!=yawDepth)return;
    if(token<=std::size(yawFrames)){auto& s=yawFrames[token-1];
        if(s.eligible){float yaw=0;const bool current=YawCurrent(s);const bool read=current&&MotionCopy(s.runtime.owner.actor.body+0x174,&yaw,4)&&std::isfinite(yaw);
            AcquireSRWLockExclusive(&motionLock);auto& slot=motionSlots[0];
            if(slot.allocated&&slot.serial==s.serial){auto& out=slot.movingHeading;++out.passes;out.operandVisits+=s.visited;out.applied+=s.replaced&&s.selected;
                out.holds+=s.replaced&&!s.selected;out.sampledMs=motionNow();out.sourceTimeMs=s.input.presentationTime;out.sequence=s.input.desired.sequence;
                out.commitVisits+=s.commitVisits;out.committed+=s.committed;out.commitHolds+=s.commitHolds;
                out.requestType=s.requestType;out.steeringMode=s.steeringMode;out.rotationEnabled=s.rotationEnabled;
                out.actionType=s.actionType;out.selectedValid=s.selected;out.targetYaw=s.selected?s.target:0;out.delta=s.replaced?s.delta:0;
                out.readbackValid=read;out.bodyYaw=read?yaw:0;out.error=read&&s.selected?std::fabs(std::remainder(s.target-yaw,6.283185307f)):0;
                out.converged=read&&s.selected&&s.replaced&&out.error<=.05f;out.verified+=out.converged;
                out.state=!current?"alien_yaw_owner_changed":out.converged?"alien_native_yaw_verified":s.replaced?"alien_native_yaw_operand_applied":"alien_native_rotation_branch_skipped";}
            ReleaseSRWLockExclusive(&motionLock);
        }
        if(s.section)LeaveCriticalSection(s.section);s.section=nullptr;
    }
    --yawDepth;
}
namespace {
// Retail3F6890 builds the input to the original Havok character controller.
// Only its outer3FF976 call is sampled; the inner3F6D3E reset preparation is
// deliberately excluded. 785160/3FFB77 is AFTER collision and is too late to
// insert vertical drive.
using DriveInputFn=void(__thiscall*)(void*,void*);
DriveInputFn originalDriveInput=nullptr;
uintptr_t driveGravityOn=0,driveGravityOff=0,driveYResume=0;
SRWLOCK driveSourceLock=SRWLOCK_INIT;
struct DriveSource {
    NpcPositionActor actor;uint32_t leaf=0,parent=0,link=0,profile=0,wrapper=0;
    uint64_t lease=0,discontinuity=0;alien_drive::Sample sample;bool failed=false,relocated=false,publishing=false;
    uint32_t activePhases=0;
    alien_drive::Sample integrated;
    uintptr_t integratedWorld=0,integratedSimulation=0;
    float integratedTime=0,checkpointRoot[3]{},checkpointPhysics[3]{};
    bool checkpoint=false;
    AlienReplicaSolverReceipt solver;
} driveSource;
uint64_t driveSourceLease=0;
struct DriveOperands {
    uintptr_t body=0,entry=0;float oldY=0,newY=0,addY=0,nativeDt=0,engineDelta=0;
    uint8_t flags[2]{};bool ordinary=false,reset=false,alternate=false,contact=false;double metres=0;
};
struct DriveTicket {
    DriveSource source;DriveOperands operands;
    uintptr_t packet=0;uint64_t token=0;uint32_t sampledMs=0,thread=0;
    bool pending=false,inflight=false;float finalInput[4]{},finalDt=0;
    AlienReplicaSolverReceipt solver;
} driveTicket;
uint64_t driveTicketSerial=0;
using DriveWorldFn=int(__thiscall*)(void*,void*,uint32_t);
using DriveWorldStepFn=int(__thiscall*)(void*,void*,float);
DriveWorldStepFn originalDriveWorldStep=nullptr;
DriveWorldFn originalDriveWorldJoin=nullptr;
struct DriveWorldReceipt {
    DriveSource source;
    uintptr_t world=0,simulation=0,queue=0;
    uint64_t token=0;
    float before=0,dt=0;
    uint32_t at=0;
    bool pending=false,started=false,joining=false;
} driveWorld;
uint64_t driveWorldSerial=0;
bool DriveSourceCurrent(const DriveSource&);
bool DriveWorldSource(const DriveWorldReceipt& r){
    return r.source.lease==driveSource.lease&&r.source.discontinuity==driveSource.discontinuity&&
        !driveSource.failed&&!driveSource.activePhases&&!driveSource.publishing&&!driveSource.relocated&&
        !driveTicket.pending&&alien_drive::Same(r.source.sample,driveSource.sample)&&DriveSourceCurrent(r.source)&&
        uint32_t(motionNow()-r.at)<=250;
}
bool DriveWorldIdentity(const DriveWorldReceipt& r){
    return r.world&&MotionWord(motionBase+0x130791C)==r.world&&MotionWord(motionBase+0x1307918)==r.queue&&
        MotionWord(r.world+8)==r.simulation&&MotionWord(r.simulation)==motionBase+0x1019364;
}
uint64_t DriveWorldStart(uintptr_t world,uintptr_t queue,float dt,uintptr_t caller){
    if(caller!=motionBase+0x3F757A)return 0;
    AcquireSRWLockExclusive(&driveSourceLock);uint64_t token=0;auto& source=driveSource;
    source.checkpoint=false;
    if(driveWorld.pending&&driveWorld.source.lease!=source.lease)driveWorld={};
    if(driveWorld.pending&&uint32_t(motionNow()-driveWorld.at)>250){source.failed=true;driveWorld={};}
    if(source.actor.body&&!driveWorld.pending&&driveWorldSerial!=UINT64_MAX){
        DriveWorldReceipt r;r.source=source;r.world=world;r.queue=queue;r.simulation=MotionWord(world+8);
        r.dt=dt;r.at=motionNow();
        uint8_t active=0;
        if(DriveWorldIdentity(r)&&DriveWorldSource(r)&&alien_drive::Valid(source.sample)&&
           std::isfinite(dt)&&dt>.001f&&dt<=.1f&&MotionCopy(r.simulation+0x68,&active,1)&&!active&&
           MotionCopy(r.simulation+0x18,&r.before,4)&&std::isfinite(r.before)){
            r.token=++driveWorldSerial;r.pending=true;driveWorld=r;token=r.token;
        }
    }
    ReleaseSRWLockExclusive(&driveSourceLock);return token;
}
void DriveWorldStarted(uint64_t token,int result){
    if(!token)return;AcquireSRWLockExclusive(&driveSourceLock);auto& r=driveWorld;
    if(r.pending&&r.token==token){float dt=0,before=0;uint8_t active=0;
        if(result==0&&DriveWorldIdentity(r)&&DriveWorldSource(r)&&MotionCopy(r.simulation+0x1C,&dt,4)&&dt==r.dt&&
           MotionCopy(r.simulation+0x18,&before,4)&&before==r.before&&MotionCopy(r.simulation+0x68,&active,1)&&active==1)r.started=true;
        else r={};
    }
    ReleaseSRWLockExclusive(&driveSourceLock);
}
uint64_t DriveWorldJoinBegin(uintptr_t world,uintptr_t queue,uint32_t auxiliary,uintptr_t caller){
    if(caller!=motionBase+0x3F75D2||auxiliary)return 0;
    AcquireSRWLockExclusive(&driveSourceLock);auto& r=driveWorld;uint64_t token=0;
    float before=0,dt=0;uint8_t active=0;
    if(r.pending&&r.started&&!r.joining&&world==r.world&&queue==r.queue&&DriveWorldIdentity(r)&&DriveWorldSource(r)&&
       MotionCopy(r.simulation+0x68,&active,1)&&active==1&&MotionCopy(r.simulation+0x18,&before,4)&&before==r.before&&
       MotionCopy(r.simulation+0x1C,&dt,4)&&dt==r.dt){
        r.joining=true;token=r.token;
    }else if(r.pending)r={};
    ReleaseSRWLockExclusive(&driveSourceLock);return token;
}
void DriveWorldJoined(uint64_t token,int result){
    if(!token)return;AcquireSRWLockExclusive(&driveSourceLock);auto& r=driveWorld;
    if(r.pending&&r.joining&&r.token==token){float after=0,dt=0;uint8_t active=0;
        //74EA10 advances+18 by+1C only on its successful completed world step.
        //Its error path reverses that update. Other simulation VTs are refused.
        const float expected=r.before+r.dt;
        if(result==0&&DriveWorldIdentity(r)&&DriveWorldSource(r)&&MotionCopy(r.simulation+0x68,&active,1)&&!active&&
           MotionCopy(r.simulation+0x18,&after,4)&&MotionCopy(r.simulation+0x1C,&dt,4)&&dt==r.dt&&
           std::isfinite(expected)&&expected>r.before&&after==expected){
            driveSource.integrated=r.source.sample;driveSource.integratedWorld=r.world;
            driveSource.integratedSimulation=r.simulation;driveSource.integratedTime=after;
        }
        r={};
    }
    ReleaseSRWLockExclusive(&driveSourceLock);
}
int __fastcall DriveWorldStep(void* world,void*,void* queue,float dt){
    const auto token=DriveWorldStart(reinterpret_cast<uintptr_t>(world),reinterpret_cast<uintptr_t>(queue),dt,reinterpret_cast<uintptr_t>(_ReturnAddress()));
    const int result=originalDriveWorldStep(world,queue,dt);DriveWorldStarted(token,result);return result;
}
int __fastcall DriveWorldJoin(void* world,void*,void* queue,uint32_t auxiliary){
    const auto token=DriveWorldJoinBegin(reinterpret_cast<uintptr_t>(world),reinterpret_cast<uintptr_t>(queue),auxiliary,reinterpret_cast<uintptr_t>(_ReturnAddress()));
    const int result=originalDriveWorldJoin(world,queue,auxiliary);DriveWorldJoined(token,result);return result;
}
void DriveSourcePhysicsCheckpoint(){
    AcquireSRWLockExclusive(&driveSourceLock);auto& s=driveSource;s.checkpoint=false;
    float time=0;
    if(s.actor.body&&!s.failed&&!s.activePhases&&!s.publishing&&!s.relocated&&!driveTicket.pending&&!driveWorld.pending&&
       alien_drive::Valid(s.integrated)&&alien_drive::Same(s.integrated,s.sample)&&DriveSourceCurrent(s)&&
       MotionWord(motionBase+0x130791C)==s.integratedWorld&&MotionWord(s.integratedWorld+8)==s.integratedSimulation&&
       MotionWord(s.integratedSimulation)==motionBase+0x1019364&&
       MotionCopy(s.integratedSimulation+0x18,&time,4)&&time==s.integratedTime&&
       MotionCopy(s.actor.body+0x70,s.checkpointRoot,12)&&MotionCopy(s.actor.physical+0x120,s.checkpointPhysics,12)&&
       npc_position::ValidVector(s.checkpointRoot)&&npc_position::ValidVector(s.checkpointPhysics)&&
       npc_position::Distance(s.checkpointRoot,s.checkpointPhysics)<=.10f)s.checkpoint=true;
    ReleaseSRWLockExclusive(&driveSourceLock);
}
bool DriveRead(uintptr_t entry,DriveOperands& o){
    o={};o.entry=entry;o.body=MotionWord(entry);if(!o.body)return false;
    double engine=0;float rate=0;uint8_t reset=0,alternate=0,contact=0;
    const auto auxiliary=MotionWord(entry+8),manager=MotionWord(motionBase+0x134EF40);
    if(!manager||!MotionCopy(motionBase+0x12410C0,&engine,8)||!MotionCopy(motionBase+0x1308850,&rate,4)||
       !std::isfinite(engine)||engine<0||engine>.25||!std::isfinite(rate)||rate<=0||
       !MotionCopy(o.body+0xB4,&o.oldY,4)||!MotionCopy(o.body+0xC4,&o.newY,4)||!MotionCopy(o.body+0x84,&o.addY,4)||
       !MotionCopy(o.body+0x262,o.flags,2)||!MotionCopy(entry+0xAA,&reset,1)||!MotionCopy(entry+0xAC,&alternate,1)||
       (alternate&&(!auxiliary||!MotionCopy(auxiliary+8,&contact,1))))return false;
    o.nativeDt=1.f/rate;o.engineDelta=static_cast<float>(engine);
    if(!std::isfinite(o.nativeDt)||o.nativeDt<=.001f||o.nativeDt>.1f||
       !std::isfinite(o.oldY)||!std::isfinite(o.newY)||!std::isfinite(o.addY))return false;
    // Native3F6890 does not require positive372F80: C0-B0 is divided by the
    // physics dt even on a zero animation step. Only the262 addend uses it.
    o.reset=reset!=0;o.alternate=alternate!=0;o.contact=contact!=0;
    o.ordinary=!reset&&MotionWord(manager+0xB8)!=2&&(!alternate||contact);
    // Match the original float operands, then accumulate in double so packet
    // coalescing does not discard native calls or grow float summation error.
    const float root=o.newY-o.oldY,add=o.flags[0]?o.addY*o.engineDelta:0.f;
    o.metres=double(root)+double(add);return std::isfinite(o.metres);
}
AlienReplicaSolverReceipt MotionSolverRead(const NpcPositionActor& actor,uintptr_t packet,const float* final,float dt,uint64_t token){
    AlienReplicaSolverReceipt p;
    // Original3FF9F8 updates the controller context, then784950 returns at
    //3FFA15. This exact final-setter caller retains the same packet/stack.
    // Cached784950/786D10 resolve registry+C, state+10 and registry+8+4*state.
    if(!actor.entry||MotionWord(actor.entry)!=actor.body||!packet||!final)return p;
    p.context=MotionWord(actor.entry+0x10);p.registry=MotionWord(p.context+0xC);p.state=MotionWord(p.context+0x10);
    if(!p.context||!p.registry||p.state>15)return {};
    p.stateObject=MotionWord(p.registry+8+4*p.state);const auto vt=MotionWord(p.stateObject),update=MotionWord(vt+0x18);
    if(vt<motionBase||vt-motionBase>=0x1F81000||update<motionBase||update-motionBase>=0x1F81000)return {};
    uint8_t filtered=0;
    if(!MotionCopy(p.context+0x34,&filtered,1)||!MotionCopy(p.stateObject+0x15,&p.stateFlags15,1)||
       !MotionCopy(p.stateObject+0x16,&p.stateFlags16,1)||!MotionCopy(p.context+0x38,&p.maxAcceleration,4)||
       !MotionCopy(p.context+0x3C,&p.maxSpeed,4)||!MotionCopy(p.context+0x40,&p.filterGain,4)||
       !MotionPoint(packet+0xA0,p.input)||!MotionPoint(reinterpret_cast<uintptr_t>(final),p.output)||
       !MotionPoint(packet+0x10,p.up)||!MotionPoint(packet+0x50,p.normal)||
       !MotionPoint(packet+0x60,p.surfaceVelocity)||!MotionPoint(packet+0xB0,p.gravity)||
       !std::isfinite(dt)||dt<=.001f||dt>.1f||!std::isfinite(p.maxSpeed)||
       !std::isfinite(p.maxAcceleration)||!std::isfinite(p.filterGain))return {};
    p.valid=true;p.filtered=filtered!=0;p.dt=dt;p.token=token;p.at=motionNow();p.thread=GetCurrentThreadId();
    p.id=actor.id;p.generation=actor.generation;p.body=uint32_t(actor.body);p.entry=uint32_t(actor.entry);p.packet=uint32_t(packet);
    p.vtableRva=uint32_t(vt-motionBase);p.updateRva=uint32_t(update-motionBase);p.supportKind=MotionWord(packet+0x40);
    return p;
}
bool DriveSourceCurrent(const DriveSource& s){const auto& a=s.actor;
    return a.body&&a.generation==CharacterSpawnGeneration()&&MotionWord(a.body)==motionBase+0xEF5D80&&
        MotionWord(a.body+0x50)==a.id&&MotionWord(a.body+0x54)==s.leaf&&MotionWord(a.body+0x58)==s.parent&&
        MotionWord(a.body+0x7C8)==s.link&&MotionWord(a.body+0x64)==s.profile&&MotionWord(s.profile+4)==1&&
        MotionWord(a.entry)==a.body&&MotionWord(a.entry+12)==s.wrapper&&MotionWord(s.wrapper+16)==a.physical&&
        MotionWord(a.physical)==motionBase+0x1013974;
}
void DrivePublish(const DriveSource& pin,const DriveOperands& o,uint32_t at){
    if(!pin.actor.body)return;AcquireSRWLockExclusive(&driveSourceLock);
    auto& s=driveSource;
    if(s.lease==pin.lease&&s.discontinuity==pin.discontinuity&&!s.failed){
        if(!DriveSourceCurrent(pin)){s.failed=true;}
        else{
            const auto mode=MotionWord(pin.actor.body+0x2CF0);
            alien_activity::Sample native;const bool backstage=mode==5&&MotionNativeActivity(pin.actor.body,native)&&
                MotionHidden(native)&&alien_activity::Targeted(native)&&MotionRequest5(pin.actor.body,native.actionType);
            const bool ordinary=o.ordinary&&(mode==1||mode==2||backstage)&&!(MotionWord(pin.actor.body+0x294)>>24)&&
                (MotionWord(pin.actor.body+0x33C)&65535)!=0;
            const bool gravity=ordinary&&o.flags[1]!=0;
            const auto previous=s.sample;auto next=previous;
            if(!next.sequence||s.relocated||ordinary!=previous.ordinary||uint32_t(at-previous.sourceMs)>250){
                if(previous.segment==UINT32_MAX){s.failed=true;ReleaseSRWLockExclusive(&driveSourceLock);return;}
                next={};next.segment=previous.segment+1;s.relocated=false;
            }
            if(previous.sequence==UINT32_MAX){s.failed=true;ReleaseSRWLockExclusive(&driveSourceLock);return;}
            next.sequence=previous.sequence+1;next.sourceMs=at;next.ordinary=ordinary;next.gravity=gravity;
            if(ordinary){next.displacement+=o.metres;next.simulationSeconds+=o.nativeDt;}
            if(!alien_drive::Valid(next))s.failed=true;else s.sample=next;
        }
    }
    ReleaseSRWLockExclusive(&driveSourceLock);
}
struct DriveScope {
    MotionRuntime runtime;MotionIntent input;uint64_t serial=0;
    DriveOperands operands;DriveSource source;
    uintptr_t packet=0;
    bool claimed=false,eligible=false,gravityVisited=false,yVisited=false,replaced=false,operandValid=false;
    bool neutral=false,horizontalSelected=false,clockObserved=false;
    float localInputY=0;double metres=0;
};
struct DriveSourcePhase {
    uint64_t lease=0;
    explicit DriveSourcePhase(const DriveSource& source){
        AcquireSRWLockExclusive(&driveSourceLock);
        if(source.actor.body&&source.lease==driveSource.lease&&!driveSource.failed){
            if(driveSource.activePhases==UINT32_MAX)driveSource.failed=true;
            else{lease=source.lease;++driveSource.activePhases;}
        }
        ReleaseSRWLockExclusive(&driveSourceLock);
    }
    ~DriveSourcePhase(){
        AcquireSRWLockExclusive(&driveSourceLock);
        if(lease&&driveSource.lease==lease&&driveSource.activePhases)--driveSource.activePhases;
        ReleaseSRWLockExclusive(&driveSourceLock);
    }
};
// As yawFrames: allocated on the controller-input threads' first DriveRun.
thread_local LazyScopeStack<DriveScope,16> driveFrames;thread_local unsigned driveDepth=0;
bool DriveOrdinaryAction(uintptr_t body){
    const auto action=MotionWord(body+0x36C);uint8_t type=0;
    if(!action||MotionWord(action+4)!=body||!MotionCopy(action+0x1A,&type,1))return false;
    const auto vt=MotionWord(action);
    // Native25BDD0 dispatches profile kind1 ordinary idle to256430: type1,
    // EAD858. The generic1/DBB428 yaw policy is not the Alien idle constructor.
    // Special2DA relocation selects01520/type77 instead and remains excluded.
    return (type==1&&vt==motionBase+0xEAD858)||NpcReplicaOrdinaryYawAction(motionBase,type,vt);
}
bool DriveEligible(const DriveScope& s){const auto& r=s.runtime;
    if(!s.claimed||s.input.close||!MotionFresh(s.input,motionNow())||!s.input.desired.health||s.input.desired.paired||
       !MotionModeSupported(s.input)||!s.input.trajectorySupported||MotionMissingDrive(s.input)||
       !s.input.activityValid||r.traversalDraining||r.speedOwned||r.row.held||
       PlayerHidingKillNativeOwns(r.owner.actor)||NpcPairedNativeOwned(r.owner.actor))return false;
    if(MotionHidden(s.input.activity)||s.input.activity.actionType==18)return MotionActivityOwner(r)&&r.baseline&&!r.verifying&&!r.correctionPending&&MotionVelocityGuard(r.owner);
    return MotionVisible(s.input.activity)&&r.requestType==9&&YawOwner(r)&&DriveOrdinaryAction(r.owner.actor.body);
}
bool DriveStationary(const DriveScope& s){const auto& r=s.runtime;const auto& in=s.input;
    return r.baseline&&!r.verifying&&!r.correctionPending&&!r.row.held&&in.activityValid&&MotionVisible(in.activity)&&
        !MotionMissingDrive(in)&&(!in.velocityValid||std::hypot(in.velocity[0],in.velocity[2])<=.05f)&&
        (!in.drive.valid||(std::fabs(in.velocity[1])<=.05f&&!r.driveCursor.count))&&
        std::hypot(in.desired.root[0]-r.row.root[0],in.desired.root[2]-r.row.root[2])<=.10f&&
        ((r.requestType==4&&MotionOwnedRequest(r))||(!r.requestType&&!r.handle.control&&MotionRequestsEmpty(r.owner.actor.body)));
}
bool DriveNeutral(const DriveScope& s){const auto& r=s.runtime;const auto now=motionNow();
    if(!s.claimed||s.input.close||r.fault||!r.gate||!s.input.desired.health||s.input.desired.paired||
       !AlienReplicaOwnerIdentity(r.owner.binding)||!MotionRetainedVelocityGuard(r)||
       r.traversalDraining||r.speedOwned||
       PlayerHidingKillNativeOwns(r.owner.actor)||NpcPairedNativeOwned(r.owner.actor))return false;
    if(MotionBirthOwner(r))return MotionFresh(s.input,now);
    // The native fixed-point proof suppresses only residual local root intent.
    // Original support/gravity remain active: their motion can still fail it.
    const bool proof=((!r.handle.control&&!r.requestType)||(r.requestType==5&&MotionActivityOwner(r)))&&
        (r.correctionPending||(r.verifying&&uint32_t(now-r.correctionAt)<=250)||
         (r.baseline&&r.handoff.pinned&&r.handoff.verified&&!r.handoff.active&&!r.handoff.failed&&uint32_t(now-r.handoff.verifiedAt)<=250));
    const bool heading=r.requestType==4&&YawOwner(r);
    const auto requestState=r.handle.request?MotionWord(r.handle.request+0xC):0;
    const bool ordinaryRequest=(r.requestType==4||r.requestType==9)&&MotionOwnedRequest(r)&&
        requestState>=1&&requestState<=6;
    // Native286D00 removes the manager's request and changes +C to3;
    //283470 may finish it at6 while our strong handle remains retained.
    // Pending1 and terminal3..6 cannot authorize motion. Hold their local
    // intent until the scheduler retires this exact handle, preserving debt.
    const bool requestBoundary=r.baseline&&ordinaryRequest&&requestState!=2;
    const bool stationary=DriveStationary(s);
    // Ordinary native deceleration can outlive our retired request. A new
    // host point may arrive after the scheduler selected idle but before this
    // input. Its velocity does not resurrect a type9 handle. Retain a genuine
    // neutral receipt until the next scheduler owns a new request; no source
    // command is spent and no moving physical application is acknowledged.
    const bool ordinaryIdle=!r.verifying&&!r.correctionPending&&!r.handoff.pinned&&
        r.activityValid&&MotionVisible(r.activity)&&s.input.activityValid&&MotionVisible(s.input.activity);
    const bool retired=r.baseline&&!r.handle.control&&!r.requestType&&
        (ordinaryIdle||!strcmp(r.row.state,"native_movement_finished"))&&MotionRequestsEmpty(r.owner.actor.body);
    const bool correctionWait=r.baseline&&!r.handle.control&&!r.requestType&&!r.verifying&&!r.correctionPending&&
        r.lastCorrection&&uint32_t(now-r.lastCorrection)<1000&&r.row.held&&
        !strcmp(r.row.state,"awaiting_native_correction_interval")&&MotionRequestsEmpty(r.owner.actor.body);
    // Expiration can precede the scheduler's cancellation phase. The exact
    // retained ordinary request must not reopen local root input in that gap.
    const bool hidden=MotionRetainedActivityOwner(r);
    if(!hidden&&!MotionModeSupported(s.input))return false;
    const bool stale=!MotionFresh(s.input,now)&&
        ((r.row.held&&!r.handle.control&&!r.requestType)||ordinaryRequest||hidden);
    const bool transition=hidden&&(r.row.held||(r.hidden77Owned&&s.input.activityValid&&MotionVisible(s.input.activity)));
    const bool awaitingCommand=r.baseline&&MotionMissingDrive(s.input)&&(ordinaryRequest||hidden);
    if(!stale&&(!MotionFresh(s.input,now)||(!proof&&!heading&&!transition&&!awaitingCommand&&!requestBoundary&&!stationary&&!retired&&!correctionWait)))return false;
    return hidden||DriveOrdinaryAction(r.owner.actor.body);
}
bool DriveKeepBaselineAnchor(const DriveScope& s){const auto& r=s.runtime;const auto now=motionNow();
    // A native AA bypass, or the bounded verified-to-following wait, does not
    // consume a host command. Retain only this reset's immutable cursor until
    // actual following can spend it; fresh packets cannot renew its deadline.
    if(s.claimed&&r.driveBaselinePinned&&!s.input.close&&MotionFresh(s.input,now)&&MotionBirthOwner(r))return true;
    if(!s.claimed||!r.driveBaselinePinned||s.input.close||r.fault||!r.gate||
       !MotionFresh(s.input,now)||!s.input.desired.health||s.input.desired.paired||
       !s.input.activityValid||!MotionModeSupported(s.input)||!s.input.trajectorySupported||
       !AlienReplicaOwnerIdentity(r.owner.binding)||!MotionVelocityGuard(r.owner)||
       r.traversalDraining||r.speedOwned||PlayerHidingKillNativeOwns(r.owner.actor)||NpcPairedNativeOwned(r.owner.actor))return false;
    const bool bounded=(r.birthVerified&&uint32_t(now-r.birth.factoryAt)<=250&&
            int32_t(s.input.presentationClock-r.driveCursor.time)<=0)||
        (r.verifying&&uint32_t(now-r.correctionAt)<=250)||
        (r.baseline&&r.handoff.pinned&&r.handoff.verified&&!r.handoff.failed&&
         uint32_t(now-r.handoff.verifiedAt)<=250&&uint32_t(now-r.handoff.correctedAt)<=500);
    return bounded&&(MotionActivityOwner(r)||DriveOrdinaryAction(r.owner.actor.body));
}
bool DriveKeepCommandCursor(const DriveScope& s){
    // A temporary action/AA/stale hold is not a new source segment. Do not
    // drop debt or re-prime the same continuous history on the next phase.
    return !s.input.close&&s.runtime.driveCursor.primed&&
        (s.runtime.baseline||s.runtime.driveCursor.count||s.runtime.driveReceipt.pending);
}
bool DriveCurrent(const DriveScope& s){
    AcquireSRWLockShared(&motionLock);const auto& slot=motionSlots[0];
    const bool current=slot.allocated&&slot.busy&&!slot.input.close&&slot.serial==s.serial&&
        slot.input.desired.epoch==s.input.desired.epoch&&slot.input.desired.incarnation==s.input.desired.incarnation&&
        slot.input.desired.health&&!slot.input.desired.paired;
    ReleaseSRWLockShared(&motionLock);return current&&(s.neutral?DriveNeutral(s):DriveEligible(s));
}
bool DriveObserveClock(DriveScope& s,NativeMotionClock& clock){
    // Neutral/AA input belongs to a real controller invocation. Advance only
    // the exact fresh owner's high-water mark and discard this interval; the
    // next following phase may use only its next genuine presentation delta.
    // Step retains its existing duplicate/rewind/gap/lifetime semantics.
    if(!MotionFresh(s.input,motionNow())||(!DriveNeutral(s)&&!DriveEligible(s))){
        s.runtime.velocityClock.Reset();return false;}
    auto& r=s.runtime;
    r.velocityClock.Step(s.input.desired.epoch,s.input.desired.incarnation,r.owner.actor.generation,s.input.presentationClock,clock);
    s.clockObserved=r.velocityClock.primed&&r.velocityClock.epoch==s.input.desired.epoch&&
        r.velocityClock.incarnation==s.input.desired.incarnation&&r.velocityClock.generation==r.owner.actor.generation;
    return s.clockObserved;
}
void DriveRecordPhase(uintptr_t entry,uint64_t serial,AlienReplicaDrivePhase phase,bool claimed){
    AcquireSRWLockExclusive(&motionLock);auto& slot=motionSlots[0];
    if(slot.allocated&&slot.serial==serial&&slot.runtime.owner.actor.entry==entry){
        phase.visits=slot.drivePhase.visits+1;phase.claims=slot.drivePhase.claims+claimed;
        phase.busy=slot.drivePhase.busy+(!claimed&&!strcmp(phase.reason,"native_owner_busy"));slot.drivePhase=phase;
    }
    ReleaseSRWLockExclusive(&motionLock);
}
uintptr_t __stdcall DriveGravityBranch(uint32_t original,const float* localY){
    if(driveDepth&&driveDepth<=std::size(driveFrames)){
        auto& s=driveFrames[driveDepth-1];
        // This is the original completed non-gravity input, before the native
        // branch adds physical Y/gravity. Use the function's own372F90 result
        // at packet+88; do not reconstruct its x87 reciprocal using SSE.
        float dt=0,value=0;
        if(s.operands.ordinary&&(s.eligible||s.source.actor.body)&&
           MotionCopy(s.packet+0x88,&dt,4)&&std::isfinite(dt)&&dt>.001f&&dt<=.1f&&
           MotionCopy(reinterpret_cast<uintptr_t>(localY),&value,4)&&std::isfinite(value)){
            s.operandValid=true;s.localInputY=value;s.operands.nativeDt=dt;
            s.operands.metres=double(value)*double(dt);
        }
        if(s.eligible&&DriveCurrent(s)){s.gravityVisited=true;
            // Full source vertical outcome includes its current-Y/gravity.
            // Do not add the receiver's copy a second time. No actor flag is
            // changed, and proof neutrality retains the original branch.
            if(!s.neutral&&s.input.drive.valid)return driveGravityOff;
        }
    }
    return original?driveGravityOn:driveGravityOff;
}
bool DriveReserveReturnedDebt(DriveScope& s,float dt,float y,float& x,float& z){
    auto& r=s.runtime;auto& receipt=r.driveReservation;receipt.selected=false;
    if(s.neutral||!s.input.drive.valid||!r.driveCursor.count||!std::isfinite(dt)||dt<=.001f||dt>.1f||
       !std::isfinite(y)||!std::isfinite(x)||!std::isfinite(z))return true;
    const auto& oldest=r.driveCursor.pending[0];
    if(!oldest.attempted||oldest.remaining*s.metres<=0||s.metres*double(y)<=0||
       std::fabs(s.metres)>alien_drive::NativeNormCap*double(dt)||
       std::fabs(double(y))>alien_drive::NativeNormCap)return true;
    if(!r.driveCursor.Check(motionNow())){MotionFault(r,r.driveCursor.reason);return false;}
    // The full unchanged Y remainder now fits one original native step.
    // Fresh planar intent must not repeatedly crowd it into a geometric tail.
    // Reduce only X/Z before support/solver; their final output and the native
    // coupled cap are still original, and only Returned can grant Y credit.
    // Bias the PLANAR budget inward by the existing native SIMD roundoff
    // allowance, never by increasing command epsilon, Y or the100 norm cap.
    const double cap=alien_drive::NativeNormCap-alien_drive::NativeNormRoundoff;
    const double planar=std::hypot(double(x),double(z));
    const double budget=std::sqrt((std::max)(0.,cap*cap-double(y)*double(y)));
    if(planar<=budget)return true;
    const float before[2]={x,z};
    const double scale=planar>0?budget/planar:0;
    x=static_cast<float>(double(x)*scale);z=static_cast<float>(double(z)*scale);
    // Conversion can round a component outward. One float ULP toward zero
    // preserves direction/sign and a finite bound, without touching Y.
    if(x)x=std::nextafter(x,0.f);if(z)z=std::nextafter(z,0.f);
    receipt.selected=true;++receipt.selections;receipt.atMs=motionNow();
    receipt.sourceMs=oldest.sourceMs;receipt.queuedAt=oldest.queuedAt;
    receipt.firstAttemptedAt=oldest.firstAttemptedAt;receipt.remainingMetres=oldest.remaining;
    receipt.inputY=y;memcpy(receipt.planarBefore,before,sizeof(before));
    receipt.planarAfter[0]=x;receipt.planarAfter[1]=z;
    return true;
}
bool DriveHorizontalOperand(DriveScope& s,float dt,float y,float& x,float& z){
    auto& r=s.runtime;const auto& in=s.input;const auto now=motionNow();
    x=z=0;float sourceX=0,sourceZ=0;NativeMotionClock clock;bool needed=false,hold=false;
    if(s.neutral){DriveObserveClock(s,clock);hold=true;++r.row.velocityHolds;}
    else{
        if(!MotionMeasure(r))return false;
        MotionTarget(r,in,now);MotionMeasure(r);MotionQueueCommand(r,in);
        const auto handoff=MotionSelectHandoff(r,in,now);
        if(handoff==AlienMotionHandoff::Decision::Expired){MotionFault(r,"baseline_follow_handoff_expired");return false;}
        const bool held=r.fault||!MotionLiving(r.owner)||handoff==AlienMotionHandoff::Decision::Wait||
            !MotionFresh(in,now)||!in.desired.health||in.desired.paired||r.row.held||!in.trajectorySupported||!MotionModeSupported(in);
        const bool moving=in.velocityValid&&std::hypot(in.velocity[0],in.velocity[2])>.05f;
        const bool idle=!moving&&std::hypot(r.row.target[0]-r.row.root[0],r.row.target[2]-r.row.root[2])<=.10f;
        if(held){DriveObserveClock(s,clock);hold=true;}
        else if(idle){r.velocityClock.Step(in.desired.epoch,in.desired.incarnation,r.owner.actor.generation,in.presentationClock,clock);hold=true;}
        else if(((r.requestType==9&&MotionOwnedRequest(r))||MotionActivityOwner(r))&&r.row.rootPhysicsError<=.10f&&
            (r.row.error<=.75f||handoff==AlienMotionHandoff::Decision::Following||MotionCommandAdmission(r,in)||MotionPhysicalFollowing(r,in)||MotionActionHandoffAllows(r,in))){
            // This input ends at the selected source point. Once a genuine
            // previous controller/physical receipt exists, advance between
            // those two source points and correct the prior point's residual.
            // Correcting the new endpoint AND adding its velocity interval
            // advances the same source movement twice (199 hidden overshoot).
            const bool completed=MotionCompletedHorizontal(r,in,x,z);
            r.velocityClock.Step(in.desired.epoch,in.desired.incarnation,r.owner.actor.generation,in.presentationClock,clock);
            if(!completed)MotionDesiredHorizontal(r,in,x,z);
            sourceX=x;sourceZ=z;needed=x!=0||z!=0;
            // World-space velocity to this exact physics input interval. The
            // original solver and100-norm cap own the resultant vector; raw Y
            // exceeding100 must not erase X/Z. Only an already-attempted
            // remainder fitting this step can reserve its unchanged Y share.
            if(needed&&!NativeMotionClockVelocity(motionBase,MotionCopy,dt,y,x,z,clock,false)){x=z=0;hold=true;}
        }else{r.velocityClock.Reset();hold=true;}
        if(hold)++r.row.velocityHolds;
    }
    auto& p=r.row.velocityProbe;const auto previous=p;
    p.engineDelta=clock.engineDelta;p.previousEngineDelta=previous.engineDelta;
    p.clockRatio=clock.ratio;p.previousClockRatio=previous.clockRatio;p.nativeRate=clock.rate;p.readNativeDt=clock.readStep;
    p.presentationClockMs=in.presentationClock;p.presentationElapsedMs=clock.presentationElapsedMs;
    p.previousPresentationElapsedMs=previous.presentationElapsedMs;p.clockNeeded=needed;p.clockValid=clock.valid;
    p.clockHold=hold;p.nativeLimited=false;p.clockHolds+=hold;
    p.sourceRequested[0]=sourceX;p.sourceRequested[1]=0;p.sourceRequested[2]=sourceZ;
    return !r.fault&&std::isfinite(x)&&std::isfinite(z)&&DriveReserveReturnedDebt(s,dt,y,x,z);
}
void DriveGroundFragment(DriveScope& s,float dt){
    const auto& r=s.runtime;const auto& p=r.solver;const auto& a=r.owner.actor;
    // Original3F4250 projects positive up velocity above the native .001
    // threshold onto a flat support plane. Coalescing accepted source commands
    // can cross that threshold even though each host input stayed below it.
    // Offer a bounded prefix through the ORIGINAL solver; keep all remaining
    // ledger intervals, clocks and deadlines. Only returned actual Y earns credit.
    if(s.neutral||!s.runtime.driveValid||!s.input.drive.sample.gravity||s.metres<=0||
       !std::isfinite(dt)||dt<=.001f||dt>.1f||r.requestType!=9||!MotionOwnedRequest(r)||
       MotionWord(r.handle.request+0xC)!=2||!s.input.activityValid||!MotionVisible(s.input.activity)||
       !p.valid||!p.returned||!p.token||p.thread!=GetCurrentThreadId()||uint32_t(motionNow()-p.returnedAt)>250||
       p.id!=a.id||p.generation!=a.generation||p.body!=a.body||p.entry!=a.entry||
       p.state!=0||p.vtableRva!=0xEF8F94||p.updateRva!=0x3F4250||p.filtered||p.stateFlags16||
       MotionWord(a.entry+0x10)!=p.context||MotionWord(p.context+0xC)!=p.registry||
       MotionWord(p.context+0x10)!=p.state||MotionWord(p.registry+8)!=p.stateObject||
       MotionWord(p.stateObject)!=motionBase+p.vtableRva||MotionWord(motionBase+p.vtableRva+0x18)!=motionBase+p.updateRva)return;
    uint8_t flags15=0,flags16=0,filtered=0;float threshold=0;
    if(!MotionCopy(p.stateObject+0x15,&flags15,1)||!MotionCopy(p.stateObject+0x16,&flags16,1)||
       !MotionCopy(p.context+0x34,&filtered,1)||flags15!=p.stateFlags15||flags16||filtered||
       !MotionCopy(motionBase+0xDBB1A0,&threshold,4)||threshold!=.001f)return;
    for(unsigned axis=0;axis<3;++axis){
        const float up=axis==1?1.f:0.f;
        if(p.up[axis]!=up||p.normal[axis]!=up||p.surfaceVelocity[axis]!=0||
           !std::isfinite(p.gravity[axis])||(axis!=1&&p.gravity[axis]!=0))return;
    }
    // Playback suppresses duplicate receiver gravity because the source
    // command already includes it; its original packet therefore has zero
    // gravity. The same native projection also applies to downward gravity.
    if(p.gravity[1]>0)return;
    // Round toward zero so the float operand cannot cross the original
    // comparison. This does not alter the native constant or contact state.
    const double prefix=double(std::nextafter(threshold,0.f))*double(dt);
    if(s.metres>prefix)s.metres=prefix;
}
void __stdcall DriveYOperand(float* input){
    if(!driveDepth||driveDepth>std::size(driveFrames))return;auto& s=driveFrames[driveDepth-1];
    if(!s.eligible)return;s.yVisited=true;float dt=0,incoming=0;
    if(!s.gravityVisited||!s.operandValid||!DriveCurrent(s)||!MotionCopy(s.packet+0x88,&dt,4)||dt!=s.operands.nativeDt||
       !MotionCopy(reinterpret_cast<uintptr_t>(input),&incoming,4)||!std::isfinite(incoming)){
        MotionFault(s.runtime,"native_vertical_input_phase_changed");return;
    }
    // Modify only the original stack-local operand BEFORE3F6B07 publishes its
    // packet and BEFORE the wrapper support query3F6B77 / solver784950. The
    // full-outcome playback suppresses duplicate gravity; neutral proof keeps
    // the original branch and preserves its contribution exactly.
    DriveGroundFragment(s,dt);
    const double gravityPart=double(incoming)-double(s.localInputY);
    const double replacement=gravityPart+s.metres/dt;const auto value=static_cast<float>(replacement);
    float x=0,z=0;
    if(!std::isfinite(replacement)||!std::isfinite(value)||!DriveHorizontalOperand(s,dt,value,x,z)||
       !DriveCurrent(s)||!MotionPut(reinterpret_cast<uintptr_t>(input)-4,x)||
       !MotionPut(reinterpret_cast<uintptr_t>(input)+4,z)||!MotionPut(reinterpret_cast<uintptr_t>(input),value)){
        MotionFault(s.runtime,"native_vertical_input_write_failed");return;
    }
    s.horizontalSelected=true;s.replaced=true;s.runtime.driveMetres=static_cast<float>(s.metres);s.runtime.driveInputY=value;s.runtime.driveNativeDt=dt;
}
__declspec(naked) void DriveGravityGate(){
    // Original CMP+JE are replaced together. The displaced comparison's flags
    // survive both continuations; scratch RET changes only the local branch.
    __asm cmp byte ptr [esp+13h],0
    __asm lea esp,[esp-4]
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm mov eax,[ebx+32]
    __asm shr eax,6
    __asm xor eax,1
    __asm and eax,1
    // Scratch4 + saved36 + originalESP34h = savedEBX5Ch.
    __asm lea edx,[ebx+5Ch]
    __asm push edx
    __asm push eax
    __asm call DriveGravityBranch
    __asm mov [ebx+36],eax
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm ret
}
__declspec(naked) void DriveYGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm lea eax,[ebx+58h]
    __asm push eax
    __asm call DriveYOperand
    __asm fxrstor [esp]
    __asm mov esp,ebx
    // Saved36bytes + originalESP34h is58h. Load AFTER restoring SSE.
    __asm movss xmm1,dword ptr [ebx+58h]
    __asm popad
    __asm popfd
    __asm jmp dword ptr [driveYResume]
}
void DriveRun(void* nativeEntry,void* packet,uintptr_t caller){
    const auto entry=reinterpret_cast<uintptr_t>(nativeEntry);
    driveFrames.Ensure();
    // Every nesting level suspends its parent even for an unrelated actor.
    const auto depth=++driveDepth;
    struct Pop {~Pop(){--driveDepth;}} pop;
    if(depth<=std::size(driveFrames))driveFrames[depth-1]={};
    if(depth>std::size(driveFrames)||caller!=motionBase+0x3FF97B){originalDriveInput(nativeEntry,packet);return;}
    auto& s=driveFrames[depth-1];s.packet=reinterpret_cast<uintptr_t>(packet);
    const bool birthCandidate=AlienLifecycleNativeBirthControllerPending(entry);
    AcquireSRWLockShared(&motionLock);bool replica=motionSlots[0].allocated&&motionSlots[0].runtime.owner.actor.entry==entry;
    auto replicaSerial=motionSlots[0].serial;ReleaseSRWLockShared(&motionLock);
    AcquireSRWLockShared(&driveSourceLock);if(driveSource.actor.entry==entry)s.source=driveSource;ReleaseSRWLockShared(&driveSourceLock);
    if(!replica&&!s.source.actor.body&&!birthCandidate){originalDriveInput(nativeEntry,packet);return;}
    MotionExecution execution;if(!execution.section){
        if(replica){AlienReplicaDrivePhase phase;phase.sampledMs=motionNow();phase.thread=GetCurrentThreadId();phase.reason="native_manager_unavailable";
            DriveRecordPhase(entry,replicaSerial,phase,false);}
        originalDriveInput(nativeEntry,packet);return;}
    const bool read=DriveRead(entry,s.operands);
    // Native actor initialization can replace idle1 with hidden idle77 after
    // the scheduler. Pin at the exact ordinary controller entry, and retain
    // this same CATHODE scope through submission, slot claim and original
    // return. The initial AA bypass neither submits nor verifies birth.
    if(birthCandidate&&read&&s.operands.ordinary){
        AlienLifecycleNativeBirthControllerPhase(entry);
        AcquireSRWLockShared(&motionLock);
        replica=motionSlots[0].allocated&&motionSlots[0].runtime.owner.actor.entry==entry;
        replicaSerial=motionSlots[0].serial;ReleaseSRWLockShared(&motionLock);
    }
    DriveSourcePhase sourcePhase(s.source);const auto at=motionNow();
    if(replica){s.claimed=MotionTake(0,s.runtime,s.input,s.serial);
        if(s.claimed){
            // A later original input phase supersedes the previous step even
            // if it is neutral, skipped, or selects the same packet again.
            s.runtime.physicalStep={};
            if(s.runtime.driveReceipt.pending&&!s.input.close)MotionFault(s.runtime,"native_drive_final_receipt_missing");
            if(!s.input.close&&!s.runtime.driveCursor.Check(at))MotionFault(s.runtime,s.runtime.driveCursor.reason);
            s.neutral=read&&s.operands.ordinary&&DriveNeutral(s);
            s.eligible=read&&s.operands.ordinary&&s.runtime.owner.actor.entry==entry&&(s.neutral||DriveEligible(s));
            if(s.eligible){
                ++s.runtime.driveCalls;
                const bool spent=!s.neutral&&s.runtime.driveCursor.Offer(s.input.drive,at,s.metres);
                if(s.runtime.driveCursor.failed){MotionFault(s.runtime,s.runtime.driveCursor.reason);s.eligible=false;s.metres=0;}
                if(s.neutral){if(!DriveKeepBaselineAnchor(s)&&!DriveKeepCommandCursor(s)){s.runtime.driveCursor.Reset();s.runtime.driveBaselinePinned=false;}++s.runtime.driveNeutral;}
                else s.runtime.driveBaselinePinned=false;
                s.runtime.driveValid=!s.neutral&&s.input.drive.valid;s.runtime.driveGravity=s.runtime.driveValid?s.input.drive.sample.gravity:s.operands.flags[1]!=0;
                s.runtime.driveSequence=s.input.drive.sample.sequence;s.runtime.driveSegment=s.input.drive.sample.segment;s.runtime.driveSourceMs=s.input.drive.time;
                if(!spent){s.metres=0;++s.runtime.driveHolds;}
            }else{if(!DriveKeepBaselineAnchor(s)&&!DriveKeepCommandCursor(s)){s.runtime.driveCursor.Reset();s.runtime.driveBaselinePinned=false;}s.runtime.driveValid=false;}
        }
        AlienReplicaDrivePhase phase;phase.sampledMs=at;phase.thread=GetCurrentThreadId();phase.read=read;
        phase.ordinary=s.operands.ordinary;phase.reset=s.operands.reset;phase.alternate=s.operands.alternate;phase.contact=s.operands.contact;
        phase.engineDelta=std::isfinite(s.operands.engineDelta)?s.operands.engineDelta:0;
        if(s.operands.body){
            phase.mode=MotionWord(s.operands.body+0x2CF0);const auto action=MotionWord(s.operands.body+0x36C),vt=MotionWord(action);uint8_t type=0;
            if(action&&MotionCopy(action+0x1A,&type,1)){phase.actionType=type;if(vt>=motionBase)phase.actionVtableRva=uint32_t(vt-motionBase);}
        }
        phase.sourceMode=s.input.sourceMode;phase.sourceAgeMs=s.claimed?uint32_t(at-s.input.receivedAt):0;
        phase.eligible=s.eligible;phase.neutral=s.neutral;
        if(s.claimed){phase.ownerState=s.runtime.row.state;phase.requestType=s.runtime.requestType;phase.requestOwned=MotionOwnedRequest(s.runtime);
            phase.requestState=phase.requestOwned?MotionWord(s.runtime.handle.request+0xC):0;}
        phase.reason=!s.claimed?"native_owner_busy":!read?"native_input_operands_unreadable":
            !s.operands.ordinary?(s.operands.reset?"native_reset_skip":s.operands.alternate&&!s.operands.contact?"native_alternate_no_contact":"native_input_mode_skipped"):
            s.neutral?"neutral_original_gravity":s.eligible?"host_final_command":!DriveOrdinaryAction(s.operands.body)?"native_action_not_admitted":"native_owner_or_timeline_guard";
        DriveRecordPhase(entry,replicaSerial,phase,s.claimed);
    }
    originalDriveInput(nativeEntry,packet);
    if(s.eligible){
        float inputY=0;
        if(!s.gravityVisited||!s.yVisited||!s.replaced||!DriveCurrent(s)||
           !MotionCopy(s.packet+0xA4,&inputY,4)||!std::isfinite(inputY))MotionFault(s.runtime,"native_vertical_input_readback_failed");
        // The native support query is allowed to change its packet. Preserve
        // that result; only original return + operand visitation are receipts,
        // not an assertion that collision or final position has converged.
        else{if(s.runtime.driveValid)++s.runtime.driveApplied;s.runtime.driveNativeResultY=inputY;
            if(s.horizontalSelected&&!s.runtime.fault){
                const auto action=MotionWord(s.runtime.owner.actor.body+0x36C);uint32_t revision=0;
                if(!AlienLifecycleNativeActionRevision(s.runtime.owner.actor,action,revision)||motionDriveReceiptSerial==UINT64_MAX)
                    MotionFault(s.runtime,"native_drive_final_receipt_identity_missing");
                else{s.runtime.driveReceipt={};auto& receipt=s.runtime.driveReceipt;
                    receipt.pending=true;receipt.birth=s.runtime.birthPending;receipt.token=++motionDriveReceiptSerial;
                    receipt.horizontal=!s.neutral;receipt.neutral=s.neutral;receipt.clockObserved=s.clockObserved;receipt.inputDt=s.operands.nativeDt;
                    receipt.stationary=s.neutral&&DriveStationary(s);
                    receipt.receivedAt=s.input.receivedAt;receipt.presentationTime=s.input.presentationClock;
                    receipt.packet=s.packet;receipt.action=action;receipt.actionRevision=revision;
                    receipt.thread=GetCurrentThreadId();receipt.at=at;receipt.offered=s.metres;
                    if(receipt.horizontal||receipt.stationary){
                        receipt.selectedSource=s.input.desired;
                        receipt.selectedDrive=s.input.drive;
                        receipt.handoffCorrectedAt=s.runtime.handoff.correctedAt;receipt.handoffVerifiedAt=s.runtime.handoff.verifiedAt;
                        receipt.sourceActionRevision=s.input.activity.actionRevision;receipt.sourceMode=s.input.sourceMode;
                        receipt.sourceActionType=s.input.activity.actionType;
                        receipt.sourceExtrapolationMs=s.input.extrapolationMs;receipt.sourcePredictionMs=s.runtime.row.predictionMs;
                        receipt.sourceHiddenFlags=uint8_t(s.input.activity.hiddenBody|(s.input.activity.hiddenMode<<1)|(s.input.activity.hidden77<<2));
                    }
                }
            }
        }
    }
    bool skipped=false;
    if(s.claimed&&!s.eligible&&read&&!s.operands.ordinary&&!s.input.close&&!s.runtime.fault&&s.runtime.gate&&
       s.runtime.owner.actor.entry==entry&&AlienReplicaOwnerIdentity(s.runtime.owner.binding)&&
       MotionRetainedVelocityGuard(s.runtime)&&s.runtime.requestType!=1&&!s.runtime.traversalDraining&&!s.runtime.speedOwned&&
       !PlayerHidingKillNativeOwns(s.runtime.owner.actor)&&!NpcPairedNativeOwned(s.runtime.owner.actor)){
        // AA/alternate input is a named native bypass, not permission to reuse
        // an earlier host interval. Its unchanged final tuple still receives
        // an exact one-use outer-call ticket; it earns no command credit.
        float dt=0;uint32_t revision=0;const auto action=MotionWord(s.runtime.owner.actor.body+0x36C);
        if(MotionCopy(s.packet+0x88,&dt,4)&&std::isfinite(dt)&&dt>.001f&&dt<=.1f&&
           AlienLifecycleNativeActionRevision(s.runtime.owner.actor,action,revision)&&motionDriveReceiptSerial!=UINT64_MAX){
            NativeMotionClock clock;DriveObserveClock(s,clock);
            auto& probe=s.runtime.row.velocityProbe;probe.presentationClockMs=s.input.presentationClock;
            probe.previousPresentationElapsedMs=probe.presentationElapsedMs;probe.presentationElapsedMs=clock.presentationElapsedMs;
            probe.clockNeeded=probe.clockValid=probe.nativeLimited=false;probe.clockHold=true;++probe.clockHolds;
            memset(probe.sourceRequested,0,sizeof(probe.sourceRequested));
            auto& receipt=s.runtime.driveReceipt;receipt={};receipt.pending=true;receipt.skipped=true;skipped=true;
            receipt.clockObserved=s.clockObserved;receipt.presentationTime=s.input.presentationClock;
            receipt.token=++motionDriveReceiptSerial;receipt.packet=s.packet;receipt.action=action;receipt.actionRevision=revision;
            receipt.thread=GetCurrentThreadId();receipt.at=at;receipt.inputDt=dt;receipt.receivedAt=s.input.receivedAt;
        }else MotionFault(s.runtime,"native_skipped_input_receipt_missing");
    }
    if(s.claimed&&!s.eligible&&!skipped)s.runtime.velocityClock.Reset();
    // Scheduling can inspect an anchor repeatedly, but every real input visit
    // spends it. A later phase needs its own setter and physical readback.
    if(s.claimed){s.runtime.followStep={};s.runtime.actionHandoff={};}
    if(s.claimed)MotionCommit(0,s.serial,s.runtime);
    if(s.source.actor.body){
        AcquireSRWLockExclusive(&driveSourceLock);
        if(driveSource.lease==s.source.lease&&driveSource.discontinuity==s.source.discontinuity&&!driveSource.failed){
            // Every outer call must retire its own final native velocity
            // receipt. A missing/recursive phase cannot be overwritten by a
            // later invocation at a recycled native stack address.
            if(!read||(s.operands.ordinary&&!s.operandValid)||driveTicket.pending||driveTicketSerial==UINT64_MAX||!DriveSourceCurrent(s.source))driveSource.failed=true;
            else{driveTicket={};driveTicket.pending=true;driveTicket.source=s.source;driveTicket.operands=s.operands;
                driveTicket.packet=s.packet;driveTicket.sampledMs=at;driveTicket.thread=GetCurrentThreadId();driveTicket.token=++driveTicketSerial;}
        }
        ReleaseSRWLockExclusive(&driveSourceLock);
    }
}
void __fastcall DriveInput(void* entry,void*,void* packet){DriveRun(entry,packet,reinterpret_cast<uintptr_t>(_ReturnAddress()));}
bool MotionDriveInstall(){
    if(motionDriveInstalled)return true;
    const uint8_t prologue[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0};
    const uint8_t gravity[]={0x80,0x7C,0x24,0x13,0,0x74,0x4C},y[]={0xF3,0x0F,0x10,0x4C,0x24,0x34};uint8_t actual[7]{};
    const uint8_t worldStep[]={0x56,0x8B,0xF1,0x83,0x7E,0x50,0},worldJoin[]={0x8B,0x54,0x24,0x08,0x56};
    if(!MotionCopy(motionBase+0x3F6890,actual,sizeof(prologue))||memcmp(actual,prologue,sizeof(prologue))||
       !MotionCopy(motionBase+0x3F6A4F,actual,sizeof(gravity))||memcmp(actual,gravity,sizeof(gravity))||
       !MotionCopy(motionBase+0x3F6AD8,actual,sizeof(y))||memcmp(actual,y,sizeof(y))||
       !MotionCopy(motionBase+0x742850,actual,sizeof(worldStep))||memcmp(actual,worldStep,sizeof(worldStep))||
       !MotionCopy(motionBase+0x7411B0,actual,sizeof(worldJoin))||memcmp(actual,worldJoin,sizeof(worldJoin)))return false;
    driveGravityOn=motionBase+0x3F6A56;driveGravityOff=motionBase+0x3F6AA2;driveYResume=motionBase+0x3F6ADE;void* unused=nullptr;
    motionDriveInstalled=HookFunction(reinterpret_cast<void*>(motionBase+0x3F6A4F),reinterpret_cast<void*>(&DriveGravityGate),&unused)&&
        HookFunction(reinterpret_cast<void*>(motionBase+0x3F6AD8),reinterpret_cast<void*>(&DriveYGate),&unused)&&
        HookFunction(reinterpret_cast<void*>(motionBase+0x3F6890),reinterpret_cast<void*>(&DriveInput),reinterpret_cast<void**>(&originalDriveInput))&&
        HookFunction(reinterpret_cast<void*>(motionBase+0x742850),reinterpret_cast<void*>(&DriveWorldStep),reinterpret_cast<void**>(&originalDriveWorldStep))&&
        HookFunction(reinterpret_cast<void*>(motionBase+0x7411B0),reinterpret_cast<void*>(&DriveWorldJoin),reinterpret_cast<void**>(&originalDriveWorldJoin));
    return motionDriveInstalled;
}
}
void AlienReplicaNativeObserveSource(const NpcPositionActor* actor){
    MotionExecution execution;AcquireSRWLockExclusive(&driveSourceLock);
    if(actor&&driveSource.actor.body&&ActorSame(*actor,driveSource.actor)){ReleaseSRWLockExclusive(&driveSourceLock);return;}
    driveSource={};driveTicket={};driveWorld={};driveSource.lease=++driveSourceLease;
    if(actor&&execution.section){auto& s=driveSource;s.actor=*actor;s.leaf=MotionWord(actor->body+0x54);s.parent=MotionWord(actor->body+0x58);
        s.link=MotionWord(actor->body+0x7C8);s.profile=MotionWord(actor->body+0x64);s.wrapper=MotionWord(actor->entry+12);
        if(!DriveSourceCurrent(s))s.failed=true;
    }
    ReleaseSRWLockExclusive(&driveSourceLock);
}
bool AlienReplicaNativeCaptureDrive(const NpcPositionActor& actor,alien_drive::Sample& out,bool* failed){
    out={};if(failed)*failed=false;AcquireSRWLockExclusive(&driveSourceLock);
    if(driveTicket.pending&&driveTicket.source.lease==driveSource.lease&&uint32_t(motionNow()-driveTicket.sampledMs)>250)driveSource.failed=true;
    const bool same=ActorSame(actor,driveSource.actor);if(failed)*failed=same&&driveSource.failed;
    const bool valid=same&&!driveSource.failed&&alien_drive::Valid(driveSource.sample)&&uint32_t(motionNow()-driveSource.sample.sourceMs)<=250;
    if(valid)out=driveSource.sample;ReleaseSRWLockExclusive(&driveSourceLock);return valid;
}
bool AlienReplicaNativeCaptureDriveAtRoot(const NpcPositionActor& actor,alien_drive::Sample& out,bool* failed){
    out={};if(failed)*failed=false;MotionExecution execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&driveSourceLock);auto& source=driveSource;
    const bool same=ActorSame(actor,source.actor);
    if(same&&driveTicket.pending&&driveTicket.source.lease==source.lease&&uint32_t(motionNow()-driveTicket.sampledMs)>250)source.failed=true;
    if(same&&driveWorld.pending&&driveWorld.source.lease==source.lease&&uint32_t(motionNow()-driveWorld.at)>250){source.failed=true;driveWorld={};}
    if(same&&!source.failed&&!DriveSourceCurrent(source))source.failed=true;
    if(failed)*failed=same&&source.failed;
    float root[3]{},physical[3]{},simulationTime=0;
    const bool valid=same&&!source.failed&&!source.activePhases&&!source.publishing&&!source.relocated&&!driveWorld.pending&&source.checkpoint&&
        !(driveTicket.pending&&driveTicket.source.lease==source.lease)&&alien_drive::Valid(source.sample)&&
        alien_drive::Same(source.sample,source.integrated)&&uint32_t(motionNow()-source.sample.sourceMs)<=250&&
        MotionWord(motionBase+0x130791C)==source.integratedWorld&&MotionWord(source.integratedWorld+8)==source.integratedSimulation&&
        MotionWord(source.integratedSimulation)==motionBase+0x1019364&&
        MotionCopy(source.integratedSimulation+0x18,&simulationTime,4)&&simulationTime==source.integratedTime&&
        MotionCopy(actor.body+0x70,root,12)&&MotionCopy(actor.physical+0x120,physical,12)&&
        !memcmp(root,source.checkpointRoot,12)&&!memcmp(physical,source.checkpointPhysics,12)&&
        !memcmp(actor.root,source.checkpointRoot,12)&&!memcmp(actor.physics,source.checkpointPhysics,12);
    if(valid)out=source.sample;ReleaseSRWLockExclusive(&driveSourceLock);return valid;
}
void AlienReplicaNativeSourceRelocated(const NpcPositionActor& actor){
    AcquireSRWLockExclusive(&driveSourceLock);
    if(ActorSame(actor,driveSource.actor)){
        if(driveSource.discontinuity==UINT64_MAX)driveSource.failed=true;else ++driveSource.discontinuity;
        driveSource.relocated=true;driveSource.checkpoint=false;driveSource.integrated={};driveTicket={};driveWorld={};
    }
    ReleaseSRWLockExclusive(&driveSourceLock);
}
bool AlienReplicaNativeSourceVelocityCandidate(uintptr_t wrapper,uintptr_t caller){
    if(!motionDriveInstalled||caller!=motionBase+0x3FFB7C)return false;
    AcquireSRWLockShared(&driveSourceLock);const bool same=driveSource.actor.body&&driveSource.wrapper==wrapper;
    ReleaseSRWLockShared(&driveSourceLock);return same;
}
uint64_t AlienReplicaNativeSourceVelocityBegin(uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt){
    if(caller!=motionBase+0x3FFB7C)return 0;AcquireSRWLockExclusive(&driveSourceLock);auto& p=driveTicket;uint64_t token=0;
    if(p.pending&&!p.inflight&&!driveSource.failed&&p.source.lease==driveSource.lease&&
       p.source.discontinuity==driveSource.discontinuity&&p.source.wrapper==wrapper){
        // Same outer3FEFE0 stack: input packetESP+3A0, final limited vector
        // ESP+120. Matching address, thread, body and lease pin this invocation.
        bool valid=p.thread==GetCurrentThreadId()&&uint32_t(motionNow()-p.sampledMs)<=250&&DriveSourceCurrent(p.source)&&
            p.packet>=0x280&&reinterpret_cast<uintptr_t>(velocity)==p.packet-0x280&&
            std::isfinite(dt)&&dt>.001f&&dt<=.1f&&MotionCopy(reinterpret_cast<uintptr_t>(velocity),p.finalInput,16);
        for(unsigned i=0;i<3;++i)valid=valid&&std::isfinite(p.finalInput[i]);
        const double norm=std::sqrt(double(p.finalInput[0])*p.finalInput[0]+double(p.finalInput[1])*p.finalInput[1]+double(p.finalInput[2])*p.finalInput[2]);
        valid=valid&&norm<=alien_drive::NativeNormCap+alien_drive::NativeNormRoundoff;
        if(valid){p.finalDt=dt;p.inflight=true;token=p.token;
            p.solver=MotionSolverRead(p.source.actor,p.packet,p.finalInput,dt,p.token);
        }else driveSource.failed=true;
    }
    ReleaseSRWLockExclusive(&driveSourceLock);return token;
}
void AlienReplicaNativeSourceVelocityReturned(uint64_t token){
    if(!token)return;DriveTicket completed;bool publish=false;
    AcquireSRWLockExclusive(&driveSourceLock);auto& p=driveTicket;
    if(p.pending&&p.inflight&&p.token==token&&p.source.lease==driveSource.lease&&
       p.source.discontinuity==driveSource.discontinuity&&!driveSource.failed){
        float actual[4]{};bool valid=p.thread==GetCurrentThreadId()&&uint32_t(motionNow()-p.sampledMs)<=250&&DriveSourceCurrent(p.source)&&
            MotionCopy(p.source.actor.physical+0x1B0,actual,16);
        //785160 skips its store when XYZ are epsilon-equal (comparison mask7).
        // W is not part of that condition and may legitimately retain its old
        // value. Neither W nor an inferred setter call authorizes displacement.
        for(unsigned i=0;i<3;++i)valid=valid&&std::isfinite(actual[i])&&std::fabs(actual[i]-p.finalInput[i])<=.001f;
        if(valid){p.solver.returned=p.solver.valid;p.solver.returnedAt=motionNow();driveSource.solver=p.solver;
            completed=p;completed.operands.nativeDt=p.finalDt;
            completed.operands.metres=double(actual[1])*double(p.finalDt);publish=true;driveSource.publishing=true;
        }else driveSource.failed=true;
        p={};
    }
    ReleaseSRWLockExclusive(&driveSourceLock);
    // Publication rechecks the exact enrolled lease after releasing the
    // bookkeeping lock; it never calls native code while holding that lock.
    if(publish){
        DrivePublish(completed.source,completed.operands,completed.sampledMs);
        AcquireSRWLockExclusive(&driveSourceLock);
        if(driveSource.lease==completed.source.lease)driveSource.publishing=false;
        ReleaseSRWLockExclusive(&driveSourceLock);
    }
}
namespace {
bool MotionFinalDriveOwner(const MotionRuntime& r,const MotionIntent& in,const MotionDriveReceipt& receipt){
    if(in.close||r.fault||!r.gate||!in.desired.health||in.desired.paired||
       !AlienReplicaOwnerIdentity(r.owner.binding)||!MotionRetainedVelocityGuard(r)||
       r.requestType==1||r.traversalDraining||r.speedOwned||PlayerHidingKillNativeOwns(r.owner.actor)||NpcPairedNativeOwned(r.owner.actor))return false;
    if(receipt.birth)return MotionBirthOwner(r);
    if(receipt.skipped)return true;
    if(receipt.neutral){DriveScope scope;scope.claimed=true;scope.runtime=r;scope.input=in;return DriveNeutral(scope);}
    return MotionFresh(in,motionNow())&&uint32_t(motionNow()-receipt.receivedAt)<=250&&
        r.baseline&&!r.verifying&&!r.correctionPending&&receipt.horizontal&&
        (MotionActivityOwner(r)||(r.requestType==9&&YawOwner(r)&&DriveOrdinaryAction(r.owner.actor.body)));
}
bool MotionFinalDriveOwner(const MotionRuntime& r,const MotionIntent& in){return MotionFinalDriveOwner(r,in,r.driveReceipt);}
bool MotionFinalAction(const MotionRuntime& r,const MotionDriveReceipt& p){
    uint32_t revision=0;
    return p.action&&MotionWord(r.owner.actor.body+0x36C)==p.action&&MotionWord(p.action+4)==r.owner.actor.body&&
        AlienLifecycleNativeActionRevision(r.owner.actor,p.action,revision)&&revision==p.actionRevision;
}
bool MotionFinalAction(const MotionRuntime& r){return MotionFinalAction(r,r.driveReceipt);}
bool MotionCompletedStepCurrent(const MotionRuntime& r,const MotionIntent& in,const MotionDriveReceipt& p){
    if(!p.token||!p.pending||!p.inflight||(!p.horizontal&&!p.stationary)||p.birth||p.skipped||!r.velocityClock.primed||
       p.handoffCorrectedAt!=r.handoff.correctedAt||p.handoffVerifiedAt!=r.handoff.verifiedAt||
       r.velocityClock.epoch!=r.owner.binding.epoch||r.velocityClock.incarnation!=r.owner.binding.incarnation||
       r.velocityClock.generation!=r.owner.actor.generation||
       r.velocityClock.previousMs!=p.presentationTime||!MotionFinalDriveOwner(r,in,p)||!MotionFinalAction(r,p))return false;
    const auto now=motionNow();const auto& source=p.selectedSource;
    const auto flags=uint8_t(in.activity.hiddenBody|(in.activity.hiddenMode<<1)|(in.activity.hidden77<<2));
    const auto sourceAge=int32_t(now-source.sampleTimeMs);
    if(uint32_t(now-p.returnedAt)>250||uint32_t(now-p.at)>250||!npc_position::Valid(source)||
       sourceAge<-50||sourceAge>250||int32_t(p.presentationTime-source.sampleTimeMs)<0||uint32_t(p.presentationTime-source.sampleTimeMs)>250||
       source.epoch!=r.owner.binding.epoch||source.incarnation!=r.owner.binding.incarnation||
       !npc_position::SamePath(source.path,r.owner.actor.path)||!source.health||source.paired||
       !in.activityValid||p.sourceActionRevision!=in.activity.actionRevision||p.sourceActionType!=in.activity.actionType||
       p.sourceActionRevision!=r.activity.actionRevision||p.sourceActionType!=r.activity.actionType||
       p.sourceMode!=in.sourceMode||p.sourceHiddenFlags!=flags)return false;
    return true;
}
bool MotionReturnedStepCurrent(const MotionRuntime& r,const MotionIntent& in,const MotionDriveReceipt& p){
    return p.horizontal&&!p.neutral&&r.row.rootPhysicsError<=.10f&&MotionCompletedStepCurrent(r,in,p);
}
bool MotionCompletedHorizontal(const MotionRuntime& r,const MotionIntent& in,float& x,float& z){
    if(MotionActionHandoffAllows(r,in)){
        const auto interval=uint32_t(in.presentationClock-r.actionHandoff.previousClock);
        if(!interval||interval>250)return false;
        const float seconds=interval*.001f;
        x=(in.desired.root[0]-r.row.root[0])/seconds;z=(in.desired.root[2]-r.row.root[2])/seconds;
        const float speed=std::hypot(x,z);if(speed>12.f){x*=12.f/speed;z*=12.f/speed;}
        return std::isfinite(x)&&std::isfinite(z);
    }
    const auto& p=r.followStep;const auto& a=p.selectedSource;const auto& b=in.desired;
    if(r.handoff.pinned||!MotionReturnedStepCurrent(r,in,p)||!MotionFresh(in,motionNow())||
       !in.trajectorySupported||!MotionModeSupported(in)||p.sourceExtrapolationMs||p.sourcePredictionMs||
       in.extrapolationMs||r.row.predictionMs||memcmp(r.followRoot,r.row.root,12)||memcmp(r.followPhysics,r.row.physics,12)||
       npc_position::Distance(a.root,r.row.root)>.75f)return false;
    const auto elapsed=uint32_t(b.sampleTimeMs-a.sampleTimeMs),interval=uint32_t(in.presentationClock-p.presentationTime);
    if(!interval||interval>250||elapsed>250||a.epoch!=b.epoch||a.incarnation!=b.incarnation||
       !npc_position::SamePath(a.path,b.path)||!b.health||b.paired)return false;
    if(!elapsed){if(memcmp(a.root,b.root,12))return false;}
    else if(!MotionNativeSourceStep(p,in)&&
        (std::hypot(b.root[0]-a.root[0],b.root[2]-a.root[2])>12.f*(elapsed*.001f)+.001f||
         std::fabs(b.root[1]-a.root[1])>3.f*(elapsed*.001f)+.001f))return false;
    const float seconds=interval*.001f;
    // Repay the actual preceding residual in this new input interval, subject
    // to the unchanged12m/s and native100 caps. A proportional tail can leave
    // unused native capacity after a capped step while the source keeps moving.
    // These are real endpoints; no extra predicted movement is introduced.
    x=(b.root[0]-r.row.root[0])/seconds;
    z=(b.root[2]-r.row.root[2])/seconds;
    const float speed=std::hypot(x,z);
    if(speed>12.f){x*=12.f/speed;z*=12.f/speed;}
    // A held source point contributes zero advance, while its genuine physical
    // residual can still converge. No source clock or native command is renewed.
    return std::isfinite(x)&&std::isfinite(z);
}
bool MotionNativeSourceStep(const MotionDriveReceipt& p,const MotionIntent& in){
    const auto& a=p.selectedSource;const auto& b=in.desired;
    const auto& first=p.selectedDrive;const auto& last=in.drive;
    const auto elapsed=uint32_t(b.sampleTimeMs-a.sampleTimeMs);
    const bool scripted=in.activity.actionType==18&&AlienActivityDescriptorValid(in.activity.descriptor);
    const bool hidden=MotionHidden(in.activity)&&alien_activity::Targeted(in.activity);
    const auto flags=uint8_t(in.activity.hiddenBody|(in.activity.hiddenMode<<1)|(in.activity.hidden77<<2));
    if(!p.token||!p.horizontal||p.neutral||p.skipped||p.birth||(!scripted&&!hidden)||
       !in.activityValid||p.sourceActionType!=in.activity.actionType||p.sourceActionRevision!=in.activity.actionRevision||
       p.sourceMode!=in.sourceMode||p.sourceHiddenFlags!=flags||
       !npc_position::Valid(a)||!npc_position::Valid(b)||a.epoch!=b.epoch||a.incarnation!=b.incarnation||
       !npc_position::SamePath(a.path,b.path)||!a.health||a.paired||!b.health||b.paired||
       !elapsed||elapsed>250||p.sourceExtrapolationMs||p.sourcePredictionMs||in.extrapolationMs||
       !first.valid||!last.valid||!alien_drive::Valid(first.sample)||!alien_drive::Valid(last.sample)||
       first.sample.segment!=last.sample.segment||int32_t(last.time-first.time)<0||uint32_t(last.time-first.time)>250)return false;
    const double seconds=last.sample.simulationSeconds-first.sample.simulationSeconds;
    const double x=double(b.root[0])-a.root[0],y=double(b.root[1])-a.root[1],z=double(b.root[2])-a.root[2];
    const double command=last.sample.displacement-first.sample.displacement;
    // The source's returned native command clock bounds this authored step.
    // Physical convergence to the previous point is required separately;
    // simulation time or a command return alone never means world travel.
    return seconds>0&&seconds<=.25&&std::fabs(y-command)<=.35&&
        std::sqrt(x*x+y*y+z*z)<=(alien_drive::NativeNormCap+alien_drive::NativeNormRoundoff)*seconds+.0001;
}
bool MotionPhysicalFollowing(const MotionRuntime& r,const MotionIntent& in){
    const auto& p=r.followStep;
    if(r.handoff.pinned||!MotionReturnedStepCurrent(r,in,p)||!in.trajectorySupported||
       !MotionModeSupported(in)||p.sourceExtrapolationMs||p.sourcePredictionMs||in.extrapolationMs||r.row.predictionMs||
       r.row.error>FollowingCorrectionMetres||
       memcmp(r.followRoot,r.row.root,12)||memcmp(r.followPhysics,r.row.physics,12))return false;
    const auto elapsed=uint32_t(in.desired.sampleTimeMs-p.selectedSource.sampleTimeMs);
    const auto clockElapsed=uint32_t(in.presentationClock-p.presentationTime);
    if(!elapsed||elapsed>250||!clockElapsed||clockElapsed>250)return false;
    const float seconds=elapsed*.001f;
    // Align the correction comparison with the last actually executed source
    // point. Only a measured newer source interval explains the new target;
    // no predicted time, command credit, or accumulated physical error is added.
    if(npc_position::Distance(p.selectedSource.root,r.row.root)>.75f)return false;
    if(MotionActivityOwner(r)&&MotionNativeSourceStep(p,in)&&MotionCommandPhase(r,in)&&MotionCommandSelection(in)&&
       r.driveCursor.primed&&!r.driveCursor.failed&&r.driveCursor.segment==in.drive.sample.segment&&
       r.driveCursor.time==in.drive.time&&r.driveCursor.displacement==in.drive.sample.displacement&&
       (!r.driveCursor.count||uint32_t(motionNow()-r.driveCursor.pending[0].queuedAt)<=250))return true;
    return in.velocityValid&&std::fabs(r.row.target[1]-r.row.root[1])<=.75f&&
        std::hypot(in.desired.root[0]-p.selectedSource.root[0],in.desired.root[2]-p.selectedSource.root[2])<=12.f*seconds+.001f&&
        std::fabs(in.desired.root[1]-p.selectedSource.root[1])<=3.f*seconds+.001f;
}
void MotionHandoffPhysicalReadback(MotionRuntime& r,const MotionIntent& in){
    const auto p=r.physicalStep;r.physicalStep={};
    if(!p.token)return;
    r.followStep={};
    if(MotionCompletedStepCurrent(r,in,p)){
        MotionPublishApplication(r,p.selectedSource,p.receivedAt,p.at,p.returnedAt,p.token,false,
            p.sourceActionRevision,p.sourceActionType,p.sourceHiddenFlags,p.sourceMode,p.actionRevision);
    }
    if(!MotionReturnedStepCurrent(r,in,p))return;
    const auto now=motionNow();const auto& source=p.selectedSource;
    // Original785160 proved the command, not travel. Only this later native
    // root/physics observation can close the unchanged .75m envelope. Keep the
    // original receive/verification clocks; a late successful-looking point
    // must still fail the same250ms/500ms handoff deadlines.
    if(npc_position::Distance(source.root,r.row.root)>.75f)return;
    if(r.handoff.active&&r.handoff.pinned&&r.handoff.verified&&!r.handoff.failed&&
       p.handoffCorrectedAt==r.handoff.correctedAt&&p.handoffVerifiedAt==r.handoff.verifiedAt){
        const float noVelocity[3]{};
        if(r.handoff.Select(source,r.owner.actor.generation,now,p.receivedAt,false,noVelocity,r.row.root,r.row.rootPhysicsError)==
           AlienMotionHandoff::Decision::Expired)MotionFault(r,"baseline_follow_handoff_expired");
    }
    if(!r.fault&&!r.handoff.pinned&&!p.sourceExtrapolationMs&&!p.sourcePredictionMs){
        r.followStep=p;memcpy(r.followRoot,r.row.root,12);memcpy(r.followPhysics,r.row.physics,12);
    }
}
}
uint64_t AlienReplicaNativeVelocityBegin(uintptr_t wrapper,uintptr_t caller,const float* sourceVelocity,const float* sentVelocity,float dt){
    if(caller!=motionBase+0x3FFB7C||!sourceVelocity||!sentVelocity)return 0;
    MotionRuntime r;MotionIntent in;uint64_t serial=0;if(!MotionTake(0,r,in,serial))return 0;
    auto& p=r.driveReceipt;uint64_t token=0;
    if(p.pending&&!p.inflight&&r.owner.wrapper==wrapper){
        float source[3]{};
        bool valid=p.packet>=0x280&&reinterpret_cast<uintptr_t>(sourceVelocity)==p.packet-0x280&&
            p.thread==GetCurrentThreadId()&&uint32_t(motionNow()-p.at)<=250&&MotionFinalDriveOwner(r,in)&&MotionFinalAction(r)&&
            std::isfinite(dt)&&dt>.001f&&dt<=.1f&&dt==p.inputDt&&
            MotionCopy(reinterpret_cast<uintptr_t>(sourceVelocity),source,sizeof(source))&&
            MotionCopy(reinterpret_cast<uintptr_t>(sentVelocity),p.sent,sizeof(p.sent));
        for(unsigned i=0;i<3;++i)valid=valid&&std::isfinite(source[i])&&std::isfinite(p.sent[i]);
        const double norm=std::sqrt(double(p.sent[0])*p.sent[0]+double(p.sent[1])*p.sent[1]+double(p.sent[2])*p.sent[2]);
        valid=valid&&p.sent[1]==source[1]&&norm<=alien_drive::NativeNormCap+alien_drive::NativeNormRoundoff;
        if(valid){p.inflight=true;p.dt=dt;token=p.token;p.solver=MotionSolverRead(r.owner.actor,p.packet,p.sent,dt,p.token);}
        else if(!in.close)MotionFault(r,"native_drive_final_dispatch_changed");
    }
    MotionCommit(0,serial,r);return token;
}
void AlienReplicaNativeVelocityReturned(uint64_t token){
    if(!token)return;MotionRuntime r;MotionIntent in;uint64_t serial=0;if(!MotionTake(0,r,in,serial))return;
    auto& p=r.driveReceipt;
    if(p.pending&&p.inflight&&p.token==token){
        if(!in.close&&!r.fault){
            float actual[3]{};bool valid=p.thread==GetCurrentThreadId()&&uint32_t(motionNow()-p.at)<=250&&
                MotionFinalDriveOwner(r,in)&&MotionFinalAction(r)&&MotionCopy(r.owner.actor.physical+0x1B0,actual,sizeof(actual));
            // XYZ epsilon-no-op is authentic785160 behavior; W is not an
            // acceptance lane. Same exact physical wrapper is pinned twice.
            for(unsigned i=0;i<3;++i)valid=valid&&std::isfinite(actual[i])&&std::fabs(actual[i]-p.sent[i])<=.001f;
            if(!valid)MotionFault(r,"native_drive_final_readback_changed");
            else if(p.birth)r.birthControllerReturned=true;
            else if(!p.neutral&&!p.skipped&&r.driveValid&&!r.driveCursor.Accept(p.offered,double(actual[1])*double(p.dt),motionNow()))
                MotionFault(r,r.driveCursor.reason);
            if(valid){p.solver.returned=p.solver.valid;p.solver.returnedAt=motionNow();r.solver=p.solver;}
            if(valid&&p.horizontal&&r.handoff.active&&(actual[0]!=0||actual[2]!=0))++r.handoff.velocitySelections;
            if(valid&&!r.fault&&!p.skipped&&(p.horizontal||p.stationary)){
                r.physicalStep=p;r.physicalStep.returnedAt=motionNow();
            }
        }
        r.driveReceipt={};
    }
    MotionCommit(0,serial,r);
}
bool AlienReplicaNativeSubmitDrive(const AlienReplicaOwnerBinding& binding,const alien_drive::Sample& sample,uint32_t receivedAt){
    if(!motionDriveInstalled||!alien_drive::Valid(sample)||uint32_t(motionNow()-receivedAt)>250||!AlienReplicaOwnerIdentity(binding))return false;
    MotionExecution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&motionLock);auto& s=motionSlots[0];
    const bool identity=s.allocated&&!s.input.close&&!s.runtime.fault&&ActorSame(binding.actor,s.runtime.owner.actor)&&
        s.runtime.owner.binding.authority==binding.authority&&s.runtime.owner.binding.self==binding.self&&
        s.runtime.owner.binding.epoch==binding.epoch&&s.runtime.owner.binding.incarnation==binding.incarnation;
    if(!identity){ReleaseSRWLockExclusive(&motionLock);return false;}
    const alien_drive::Sample* previous=nullptr,*next=nullptr;
    for(unsigned i=0;i<s.rawDriveCount;++i){const auto& row=s.rawDrives[i];
        if(row.sample.sequence==sample.sequence){const bool same=alien_drive::Same(row.sample,sample);ReleaseSRWLockExclusive(&motionLock);return same;}
        if(npc_position::Newer(sample.sequence,row.sample.sequence)){if(!previous||npc_position::Newer(row.sample.sequence,previous->sequence))previous=&row.sample;}
        else if(!next||npc_position::Newer(next->sequence,row.sample.sequence))next=&row.sample;
    }
    alien_drive::Buffer proof;bool accepted=(!previous||proof.Push(*previous))&&proof.Push(sample)&&(!next||proof.Push(*next));
    const bool newest=!s.lastDrive.sequence||npc_position::Newer(sample.sequence,s.lastDrive.sequence);
    if(accepted&&newest)accepted=s.drive.Push(sample);
    if(accepted){
        if(s.rawDriveCount==s.rawDrives.size()){std::move(s.rawDrives.begin()+1,s.rawDrives.end(),s.rawDrives.begin());--s.rawDriveCount;}
        s.rawDrives[s.rawDriveCount++]={sample,receivedAt};
        if(newest){s.driveReceivedAt=receivedAt;s.lastDrive=sample;}
    }
    ReleaseSRWLockExclusive(&motionLock);return accepted;
}
bool AlienReplicaNativeSubmitRelocation(const AlienReplicaOwnerBinding& binding,const alien_relocation::Event& event,uint32_t receivedAt){
    if(!AlienReplicaNativeAvailable()||!alien_relocation::Valid(event)||uint32_t(motionNow()-receivedAt)>250||
       !AlienReplicaOwnerIdentity(binding))return false;
    MotionExecution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&motionLock);auto& s=motionSlots[0];
    if(s.allocated){
        if(s.input.close||!ActorSame(binding.actor,s.runtime.owner.actor)||!(s.runtime.owner.binding.epoch==binding.epoch)||
           s.runtime.owner.binding.incarnation!=binding.incarnation||s.runtime.fault){ReleaseSRWLockExclusive(&motionLock);return false;}
        if(event.revision==s.runtime.relocationApplied.revision){const auto same=alien_relocation::Same(event,s.runtime.relocationApplied);ReleaseSRWLockExclusive(&motionLock);return same;}
        if(event.revision<=s.runtime.relocationApplied.revision||
           (s.input.relocation.revision>s.runtime.relocationApplied.revision)){
            const auto same=alien_relocation::Same(event,s.input.relocation);ReleaseSRWLockExclusive(&motionLock);return same;
        }
    }else{
        MotionOwner owner;if(!MotionPin(binding,owner)){ReleaseSRWLockExclusive(&motionLock);return false;}
        s={};s.allocated=true;s.serial=++motionSerial;s.runtime.owner=owner;
        auto& row=s.runtime.row;row.path=binding.actor.path;row.id=binding.actor.id;row.generation=binding.actor.generation;
        row.incarnation=binding.incarnation;row.active=true;row.state="native_relocation_queued";
    }
    auto clock=motionTimelineClock;
    if(!clock.Observe(binding.epoch,event.sourceMs,receivedAt)){ReleaseSRWLockExclusive(&motionLock);return false;}
    motionTimelineClock=clock;s.input.relocation=event;s.input.relocationReceivedAt=receivedAt;
    ReleaseSRWLockExclusive(&motionLock);return true;
}
AlienReplicaNativeSnapshot AlienReplicaNativeRead(){
    AlienReplicaNativeSnapshot out;out.available=AlienReplicaNativeAvailable();out.movementAvailable=motionInstalled;
    out.correctionAvailable=motionInstalled&&motionReset;out.velocityAvailable=motionVelocityInstalled;out.headingAvailable=motionYawInstalled&&motionCreateHeading;
    out.traversalAvailable=AlienTraversalNativeAvailable()&&motionCreatePath;
    AcquireSRWLockShared(&motionLock);const auto& s=motionSlots[0];out.busy=s.allocated||s.busy;out.bound=s.allocated;out.baseline=s.allocated&&s.runtime.baseline;
    out.failed=s.runtime.fault;out.binding=s.runtime.owner.binding;out.row=s.runtime.row;out.row.movingHeading=s.movingHeading;
    out.handoff=s.runtime.handoff;
    out.relocationApplied=s.runtime.relocationApplied;
    const auto& d=s.runtime;out.driveAvailable=motionDriveInstalled;out.driveValid=d.driveValid;out.driveGravity=d.driveGravity;
    out.birthPending=d.birthPending;out.birthVerified=d.birthVerified;out.birthControllerReturned=d.birthControllerReturned;
    out.birthAlignmentRequired=d.birthAlignmentRequired;out.birthAlignmentIssued=d.birthAlignmentIssued;
    out.birthAlignmentReturned=d.birthAlignmentReturned;out.birthAlignmentVerified=d.birthAlignmentVerified;
    out.birthAlignmentAt=d.birthAlignmentAt;out.birthAlignmentTicks=d.birthAlignmentTicks;
    out.birthSourceMs=d.birth.source.sampleTimeMs;out.birthFactoryAt=d.birth.factoryAt;out.birthSequence=d.birth.source.sequence;
    out.birthAction=uint32_t(d.birthAction);out.birthActionRevision=d.birthActionRevision;
    out.driveReturned=d.driveCursor.returned;out.driveLimited=d.driveCursor.limited;out.driveDebtIntervals=d.driveCursor.count;
    out.driveDebtMetres=d.driveCursor.Debt();out.driveCreditedMetres=d.driveCursor.credited;out.driveAcceptedMetres=d.driveCursor.lastAccepted;
    out.driveCalls=d.driveCalls;out.driveApplied=d.driveApplied;out.driveHolds=d.driveHolds;out.driveNeutral=d.driveNeutral;out.driveSequence=d.driveSequence;
    out.driveSegment=d.driveSegment;out.driveSourceMs=d.driveSourceMs;out.driveMetres=d.driveMetres;out.driveInputY=d.driveInputY;
    out.driveNativeResultY=d.driveNativeResultY;out.driveNativeDt=d.driveNativeDt;
    out.drivePhase=s.drivePhase;
    out.application=d.application;
    out.application.valid=out.application.valid&&s.allocated&&!s.input.close&&!d.fault&&!d.row.held&&d.gate&&
        uint32_t(motionNow()-out.application.receivedAt)<=250&&uint32_t(motionNow()-out.application.readbackAt)<=250;
    out.row.applied=out.application.valid;
    out.driveReservation=d.driveReservation;
    out.solver=d.solver;
    out.activity=d.activity;out.nativeActivity=d.nativeActivity;out.activityReadbackValid=s.allocated&&d.activityReadbackValid;
    out.activityValid=s.allocated&&!s.input.close&&!d.fault&&d.activityApplied;out.hidden77Owned=s.allocated&&d.hidden77Owned;
    out.scriptedOwned=s.allocated&&d.scriptedOwned;out.nativeIncarnationValid=s.allocated&&d.nativeIncarnationValid;
    out.nativeTargetMatches=d.nativeTargetMatches;out.typedRequestOwned=s.allocated&&d.typedRequestOwned;out.sourceMode=d.activityMode;out.nativeMode=d.nativeMode;
    out.activityTransition=d.activityTransition;out.activityEnterCalls=d.activityEnterCalls;out.activityExitCalls=d.activityExitCalls;out.activityVerified=d.activityVerified;
    out.appliedSequence=s.runtime.haveAppliedSequence?s.runtime.lastAppliedSequence:0;
    out.traversalOwned=s.allocated&&(s.runtime.requestType==1||s.runtime.traversalDraining||s.runtime.speedOwned);out.traversalApplied=s.runtime.traversalApplied;
    out.row.owned=s.allocated&&s.runtime.gate;out.row.ownedRequests=s.runtime.handle.control?1:0;out.state=s.runtime.row.state;
    ReleaseSRWLockShared(&motionLock);
    AcquireSRWLockShared(&driveSourceLock);out.sourceSolver=driveSource.solver;ReleaseSRWLockShared(&driveSourceLock);return out;
}
namespace {
std::string SolverJson(const AlienReplicaSolverReceipt& p){std::ostringstream s;s<<std::setprecision(9);
    s<<"{\"valid\":"<<(p.valid?"true":"false")<<",\"returned\":"<<(p.returned?"true":"false")
     <<",\"token\":\""<<p.token<<"\",\"at\":"<<p.at<<",\"returnedAt\":"<<p.returnedAt<<",\"thread\":"<<p.thread
     <<",\"id\":"<<p.id<<",\"generation\":"<<p.generation<<",\"body\":"<<p.body<<",\"entry\":"<<p.entry<<",\"packet\":"<<p.packet
     <<",\"context\":"<<p.context<<",\"registry\":"<<p.registry<<",\"state\":"<<p.state<<",\"stateObject\":"<<p.stateObject
     <<",\"vtableRva\":"<<p.vtableRva<<",\"updateRva\":"<<p.updateRva<<",\"supportKind\":"<<p.supportKind
     <<",\"stateFlags15\":"<<unsigned(p.stateFlags15)<<",\"stateFlags16\":"<<unsigned(p.stateFlags16)
     <<",\"filtered\":"<<(p.filtered?"true":"false")<<",\"maxSpeed\":"<<p.maxSpeed<<",\"maxAcceleration\":"<<p.maxAcceleration
     <<",\"filterGain\":"<<p.filterGain<<",\"dt\":"<<p.dt;
    const auto vector=[&](const char* name,const float* a){s<<",\""<<name<<"\":["<<a[0]<<','<<a[1]<<','<<a[2]<<']';};
    vector("input",p.input);vector("output",p.output);vector("up",p.up);vector("normal",p.normal);
    vector("surfaceVelocity",p.surfaceVelocity);vector("gravity",p.gravity);s<<'}';return s.str();
}
}
std::string AlienReplicaNativeJson(){
    const auto v=AlienReplicaNativeRead();const auto& r=v.row;const auto& p=v.application;std::ostringstream s;s<<std::setprecision(9);
    s<<"{\"available\":"<<(v.available?"true":"false")<<",\"bound\":"<<(v.bound?"true":"false")<<",\"busy\":"<<(v.busy?"true":"false")
     <<",\"baseline\":"<<(v.baseline?"true":"false")<<",\"failed\":"<<(v.failed?"true":"false")<<",\"state\":\""<<v.state<<"\",\"id\":"<<r.id
     <<",\"generation\":"<<r.generation<<",\"incarnation\":"<<r.incarnation<<",\"sequence\":"<<r.sequence<<",\"ownedRequests\":"<<r.ownedRequests
     <<",\"appliedSequence\":"<<v.appliedSequence
     <<",\"error\":"<<r.error<<",\"rootPhysicsError\":"<<r.rootPhysicsError<<",\"corrected\":"<<r.corrected<<",\"verified\":"<<r.correctionVerified
     <<",\"headingError\":"<<r.headingError<<",\"headingApplied\":"<<r.movingHeading.applied<<",\"headingVerified\":"<<r.movingHeading.verified
     <<",\"velocityCalls\":"<<r.velocityCalls<<",\"velocityHolds\":"<<r.velocityHolds
     <<",\"application\":{\"valid\":"<<(p.valid?"true":"false")<<",\"baseline\":"<<(p.baseline?"true":"false")<<",\"token\":\""<<p.token<<"\""
     <<",\"sequence\":"<<p.source.sequence<<",\"sourceMs\":"<<p.source.sampleTimeMs
     <<",\"inputAt\":"<<p.inputAt<<",\"returnedAt\":"<<p.returnedAt<<",\"readbackAt\":"<<p.readbackAt<<",\"receivedAt\":"<<p.receivedAt
     <<",\"sourceActionRevision\":"<<p.sourceActionRevision<<",\"nativeActionRevision\":"<<p.nativeActionRevision
     <<",\"sourceActionType\":"<<unsigned(p.sourceActionType)<<",\"sourceHiddenFlags\":"<<unsigned(p.sourceHiddenFlags)<<",\"sourceMode\":"<<p.sourceMode
     <<",\"target\":["<<p.source.root[0]<<','<<p.source.root[1]<<','<<p.source.root[2]<<"],\"root\":["<<p.root[0]<<','<<p.root[1]<<','<<p.root[2]
     <<"],\"physics\":["<<p.physics[0]<<','<<p.physics[1]<<','<<p.physics[2]<<"],\"targetYawValid\":"<<(p.source.yawValid?"true":"false")
     <<",\"targetYaw\":"<<p.source.yaw<<",\"bodyYaw\":"<<p.bodyYaw<<",\"yawReadbackValid\":"<<(p.yawReadbackValid?"true":"false")<<"}"
     <<",\"birth\":{\"pending\":"<<(v.birthPending?"true":"false")<<",\"verified\":"<<(v.birthVerified?"true":"false")
     <<",\"controllerReturned\":"<<(v.birthControllerReturned?"true":"false")<<",\"sourceMs\":"<<v.birthSourceMs
     <<",\"factoryAt\":"<<v.birthFactoryAt<<",\"sequence\":"<<v.birthSequence
     <<",\"action\":"<<v.birthAction<<",\"actionRevision\":"<<v.birthActionRevision
     <<",\"alignmentRequired\":"<<(v.birthAlignmentRequired?"true":"false")
     <<",\"alignmentIssued\":"<<(v.birthAlignmentIssued?"true":"false")
     <<",\"alignmentReturned\":"<<(v.birthAlignmentReturned?"true":"false")
     <<",\"alignmentVerified\":"<<(v.birthAlignmentVerified?"true":"false")
     <<",\"alignmentAt\":"<<v.birthAlignmentAt<<",\"alignmentTicks\":"<<v.birthAlignmentTicks<<"}"
     <<",\"activity\":{\"readbackValid\":"<<(v.activityReadbackValid?"true":"false")<<",\"applied\":"<<(v.activityValid?"true":"false")
     <<",\"sourceMs\":"<<v.activity.sourceMs<<",\"sourceActionType\":"<<unsigned(v.activity.actionType)
     <<",\"sourceActionRevision\":"<<v.activity.actionRevision<<",\"nativeActionRevision\":"<<v.nativeActivity.actionRevision
     <<",\"nativeIncarnationValid\":"<<(v.nativeIncarnationValid?"true":"false")
     <<",\"sourceMode\":"<<v.sourceMode<<",\"nativeMode\":"<<v.nativeMode
     <<",\"sourceTarget\":["<<v.activity.target[0]<<','<<v.activity.target[1]<<','<<v.activity.target[2]<<"]"
     <<",\"nativeTarget\":["<<v.nativeActivity.target[0]<<','<<v.nativeActivity.target[1]<<','<<v.nativeActivity.target[2]<<"]"
     <<",\"sourceSpeedIndex\":"<<v.activity.speedIndex<<",\"nativeSpeedIndex\":"<<v.nativeActivity.speedIndex
     <<",\"nativeTargetMatches\":"<<(v.nativeTargetMatches?"true":"false")<<",\"typedRequestOwned\":"<<(v.typedRequestOwned?"true":"false")
     <<",\"scriptedOwned\":"<<(v.scriptedOwned?"true":"false")
     <<",\"sourceHiddenBody\":"<<(v.activity.hiddenBody?"true":"false")<<",\"sourceHiddenMode\":"<<(v.activity.hiddenMode?"true":"false")
     <<",\"sourceHidden77\":"<<(v.activity.hidden77?"true":"false")<<",\"nativeActionType\":"<<unsigned(v.nativeActivity.actionType)
     <<",\"nativeHiddenBody\":"<<(v.nativeActivity.hiddenBody?"true":"false")<<",\"nativeHiddenMode\":"<<(v.nativeActivity.hiddenMode?"true":"false")
     <<",\"nativeHidden77\":"<<(v.nativeActivity.hidden77?"true":"false")<<",\"sampledMs\":"<<v.nativeActivity.sourceMs
     <<",\"hiddenOwned\":"<<(v.hidden77Owned?"true":"false")<<",\"transition\":"<<(v.activityTransition?"true":"false")
     <<",\"enterCalls\":"<<v.activityEnterCalls<<",\"exitCalls\":"<<v.activityExitCalls<<",\"verified\":"<<v.activityVerified<<"}"
     <<",\"solver\":"<<SolverJson(v.solver)<<",\"sourceSolver\":"<<SolverJson(v.sourceSolver)
     <<",\"nativeDrive\":{\"available\":"<<(v.driveAvailable?"true":"false")<<",\"valid\":"<<(v.driveValid?"true":"false")
     <<",\"gravity\":"<<(v.driveGravity?"true":"false")<<",\"calls\":"<<v.driveCalls<<",\"applied\":"<<v.driveApplied<<",\"holds\":"<<v.driveHolds
     <<",\"neutral\":"<<v.driveNeutral
     <<",\"returned\":"<<v.driveReturned<<",\"limited\":"<<v.driveLimited<<",\"debtIntervals\":"<<v.driveDebtIntervals
     <<",\"debtMetres\":"<<v.driveDebtMetres<<",\"creditedMetres\":"<<v.driveCreditedMetres<<",\"acceptedMetres\":"<<v.driveAcceptedMetres
     <<",\"sequence\":"<<v.driveSequence<<",\"segment\":"<<v.driveSegment<<",\"sourceMs\":"<<v.driveSourceMs
     <<",\"metres\":"<<v.driveMetres<<",\"inputY\":"<<v.driveInputY<<",\"nativeResultY\":"<<v.driveNativeResultY<<",\"nativeDt\":"<<v.driveNativeDt
     <<",\"reservation\":{\"selected\":"<<(v.driveReservation.selected?"true":"false")<<",\"selections\":"<<v.driveReservation.selections
     <<",\"atMs\":"<<v.driveReservation.atMs<<",\"sourceMs\":"<<v.driveReservation.sourceMs<<",\"queuedAt\":"<<v.driveReservation.queuedAt
     <<",\"firstAttemptedAt\":"<<v.driveReservation.firstAttemptedAt<<",\"remainingMetres\":"<<v.driveReservation.remainingMetres
     <<",\"inputY\":"<<v.driveReservation.inputY<<",\"planarBefore\":["<<v.driveReservation.planarBefore[0]<<','<<v.driveReservation.planarBefore[1]<<"]"
     <<",\"planarAfter\":["<<v.driveReservation.planarAfter[0]<<','<<v.driveReservation.planarAfter[1]<<"]}"
     <<",\"phase\":{\"visits\":"<<v.drivePhase.visits<<",\"claims\":"<<v.drivePhase.claims<<",\"busy\":"<<v.drivePhase.busy
     <<",\"sampledMs\":"<<v.drivePhase.sampledMs<<",\"thread\":"<<v.drivePhase.thread<<",\"mode\":"<<v.drivePhase.mode
     <<",\"actionType\":"<<v.drivePhase.actionType<<",\"actionVtableRva\":"<<v.drivePhase.actionVtableRva
     <<",\"requestType\":"<<v.drivePhase.requestType<<",\"requestState\":"<<v.drivePhase.requestState<<",\"requestOwned\":"<<(v.drivePhase.requestOwned?"true":"false")
     <<",\"ownerState\":\""<<v.drivePhase.ownerState<<"\""
     <<",\"sourceMode\":"<<v.drivePhase.sourceMode<<",\"sourceAgeMs\":"<<v.drivePhase.sourceAgeMs<<",\"engineDelta\":"<<v.drivePhase.engineDelta
     <<",\"read\":"<<(v.drivePhase.read?"true":"false")<<",\"ordinary\":"<<(v.drivePhase.ordinary?"true":"false")
     <<",\"reset\":"<<(v.drivePhase.reset?"true":"false")<<",\"alternate\":"<<(v.drivePhase.alternate?"true":"false")<<",\"contact\":"<<(v.drivePhase.contact?"true":"false")
     <<",\"eligible\":"<<(v.drivePhase.eligible?"true":"false")<<",\"neutral\":"<<(v.drivePhase.neutral?"true":"false")<<",\"reason\":\""<<v.drivePhase.reason<<"\"}}"
     <<",\"handoff\":{\"state\":\""<<v.handoff.state<<"\",\"active\":"<<(v.handoff.active?"true":"false")
     <<",\"fixedPointVerified\":"<<(v.handoff.verified?"true":"false")<<",\"begun\":"<<v.handoff.begun
     <<",\"enteredFollowingEnvelope\":"<<v.handoff.completed<<",\"expired\":"<<v.handoff.expired
     <<",\"nativeRequests\":"<<v.handoff.nativeRequests<<",\"velocitySelections\":"<<v.handoff.velocitySelections
     <<",\"sourceTimeMs\":"<<v.handoff.origin.sampleTimeMs<<",\"correctedAtMs\":"<<v.handoff.correctedAt
     <<",\"verifiedAtMs\":"<<v.handoff.verifiedAt<<",\"sourceElapsedMs\":"<<v.handoff.sourceElapsedMs
     <<",\"sourceAdvance\":"<<v.handoff.sourceAdvance<<",\"error\":"<<v.handoff.error<<"}"
     <<",\"movingHeading\":{\"passes\":"<<r.movingHeading.passes<<",\"operandVisits\":"<<r.movingHeading.operandVisits
     <<",\"applied\":"<<r.movingHeading.applied<<",\"verified\":"<<r.movingHeading.verified<<",\"holds\":"<<r.movingHeading.holds
     <<",\"commitVisits\":"<<r.movingHeading.commitVisits<<",\"committed\":"<<r.movingHeading.committed<<",\"commitHolds\":"<<r.movingHeading.commitHolds
     <<",\"sampledMs\":"<<r.movingHeading.sampledMs<<",\"sourceTimeMs\":"<<r.movingHeading.sourceTimeMs<<",\"sequence\":"<<r.movingHeading.sequence
     <<",\"actionType\":"<<r.movingHeading.actionType<<",\"requestType\":"<<r.movingHeading.requestType<<",\"steeringMode\":"<<r.movingHeading.steeringMode
     <<",\"rotationEnabled\":"<<(r.movingHeading.rotationEnabled?"true":"false")<<",\"selectedValid\":"<<(r.movingHeading.selectedValid?"true":"false")
     <<",\"readbackValid\":"<<(r.movingHeading.readbackValid?"true":"false")<<",\"converged\":"<<(r.movingHeading.converged?"true":"false")
     <<",\"targetYaw\":"<<r.movingHeading.targetYaw<<",\"bodyYaw\":"<<r.movingHeading.bodyYaw<<",\"error\":"<<r.movingHeading.error<<"}"
     <<",\"velocityClock\":{\"calls\":"<<r.velocityProbe.calls<<",\"sampledMs\":"<<r.velocityProbe.sampledMs<<",\"thread\":"<<r.velocityProbe.thread
     <<",\"nativeDt\":"<<r.velocityProbe.nativeDt<<",\"engineDelta\":"<<r.velocityProbe.engineDelta<<",\"nativeRate\":"<<r.velocityProbe.nativeRate<<",\"readNativeDt\":"<<r.velocityProbe.readNativeDt
     <<",\"presentationClockMs\":"<<r.velocityProbe.presentationClockMs<<",\"presentationElapsedMs\":"<<r.velocityProbe.presentationElapsedMs
     <<",\"clockHolds\":"<<r.velocityProbe.clockHolds<<",\"nativeLimitCalls\":"<<r.velocityProbe.nativeLimitCalls
     <<",\"ratio\":"<<r.velocityProbe.clockRatio<<",\"needed\":"<<(r.velocityProbe.clockNeeded?"true":"false")
     <<",\"valid\":"<<(r.velocityProbe.clockValid?"true":"false")<<",\"hold\":"<<(r.velocityProbe.clockHold?"true":"false")
     <<",\"nativeLimited\":"<<(r.velocityProbe.nativeLimited?"true":"false")<<",\"replaced\":"<<(r.velocityProbe.replaced?"true":"false")
     <<",\"nativeInputValid\":"<<(r.velocityProbe.inputValid?"true":"false")
     <<",\"nativeInput\":["<<r.velocityProbe.input[0]<<','<<r.velocityProbe.input[1]<<','<<r.velocityProbe.input[2]<<','<<r.velocityProbe.input[3]<<']'
     <<",\"sourceRequested\":["<<r.velocityProbe.sourceRequested[0]<<','<<r.velocityProbe.sourceRequested[1]<<','<<r.velocityProbe.sourceRequested[2]
     <<"],\"requested\":["<<r.velocityProbe.requested[0]<<','<<r.velocityProbe.requested[1]<<','<<r.velocityProbe.requested[2]<<','<<r.velocityProbe.requested[3]<<"]}"
     <<",\"traversalAvailable\":"<<(v.traversalAvailable?"true":"false")<<",\"traversalOwned\":"<<(v.traversalOwned?"true":"false")
     <<",\"traversalRevision\":"<<v.traversalApplied.revision<<",\"traversalSequence\":"<<v.traversalApplied.sequence<<",\"traversalPhase\":"<<unsigned(v.traversalApplied.phase)
     <<",\"presentationTimeMs\":"<<r.presentationTimeMs<<",\"errors\":"<<r.errors<<",\"root\":["<<r.root[0]<<','<<r.root[1]<<','<<r.root[2]
     <<"],\"physics\":["<<r.physics[0]<<','<<r.physics[1]<<','<<r.physics[2]<<"]}";return s.str();
}
}
