#include "game/full_player_aim.h"
#include "game/screen_gate.h"
#include "game/player_keys_gate.h"
#include "game/full_player_copy.h"
#include "game/full_player_retirement.h"
#include "game/character_spawn.h"
#include "game/copy_pose.h"
#include "game/copy_aim.h"
#include "game/copy_hand.h"
#include "game/story_item.h"
#include "game/copy_duck.h"
#include "game/copy_hands.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <algorithm>
#include <atomic>

namespace aimp { namespace {
// Retail SHA256 dde66521798aae8c39ed4e7a3400f561fcecfff83619d1426b9e0cedf5819a90.
// Preferred base00400000. Every replacement is an existing native accessor or
// operand; native382210/24CC30 still own all controller/action output stores.
uintptr_t base=0;bool installed=false,attempted=false;
SRWLOCK metricsLock=SRWLOCK_INIT;
FullPlayerAimSnapshot metrics{};
SRWLOCK phaseFence=SRWLOCK_INIT;
thread_local unsigned phaseDepth=0,retirementDepth=0;
thread_local bool phaseAdmitted=false;
std::atomic<unsigned> phaseEntrants{0};
FullPlayerAimRetirementTargets retirementTargets{}; // metricsLock; scalar-only refusal routing.
thread_local FullPlayerAimRetirementTargets refusedTargets{};
FullPlayerAimIdentity activeFailure{}; // metricsLock; historical evidence survives consume.
bool EnterPhase(){
    if(phaseDepth++==0){
        // Register before TryShared: a descheduled refused entrant must still
        // prevent another retirement from replacing its routing identity.
        ++phaseEntrants;phaseAdmitted=!retirementDepth&&TryAcquireSRWLockShared(&phaseFence);
        if(!phaseAdmitted){AcquireSRWLockExclusive(&metricsLock);refusedTargets=retirementTargets;++metrics.phaseRefused;ReleaseSRWLockExclusive(&metricsLock);}
    }
    return phaseAdmitted;
}
void LeavePhase(){if(!--phaseDepth){if(phaseAdmitted)ReleaseSRWLockShared(&phaseFence);phaseAdmitted=false;refusedTargets={};--phaseEntrants;}}
struct PhaseAccess {bool admitted=EnterPhase();~PhaseAccess(){LeavePhase();}};
uintptr_t RefusedOwner(uintptr_t self,bool head){
    const auto& targets=refusedTargets;
    bool owned=false;
    if(head){for(auto candidate:targets.heads)if(candidate&&self==candidate){owned=true;break;}}
    else owned=targets.controller&&self==targets.controller;
    if(owned){AcquireSRWLockExclusive(&metricsLock);++metrics.blockedCallbacks;ReleaseSRWLockExclusive(&metricsLock);}
    return owned?targets.body:0;
}
using CameraVector=uintptr_t(__thiscall*)(void*,float*);
using CameraAngle=float(__thiscall*)(void*,uint32_t);
using Controller=void(__thiscall*)(void*);
using Head=void(__thiscall*)(void*,uint32_t);
CameraVector originalPosition=nullptr,originalDirection=nullptr;
CameraAngle originalPitch=nullptr,originalYaw=nullptr;
Controller originalCameraAim=nullptr,originalBodyAim=nullptr,originalProjectile=nullptr;
Head originalHead=nullptr;
void* operands[9]{};
uintptr_t distanceResume=0,recoilXResume=0,recoilYResume=0;
uintptr_t headLocal=0,headRemote=0,headMatched=0,headUnmatched=0;
uintptr_t headSpecial=0,headOrdinary=0,lookXResume=0,lookYResume=0;
uintptr_t headMatchedResume=0;
uintptr_t recoilEnabled=0,recoilOriginal=0,recoilDisabled=0;
struct Scope {uintptr_t body=0;uint32_t id=0;full_player_input::Frame frame{};
    FullPlayerAimIdentity Identity()const{return {body,id,frame.generation,frame.lease};}};
thread_local Scope actorScope{},headScope{};
struct ActorSaved {Scope scope{};bool camera=false;float origin[3]{};unsigned ray=0;};
thread_local ActorSaved actorStack[16]{};
thread_local unsigned actorDepth=0;
thread_local bool producingCameraAim=false;
thread_local float operandValue=0;
thread_local float appliedOrigin[3]{};
thread_local unsigned rayOperands=0,headOperands=0;
bool Copy(uintptr_t at,void* out,size_t size){
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t out=0;Copy(at,&out,4);return out;}
bool Ready(const Scope& scope){
    if(!phaseAdmitted)return false;
    full_player_input::Frame current;
    AcquireSRWLockShared(&metricsLock);const bool failed=activeFailure.body&&activeFailure.body==scope.body&&
        activeFailure.id==scope.id&&activeFailure.generation==scope.frame.generation;ReleaseSRWLockShared(&metricsLock);
    // The presented frame keeps the movement lease it was admitted under.
    return installed&&!retirementDepth&&!failed&&scope.body&&scope.id&&scope.frame.aim.valid&&
        full_player_input::Valid(scope.frame,CharacterSpawnGeneration(),GetTickCount(),FullPlayerCopyInputLeaseMs())&&
        FullPlayerCopyPresentedInput(scope.body,current)&&current.lease==scope.frame.lease&&Word(scope.body+0x50)==scope.id;
}
void Failure(const Scope& scope,const char* phase,float error,unsigned operands){
    const auto key=scope.Identity();
    // Route before recording the active failure. The copy checks only retained
    // body/id/generation/current lease under frameLock, never a stale body.
    const bool accepted=phaseAdmitted&&!retirementDepth&&FullPlayerRemoteAimFailure(key);
    AcquireSRWLockExclusive(&metricsLock);
    if(accepted){activeFailure=key;metrics.failed=metrics.hasFailureHistory=true;metrics.failureOwner=key;
        ++metrics.failures;metrics.failureSequence=scope.frame.sequence;metrics.failureAt=GetTickCount();metrics.failurePhase=phase;
        metrics.failureError=error;metrics.failureOperands=operands;}
    else ++metrics.rejectedFailures;
    ReleaseSRWLockExclusive(&metricsLock);
}
bool ExactController(uintptr_t controller){
    return actorScope.body&&Word(controller+0x1528)==actorScope.body&&
        Word(actorScope.body+0x1100)==controller&&FullPlayerCopyOwnsBody(actorScope.body);
}
bool OwnedController(uintptr_t controller){
    const auto body=Word(controller+0x1528);
    return body&&Word(body+0x1100)==controller&&FullPlayerCopyOwnsBody(body);
}
uintptr_t __fastcall Position(void* camera,void*,float* out){
    if(producingCameraAim&&reinterpret_cast<uintptr_t>(_ReturnAddress())==base+0x38225D){
        float root[3]{};
        if(Ready(actorScope)&&Copy(actorScope.body+0x70,root,12)){
            for(unsigned i=0;i<3;++i)out[i]=root[i]+actorScope.frame.aim.cameraOffset[i];
            std::memcpy(appliedOrigin,out,12);
            rayOperands|=1;
            out[3]=0;return reinterpret_cast<uintptr_t>(out);
        }
        std::memset(out,0,16);return reinterpret_cast<uintptr_t>(out);
    }
    return originalPosition(camera,out);
}
uintptr_t __fastcall Direction(void* camera,void*,float* out){
    if(producingCameraAim&&reinterpret_cast<uintptr_t>(_ReturnAddress())==base+0x382269){
        std::memset(out,0,16);if(Ready(actorScope))std::memcpy(out,actorScope.frame.aim.direction,12);
        if(Ready(actorScope))rayOperands|=2;
        return reinterpret_cast<uintptr_t>(out);
    }
    return originalDirection(camera,out);
}
float __fastcall Pitch(void* camera,void*,uint32_t target){
    if(headScope.body&&reinterpret_cast<uintptr_t>(_ReturnAddress())==base+0x24CD63){headOperands|=1;return Ready(headScope)?headScope.frame.aim.headPitch:0.f;}
    return originalPitch(camera,target);
}
float __fastcall Yaw(void* camera,void*,uint32_t target){
    if(headScope.body&&reinterpret_cast<uintptr_t>(_ReturnAddress())==base+0x24CD78){headOperands|=2;return Ready(headScope)?headScope.frame.aim.headYaw:0.f;}
    return originalYaw(camera,target);
}
void __fastcall CameraAim(void* self,void*){
    PhaseAccess phase;
    const auto controller=reinterpret_cast<uintptr_t>(self);
    if(!phase.admitted){
        if(!RefusedOwner(controller,false)){FullPlayerAimEnterActor(0);originalCameraAim(self);FullPlayerAimLeaveActor(0);}
        return;
    }
    if(!OwnedController(controller)){
        FullPlayerAimEnterActor(0);originalCameraAim(self);FullPlayerAimLeaveActor(0);return;
    }
    if(!ExactController(controller)||!Ready(actorScope)){
        AcquireSRWLockExclusive(&metricsLock);++metrics.neutral;ReleaseSRWLockExclusive(&metricsLock);return;
    }
    const auto savedOperands=rayOperands;float savedOrigin[3];std::memcpy(savedOrigin,appliedOrigin,12);rayOperands=0;
    const bool previous=producingCameraAim;producingCameraAim=true;
    originalCameraAim(self);producingCameraAim=previous;
    const auto appliedOperands=rayOperands;float expectedOrigin[3];std::memcpy(expectedOrigin,appliedOrigin,12);
    rayOperands=savedOperands;std::memcpy(appliedOrigin,savedOrigin,12);
    if(!Ready(actorScope))return;
    float direction[3]{},origin[3]{},error=0;
    bool ok=appliedOperands==7&&Copy(controller+0x60,direction,12)&&Copy(controller+0x70,origin,12);
    for(unsigned i=0;i<3&&ok;++i){
        const float d=direction[i]-actorScope.frame.aim.direction[i],p=origin[i]-expectedOrigin[i];
        if(!std::isfinite(d)||!std::isfinite(p))ok=false;
        error+=(d*d+p*p);
    }
    if(!std::isfinite(error))error=100000.f;
    ok=ok&&error<=0.0025f;
    AcquireSRWLockExclusive(&metricsLock);
    metrics.generation=actorScope.frame.generation;metrics.sequence=actorScope.frame.sequence;metrics.rayError=std::sqrt(error);
    if(ok)++metrics.rayApplied;
    ReleaseSRWLockExclusive(&metricsLock);
    if(!ok){AIMP_ERR("full-player aim: ray readback failed body=%08X generation=%u sequence=%u error=%f operands=%u",
        actorScope.body,actorScope.frame.generation,actorScope.frame.sequence,error,appliedOperands);Failure(actorScope,"camera",std::sqrt(error),appliedOperands);}
}
void __fastcall BodyAim(void* self,void*){
    PhaseAccess phase;
    if(!phase.admitted){
        if(!RefusedOwner(reinterpret_cast<uintptr_t>(self),false)){
            FullPlayerAimEnterActor(0);originalBodyAim(self);FullPlayerAimLeaveActor(0);}
        return;
    }
    // Native3AB0B0 is the alternate producer when recognition+48 is clear.
    // The admitted full player always uses the captured camera-ray producer;
    // an unpresented/paired/retired copy cannot borrow the local camera path.
    if(OwnedController(reinterpret_cast<uintptr_t>(self))){CameraAim(self,nullptr);return;}
    FullPlayerAimEnterActor(0);originalBodyAim(self);FullPlayerAimLeaveActor(0);
}
void __fastcall Projectile(void* self,void*){
    PhaseAccess phase;
    if(!phase.admitted){
        if(!RefusedOwner(reinterpret_cast<uintptr_t>(self),false)){
            FullPlayerAimEnterActor(0);originalProjectile(self);FullPlayerAimLeaveActor(0);}
        return;
    }
    if(FullPlayerBootstrapInputHeld(Word(reinterpret_cast<uintptr_t>(self)+0x1528))||screen_gate::InputHeld(Word(reinterpret_cast<uintptr_t>(self)+0x1528))||player_keys_gate::InputHeld(Word(reinterpret_cast<uintptr_t>(self)+0x1528)))return;
    if(OwnedController(reinterpret_cast<uintptr_t>(self))&&
       (!ExactController(reinterpret_cast<uintptr_t>(self))||!Ready(actorScope)))return;
    originalProjectile(self);
}
// The partner's full body is bent and pinned from what the head phase publishes (copy_pose.h); a pose not published for 1.5 s is
// drawn as the raw clip. The game runs no head phase for a body inside an authored animation (a save at a terminal: none for the
// 6.7 s of the use, twin device_hands_terminal), so for 5 s the partner's fingers were the unconverted
// clip (each finger base 90 degrees off) and its arms off their joints. The traversal step keeps the pose published meanwhile
// (FullPlayerAimKeepPose), with the look it had last; so does a neutral head phase.
struct LastLook {uintptr_t body=0;float pitch=0,lean=0,beside=0;bool leaning=false;} lastLook;SRWLOCK lookLock=SRWLOCK_INIT;
std::atomic<uint32_t> headPublishedAt{0};constexpr uint32_t kKeepPoseAfterMs=200;
void PublishPose(void* self,uintptr_t body,const full_player_input::Frame* frame){
    CopyPoseTargets pose;pose.kept=!self;
    AcquireSRWLockExclusive(&lookLock);
    if(frame){const float rise=frame->aim.direction[1];pose.pitch=std::asin(rise<-1.f?-1.f:rise>1.f?1.f:rise);pose.leaning=(frame->peek&frame->kLeans)!=0;pose.lean=pose.leaning?frame->lateral:0.f;
        pose.inVent=(frame->peek&frame->kInVent)!=0;pose.crouched=(frame->peek&frame->kCrouched)!=0;
        pose.beside=std::remainder(std::atan2(frame->aim.direction[0],frame->aim.direction[2])-frame->aim.bodyYaw,6.2831853f);      // both of the same sample: 0 while its body turns with its view
        lastLook={body,pose.pitch,pose.lean,pose.beside,pose.leaning};}
    else if(lastLook.body==body){pose.pitch=lastLook.pitch;pose.lean=lastLook.lean;pose.beside=lastLook.beside;pose.leaning=lastLook.leaning;}
    ReleaseSRWLockExclusive(&lookLock);
    pose.pin=Config::Get().remoteArmPin;pose.duck=CopyDuckDrop(body);
    // Hands that hold or work something go where the clip has them: an item up (the controller's +1510), an authored command
    // (+3570: hacking, ladders, terminals, a cupboard), a grab (+297; hands that reload or use an item are no grab, copy_hands.h).
    const bool grabbed=copy_hands::Held(uint32_t(base),uint32_t(body),Word,Config::Get().copyFollowsBusy);
    const auto holder=Word(body+0x1100);const bool works=Word(body+0x3570)||Word(body+0x3574)||grabbed;
    const bool item=(Word(holder+0x1510)&0xFF)!=0;pose.hands[0]=pose.hands[1]=works||item;pose.grabbed=grabbed;pose.free=self&&!works&&!pose.inVent;pose.item=item&&!works;
    pose.slot=Word(holder+0x150C);pose.gun=pose.item&&copy_pose::Gun(pose.slot);     // the detonator too: it is held up along the look
    pose.leftHolds=pose.slot==6;                              // the motion tracker
    if(StoryItem(pose.slot)){pose.leftHolds=false;pose.slot=copy_hand::kEmptySlot;}      // no grip of the slot's usual thing (story_item.h)
    {const auto world=Word(base+0x12F0C88),players=world?Word(world+8):0,list=players&&Word(players+0x84)?Word(players+0x80):0;pose.own=list?Word(list):0;}
    if(CopyPosePublish(base,body,pose,GetTickCount())&&self){
        const float none[2]{};std::memcpy(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(self)+0x1C4),none,8);}
    if(self)headPublishedAt.store(std::max<uint32_t>(GetTickCount(),1));
}
void __fastcall HeadPhase(void* self,void*,uint32_t phase){
    PhaseAccess access;
    struct Restore {Scope scope=headScope;unsigned operands=headOperands;
        Restore(){headScope={};headOperands=0;}~Restore(){headScope=scope;headOperands=operands;}} restore;
    if(!access.admitted){
        const auto owner=RefusedOwner(reinterpret_cast<uintptr_t>(self),true);
        // A native teardown may synchronously reenter its own head stores. The
        // retained body scalar is only a neutral operand sentinel; Ready is
        // false, and no self/body/world readback or failure is performed here.
        if(owner&&retirementDepth&&phase==3)headScope.body=owner;
        if(!owner||retirementDepth)originalHead(self,phase);
        return;
    }
    const auto body=Word(reinterpret_cast<uintptr_t>(self)+4);
    if(phase!=3||!FullPlayerCopyOwnsBody(body)){originalHead(self,phase);return;}
    Scope scope;scope.body=body;scope.id=Word(body+0x50);
    FullPlayerCopyPresentedInput(body,scope.frame);
    // A stale/paired/retired scope still visits the original four native stores
    // with zero operands. It cannot retain an old look delta or borrow camera.
    if(!Word(base+0x12F0C88)||!Word(Word(base+0x12F0C88)+0x58))return;
    headScope=scope;headOperands=0;originalHead(self,phase);
    const auto appliedOperands=headOperands;
    if(!Ready(scope)){AcquireSRWLockExclusive(&metricsLock);++metrics.neutral;ReleaseSRWLockExclusive(&metricsLock);
        if(installed&&!retirementDepth&&Word(body+0x50)==scope.id)PublishPose(self,body,nullptr);
        return;}
    float actual[4]{},pitchScale=0,yawScale=0;
    bool ok=appliedOperands==15&&Copy(reinterpret_cast<uintptr_t>(self)+0x1C4,actual,8)&&
        Copy(reinterpret_cast<uintptr_t>(self)+0xB8,actual+2,8)&&
        Copy(base+0xEAB5AC,&pitchScale,4)&&Copy(base+0xDC3440,&yawScale,4);
    const float expected[]={scope.frame.aim.headPitch*pitchScale,scope.frame.aim.headYaw*yawScale,
        scope.frame.aim.look[0],scope.frame.aim.look[1]};
    float error=0;
    for(unsigned i=0;i<4&&ok;++i){const float d=actual[i]-expected[i];if(!std::isfinite(d))ok=false;error+=(d*d);}
    if(!std::isfinite(error))error=100000.f;
    ok=ok&&error<=0.0004f;
    AcquireSRWLockExclusive(&metricsLock);
    metrics.generation=scope.frame.generation;metrics.sequence=scope.frame.sequence;metrics.headError=std::sqrt(error);
    if(ok)++metrics.headApplied;
    ReleaseSRWLockExclusive(&metricsLock);
    // A full body: these two inputs move the first-person arm rig only (copy_pose.h); the look is bent into its pose instead.
    PublishPose(self,body,&scope.frame);
    if(!ok){AIMP_ERR("full-player aim: head readback failed body=%08X generation=%u sequence=%u error=%f operands=%u",
        scope.body,scope.frame.generation,scope.frame.sequence,error,appliedOperands);Failure(scope,"head",std::sqrt(error),appliedOperands);}
}
// Operands are copied from a single TLS native-phase snapshot. If its lease
// ends during the phase, return neutral rather than falling through to a local
// camera read. Other actors always use the displaced native operand unchanged.
uintptr_t __stdcall Operand(uintptr_t fallback,unsigned field){
    const Scope& scope=field>=3?headScope:actorScope;
    if(!scope.body)return fallback;
    operandValue=0;
    if(field>=3)headOperands|=1u<<(field-1);
    if(Ready(scope)){
        if(field==0){operandValue=scope.frame.aim.distance;rayOperands|=4;}
        else if(field<3)operandValue=scope.frame.aim.recoil[field-1];
        else operandValue=scope.frame.aim.look[field-3];
    }
    return reinterpret_cast<uintptr_t>(&operandValue);
}
uintptr_t __stdcall HeadBranch(unsigned original,bool special){
    if(headScope.body)return special?headSpecial:headLocal;
    return special?(original?headSpecial:headOrdinary):(original?headLocal:headRemote);
}
uintptr_t __stdcall HeadCameraBranch(uintptr_t active,uintptr_t camera){
    return headScope.body||active==camera?headMatched:headUnmatched;
}
uintptr_t __stdcall RecoilBranch(unsigned original){
    // The source zeroes rates when its native recoil-enable byte is false.
    // Never let the receiver's local camera mode choose the remote correction.
    if(actorScope.body)return Ready(actorScope)?recoilEnabled:recoilDisabled;
    return original?recoilOriginal:recoilDisabled;
}

// Preserve GPRs, flags and x87/SSE state around helper calls. The displaced
// scalar load runs AFTER fxrstor so its result survives, exactly like retail.
#define SAVE_OPERAND \
    __asm pushfd \
    __asm pushad \
    __asm mov ebx, esp \
    __asm sub esp, 528 \
    __asm and esp, 0fffffff0h \
    __asm fxsave [esp]
#define RESTORE_OPERAND \
    __asm fxrstor [esp] \
    __asm mov esp, ebx
#define FINISH_OPERAND(Resume) \
    __asm popad \
    __asm popfd \
    __asm jmp dword ptr [Resume]
__declspec(naked) void DistanceGate(){SAVE_OPERAND
    __asm push 0
    __asm lea eax,[ecx+230h]
    __asm push eax
    __asm call Operand
    RESTORE_OPERAND
    __asm movss xmm0,dword ptr [eax]
    FINISH_OPERAND(distanceResume)
}
__declspec(naked) void RecoilXGate(){SAVE_OPERAND
    __asm push 1
    __asm lea eax,[eax+124h]
    __asm push eax
    __asm call Operand
    RESTORE_OPERAND
    __asm movss xmm0,dword ptr [eax]
    FINISH_OPERAND(recoilXResume)
}
__declspec(naked) void RecoilYGate(){SAVE_OPERAND
    __asm push 2
    __asm lea eax,[eax+128h]
    __asm push eax
    __asm call Operand
    RESTORE_OPERAND
    __asm movss xmm1,dword ptr [eax]
    FINISH_OPERAND(recoilYResume)
}
__declspec(naked) void LookXGate(){SAVE_OPERAND
    __asm push 3
    __asm lea eax,[eax+214h]
    __asm push eax
    __asm call Operand
    RESTORE_OPERAND
    __asm fld dword ptr [eax]
    FINISH_OPERAND(lookXResume)
}
__declspec(naked) void LookYGate(){SAVE_OPERAND
    __asm push 4
    __asm lea eax,[edx+218h]
    __asm push eax
    __asm call Operand
    RESTORE_OPERAND
    __asm fld dword ptr [eax]
    FINISH_OPERAND(lookYResume)
}
// A scratch return slot below the saved flags permits an indirect jump while
// preserving EVERY original register and flags, including EAX and the ZF used
// by the native conditional branch. RET here is a local jump, not a native return.
#define SAVE_BRANCH \
    __asm lea esp,[esp-4] \
    SAVE_OPERAND
#define RETURN_BRANCH \
    __asm mov dword ptr [ebx+36],eax \
    RESTORE_OPERAND \
    __asm popad \
    __asm popfd \
    __asm ret
__declspec(naked) void HeadLocalGate(){SAVE_BRANCH
    __asm mov eax,[ebx+32]
    __asm shr eax,6
    __asm xor eax,1
    __asm and eax,1
    __asm push 0
    __asm push eax
    __asm call HeadBranch
    RETURN_BRANCH
}
__declspec(naked) void HeadSpecialGate(){SAVE_BRANCH
    __asm mov eax,[ebx+32]
    __asm shr eax,6
    __asm xor eax,1
    __asm and eax,1
    __asm push 1
    __asm push eax
    __asm call HeadBranch
    RETURN_BRANCH
}
__declspec(naked) void HeadCameraGate(){
    __asm cmp eax,edi
    SAVE_BRANCH
    __asm push edi
    __asm push eax
    __asm call HeadCameraBranch
    RETURN_BRANCH
}
__declspec(naked) void HeadMatchedGate(){
    __asm push 1
    __asm jmp dword ptr [headMatchedResume]
}
__declspec(naked) void RecoilEnabledGate(){SAVE_BRANCH
    __asm mov eax,[ebx+32]
    __asm shr eax,6
    __asm xor eax,1
    __asm and eax,1
    __asm push eax
    __asm call RecoilBranch
    RETURN_BRANCH
}
#undef SAVE_BRANCH
#undef RETURN_BRANCH
#undef SAVE_OPERAND
#undef RESTORE_OPERAND
#undef FINISH_OPERAND
bool Signature(uintptr_t rva,const uint8_t* expected,size_t count){
    uint8_t actual[16]{};return count<=sizeof(actual)&&Copy(base+rva,actual,count)&&!std::memcmp(actual,expected,count);
}
bool Add(uintptr_t rva,void* hook,void** original){return HookFunction(reinterpret_cast<void*>(base+rva),hook,original);}
} // namespace

void FullPlayerAimKeepPose(uintptr_t body){
    if(!installed||!base||!body||retirementDepth||!FullPlayerCopyOwnsBody(body))return;
    if(const auto at=headPublishedAt.load();at&&GetTickCount()-at<kKeepPoseAfterMs)return;   // the head phase does it
    PublishPose(nullptr,body,nullptr);
}
bool FullPlayerAimInstall(uintptr_t image){
    if(attempted)return installed;attempted=true;base=image;
    const uint8_t standard[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0};
    const uint8_t position[]={0x8B,0x44,0x24,0x04,0xD9,0x41,0x3C};
    const uint8_t direction[]={0xF3,0x0F,0x10,0x51,0x2C};
    const uint8_t throwDirection[]={0xF3,0x0F,0x10,0x71,0x2C};
    const uint8_t pitch[]={0x83,0xEC,0x38,0x80,0x7C,0x24,0x3C,0};
    const uint8_t yaw[]={0x80,0x7C,0x24,0x04,0};
    const uint8_t distance[]={0xF3,0x0F,0x10,0x81,0x30,0x02,0,0};
    const uint8_t recoilX[]={0xF3,0x0F,0x10,0x80,0x24,0x01,0,0};
    const uint8_t recoilY[]={0xF3,0x0F,0x10,0x88,0x28,0x01,0,0};
    const uint8_t recoilBranch[]={0x0F,0x84,0x0F,0x01,0,0};
    const uint8_t headLocalBytes[]={0x0F,0x85,0xD7,0,0,0};
    const uint8_t headCamera[]={0x3B,0xC7,0x75,0x2C,0x6A,0x01};
    const uint8_t headSpecialBytes[]={0x0F,0x85,0x11,0x01,0,0};
    const uint8_t lookX[]={0xD9,0x80,0x14,0x02,0,0};
    const uint8_t lookY[]={0xD9,0x82,0x18,0x02,0,0};
    const uint8_t projectile[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x64,0xA1,0,0,0,0};
    if(!Signature(0x382210,standard,sizeof(standard))||!Signature(0x3AB0B0,standard,sizeof(standard))||
       !Signature(0x24CC30,standard,sizeof(standard))||!Signature(0x3C8510,projectile,sizeof(projectile))||
       !Signature(0x0295B0,position,sizeof(position))||!Signature(0x0295D0,direction,sizeof(direction))||
       !Signature(0x029410,throwDirection,sizeof(throwDirection))||
       !Signature(0x029F10,pitch,sizeof(pitch))||!Signature(0x028940,yaw,sizeof(yaw))||
       !Signature(0x38226E,distance,sizeof(distance))||!Signature(0x38260B,recoilX,sizeof(recoilX))||
       !Signature(0x3825FF,recoilY,sizeof(recoilY))||!Signature(0x3825CE,recoilBranch,sizeof(recoilBranch))||
       !Signature(0x24CC57,headLocalBytes,sizeof(headLocalBytes))||
       !Signature(0x24CD56,headCamera,sizeof(headCamera))||!Signature(0x24CDA9,headSpecialBytes,sizeof(headSpecialBytes))||
       !Signature(0x24CEC0,lookX,sizeof(lookX))||!Signature(0x24CED5,lookY,sizeof(lookY))){
        AIMP_ERR("full-player aim: retail signatures differ; admission unavailable");return false;
    }
    distanceResume=base+0x382276;recoilXResume=base+0x382613;recoilYResume=base+0x382607;
    headLocal=base+0x24CD34;headRemote=base+0x24CC5D;headMatched=reinterpret_cast<uintptr_t>(&HeadMatchedGate);headUnmatched=base+0x24CD86;
    headMatchedResume=base+0x24CD5C;
    headSpecial=base+0x24CEC0;headOrdinary=base+0x24CDAF;lookXResume=base+0x24CEC6;lookYResume=base+0x24CEDB;
    recoilEnabled=base+0x3825E1;recoilOriginal=base+0x3825D4;recoilDisabled=base+0x3826E3;
    installed=Add(0x0295B0,reinterpret_cast<void*>(&Position),reinterpret_cast<void**>(&originalPosition))&&
        Add(0x0295D0,reinterpret_cast<void*>(&Direction),reinterpret_cast<void**>(&originalDirection))&&
        Add(0x029F10,reinterpret_cast<void*>(&Pitch),reinterpret_cast<void**>(&originalPitch))&&
        Add(0x028940,reinterpret_cast<void*>(&Yaw),reinterpret_cast<void**>(&originalYaw))&&
        Add(0x382210,reinterpret_cast<void*>(&CameraAim),reinterpret_cast<void**>(&originalCameraAim))&&
        Add(0x3AB0B0,reinterpret_cast<void*>(&BodyAim),reinterpret_cast<void**>(&originalBodyAim))&&
        Add(0x3C8510,reinterpret_cast<void*>(&Projectile),reinterpret_cast<void**>(&originalProjectile))&&
        Add(0x24CC30,reinterpret_cast<void*>(&HeadPhase),reinterpret_cast<void**>(&originalHead))&&
        Add(0x38226E,reinterpret_cast<void*>(&DistanceGate),&operands[0])&&
        Add(0x38260B,reinterpret_cast<void*>(&RecoilXGate),&operands[1])&&
        Add(0x3825FF,reinterpret_cast<void*>(&RecoilYGate),&operands[2])&&
        Add(0x24CC57,reinterpret_cast<void*>(&HeadLocalGate),&operands[3])&&
        Add(0x24CD56,reinterpret_cast<void*>(&HeadCameraGate),&operands[4])&&
        Add(0x24CDA9,reinterpret_cast<void*>(&HeadSpecialGate),&operands[5])&&
        Add(0x24CEC0,reinterpret_cast<void*>(&LookXGate),&operands[6])&&
        Add(0x24CED5,reinterpret_cast<void*>(&LookYGate),&operands[7])&&
        Add(0x3825CE,reinterpret_cast<void*>(&RecoilEnabledGate),&operands[8]);
    AIMP_INFO("full-player aim: installed=%d image=%08X; native ray382210/projectile3C8510/head24CC30, exact owned phase and250ms input lease",installed,base);
    AcquireSRWLockExclusive(&metricsLock);metrics.installed=installed;ReleaseSRWLockExclusive(&metricsLock);
    return installed;
}
bool FullPlayerAimCapture(uintptr_t body,uintptr_t input,FullPlayerAimState& out){
    out={};if(!installed||!body||!input)return false;
    const auto world=Word(base+0x12F0C88),manager=Word(world+0x58),camera=Word(manager+0x1DC);
    if(!world||!manager||!camera)return false;
    using Find=uintptr_t(__thiscall*)(void*,const char*,const char*);
    const auto behavior=reinterpret_cast<Find>(base+0x0293B0)(reinterpret_cast<void*>(camera),
        reinterpret_cast<const char*>(base+0xDC16B4),reinterpret_cast<const char*>(base+0xDC16C4));
    float root[3]{},position[4]{},direction[4]{};
    if(!behavior||!Copy(body+0x70,root,12)||!Copy(manager+0x208,&out.bodyYaw,4)||
       !Copy(behavior+0x230,&out.distance,4)||!Copy(camera+0x124,out.recoil,8))return false;
    if(!(Word(base+0x1241370)&0xFF)||!(Word(Word(body+0x31C)+0x48)&0xFF))out.recoil[0]=out.recoil[1]=0;
    originalPosition(reinterpret_cast<void*>(camera),position);originalDirection(reinterpret_cast<void*>(camera),direction);
    for(unsigned i=0;i<3;++i){out.cameraOffset[i]=position[i]-root[i];out.direction[i]=direction[i];}
    float followDistance=0,throwClearance=0;
    if(!Copy(behavior+0x22C,&followDistance,4)||!Copy(base+0x124138C,&throwClearance,4)||
       !std::isfinite(followDistance)||!std::isfinite(throwClearance))return false;
    if(followDistance<throwClearance){
        float throwDirection[4]{};
        reinterpret_cast<CameraVector>(base+0x029410)(reinterpret_cast<void*>(camera),throwDirection);
        for(unsigned i=0;i<3;++i)out.throwOffset[i]=(followDistance-throwClearance)*throwDirection[i];
    }
    const auto active=Word(manager+0x1D8)?Word(manager+0x1D8):Word(manager+0x1F0);
    if(active==camera){out.headPitch=originalPitch(reinterpret_cast<void*>(camera),1);out.headYaw=originalYaw(reinterpret_cast<void*>(camera),0);}
    if(Word(manager+0x228)&0xFF){
        if(!Copy(manager+0x214,out.look,8))return false;
    }else{
        const auto settings=Word(world+0x80),device=Word(Word(base+0x1359B44)+0x4A70);
        if(!settings||!Copy(input+0xB04,out.look,4)||!Copy(input+0xB48,out.look+1,4))return false;
        const float sx=(Word(settings+0x19)&0xFF)?-1.f:1.f,sy=(Word(settings+0x18)&0xFF)?-1.f:1.f;
        out.look[0]*=sx;out.look[1]*=sy;
        if(device&&(Word(device+0x10)&0xFF)&&(Word(device+0x11)&0xFF)&&!Word(device+0xA4)){
            float axes[2]{};if(!Copy(device+0x4C,axes,4)||!Copy(device+0x48,axes+1,4))return false;
            out.look[0]=std::clamp(axes[0]*sx,-1.f,1.f);out.look[1]=std::clamp(axes[1]*sy,-1.f,1.f);
        }
    }
    out.valid=1;const bool valid=FullPlayerAimValid(out);
    if(valid){AcquireSRWLockExclusive(&metricsLock);++metrics.captured;ReleaseSRWLockExclusive(&metricsLock);}
    return valid;
}
void FullPlayerAimEnterActor(uintptr_t body){
    const bool admitted=EnterPhase();
    if(actorDepth<16){actorStack[actorDepth].scope=actorScope;actorStack[actorDepth].camera=producingCameraAim;
        std::memcpy(actorStack[actorDepth].origin,appliedOrigin,12);actorStack[actorDepth].ray=rayOperands;}
    ++actorDepth;actorScope={};producingCameraAim=false;
    if(admitted&&actorDepth<=16&&body&&FullPlayerCopyOwnsBody(body)){
        actorScope.body=body;actorScope.id=Word(body+0x50);FullPlayerCopyPresentedInput(body,actorScope.frame);
    }
}
void FullPlayerAimLeaveActor(uintptr_t body){
    if(!actorDepth)return;
    --actorDepth;actorScope={};producingCameraAim=false;
    if(actorDepth<16){actorScope=actorStack[actorDepth].scope;producingCameraAim=actorStack[actorDepth].camera;
        std::memcpy(appliedOrigin,actorStack[actorDepth].origin,12);rayOperands=actorStack[actorDepth].ray;actorStack[actorDepth]={};}
    LeavePhase();
}
bool FullPlayerAimTryRetirementDrain(const FullPlayerAimRetirementTargets* targets){
    if(phaseDepth||retirementDepth||phaseEntrants.load()){FullPlayerAimRetirementRefused("native_phase_active");return false;}
    if(targets){
        if(!targets->body||!targets->id||!targets->generation){FullPlayerAimRetirementRefused("invalid_retirement_targets");return false;}
        // Publish before the exclusive interval can become observable. The
        // caller serializes target selection with CATHODE and revalidates it
        // after acquisition, before any native destruction.
        AcquireSRWLockExclusive(&metricsLock);retirementTargets=*targets;
        metrics.retirementBody=targets->body;metrics.retirementController=targets->controller;
        metrics.retirementId=targets->id;metrics.retirementGeneration=targets->generation;metrics.retirementHeads=0;
        for(auto head:targets->heads)metrics.retirementHeads+=head!=0;
        ReleaseSRWLockExclusive(&metricsLock);
    }
    if(!TryAcquireSRWLockExclusive(&phaseFence)){FullPlayerAimRetirementRefused("native_phase_busy");return false;}
    retirementDepth=1;FullPlayerAimRetirementRefused("drained");return true;
}
void FullPlayerAimEndRetirementDrain(){if(retirementDepth){retirementDepth=0;ReleaseSRWLockExclusive(&phaseFence);}}
void FullPlayerAimRetirementRefused(const char* reason){AcquireSRWLockExclusive(&metricsLock);metrics.retirementReason=reason;ReleaseSRWLockExclusive(&metricsLock);}
bool FullPlayerAimRetirementReady(const FullPlayerRetirementReceipt& r){
    if(!retirementDepth||phaseDepth||!r.serial||!r.owner.body||!r.owner.id||!r.owner.generation||
       !r.bodyDestroyed||!r.executorDestroyed||!r.serviceDestroyed||!r.inventoryReset||!r.inputDestroyed||
       !FullPlayerRetirementProofCurrent(r))return false;
    AcquireSRWLockShared(&metricsLock);
    const bool ok=r.serial>metrics.retiredSerial&&(!activeFailure.body||(activeFailure.body==r.owner.body&&
        activeFailure.id==r.owner.id&&activeFailure.generation==r.owner.generation));
    ReleaseSRWLockShared(&metricsLock);return ok;
}
void FullPlayerAimRetirementComplete(const FullPlayerRetirementReceipt& r){
    if(!FullPlayerAimRetirementReady(r))return;
    AcquireSRWLockExclusive(&metricsLock);activeFailure={};metrics.failed=false;metrics.retiredSerial=r.serial;
    metrics.retirementReason="retirement_consumed";ReleaseSRWLockExclusive(&metricsLock);
}
void FullPlayerAimStartOver(){
    AcquireSRWLockExclusive(&metricsLock);activeFailure={};metrics.failed=false;metrics.retirementReason="started_over";ReleaseSRWLockExclusive(&metricsLock);
}
FullPlayerAimSnapshot FullPlayerAimRead(){
    AcquireSRWLockShared(&metricsLock);auto out=metrics;ReleaseSRWLockShared(&metricsLock);
    out.installationFailed=attempted&&!installed;return out;
}
} // namespace aimp
