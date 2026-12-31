#include "game/clone_walk.h"
#include "game/npc_replica_native.h"
#include "game/gamepad_demo.h"
#include "game/clone_stance.h"
#include "game/clone_movement_guard.h"
#include "game/npc_live.h"
#include "core/log.h"
#include "core/frame_cost.h"
#include "core/hooks.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>

namespace aimp {
namespace {
uintptr_t base=0;
bool installed=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Handle {uint32_t request=0,control=0;};
static_assert(sizeof(Handle)==8);
using CreateFn=Handle* (__thiscall*)(void*,Handle*);
using SubmitFn=bool (__thiscall*)(void*);
using StopFn=void (__thiscall*)(void*);
using ReleaseFn=void (__thiscall*)(Handle*);
CreateFn create=nullptr;SubmitFn submit=nullptr;StopFn stop=nullptr;ReleaseFn release=nullptr;
using SchedulerFn=void (__thiscall*)(void*);
SchedulerFn originalScheduler=nullptr;
volatile LONG schedulerCalls=0;
bool Focus(){DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId();}
bool (*focused)()=&Focus;
struct Walk {
    bool nativeNpc=false;
    bool directed=false;
    float stepYaw=0,stepDistance=0.8f;
    float driveOrigin[3]={};
    uint32_t generation=0;
    bool pending=false,cancel=false;
    bool driving=false;
    bool speedOwned=false;
    uint32_t previousSpeed=0;
    uintptr_t steeringControl=0;
    int forward=0,right=0;
    float heading=0;
    DWORD inputAt=0,armedAt=0;
    CloneMovementIdentity identity;
    Handle handle;
    uintptr_t steering=0;
    DWORD queuedAt=0,started=0,reported=0;
    LONG phaseAtQueue=0;
    float origin[3]={};
    float startRoot[3]={};
};
Walk walk;
NpcStepSnapshot npcStep;
bool Copy(uintptr_t at,void* out,size_t n){
    __try{memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t n=0;Read(at,&n);return n;}
template<class T> void Put(uintptr_t at,T value){memcpy(reinterpret_cast<void*>(at),&value,sizeof(value));}
bool OwnedRequest(const Walk& w){
    const auto h=w.handle;
    return h.request && h.control && h.request==h.control+0xC &&
        Word(h.control)==base+0xEC23C0 && Word(h.control+4)>0 &&
        Word(h.request)==base+0xEB19AC && Word(h.request+0x10)==9 &&
        Word(h.request+0x14)==w.identity.body+0x2CD0;
}
// Does not require the actor to be alive or idle: cancellation also applies
// during combat, but only while the exact owning body still exists.
bool SameOwner(const Walk& w){
    const auto& t=w.identity;
    unsigned matches=0;
    for(unsigned slot=1;slot<18;++slot)if(Word(base+0x1307A48+slot*0xB0)==t.body)++matches;
    return matches==1 && Word(t.body)==base+0xEF5D80 && Word(t.body+0x50)==t.id &&
        Word(t.body+0x54)==t.pairA && Word(t.body+0x58)==t.pairB &&
        Word(t.body+0x7C8)==t.link && Word(t.body+0x2CD0)==t.body &&
        Word(base+0x1307A48)==t.player && Word(t.player+0x50)==t.playerId &&
        Word(t.player+0x7C8)==t.playerLink;
}
void Finish(const char* reason,bool keepDrive=false){
    const auto id=walk.identity.id;
    const Walk previous=walk;
    if(walk.handle.control){
        // Factory ownership is held for this entire experiment. Never recreate
        // a handle from borrowed pointers or stop a request belonging to a new actor.
        if(OwnedRequest(walk) && SameOwner(walk)){
            stop(reinterpret_cast<void*>(walk.handle.request));
            if(walk.nativeNpc)++npcStep.stops;
        }
        release(&walk.handle); // Native D770 destructor, exactly once per acquired handle.
        if(walk.nativeNpc)++npcStep.releases;
    }
    // Only restore our own unchanged scalar on the original independent object.
    // If native AI changed it or replaced the object/control, relinquish it.
    if(walk.speedOwned && SameOwner(walk) && Word(walk.identity.body+0x42A8)==walk.steering &&
       Word(walk.identity.body+0x42AC)==walk.steeringControl &&
       walk.steering!=Word(walk.identity.player+0x42A8))
        InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(walk.steering+0x194),walk.previousSpeed,1);
    float endRoot[3]={};
    if(previous.handle.control && SameOwner(previous) && Copy(previous.identity.body+0x70,endRoot,sizeof(endRoot))){
        const float dx=endRoot[0]-previous.startRoot[0],dz=endRoot[2]-previous.startRoot[2];
        if(previous.nativeNpc && std::isfinite(dx) && std::isfinite(dz))npcStep.horizontal=std::sqrt(dx*dx+dz*dz);
        AIMP_INFO("clone drive measurement: id=%u elapsed=%lums horizontal=%.3fm at request release (%s); post-release coast not included",
            id,GetTickCount()-previous.started,std::sqrt(dx*dx+dz*dz),reason);
    }
    if(walk.nativeNpc){npcStep.active=false;npcStep.state=reason;}
    walk={};
    if(keepDrive){walk=previous;walk.handle={};walk.pending=false;walk.cancel=false;walk.speedOwned=false;}
    AIMP_INFO("clone walk: ended id=%u (%s); own request released, no transform/animation restoration",id,reason);
}
bool Preflight(uint32_t id,uintptr_t body,CloneMovementIdentity& identity,uintptr_t& steering){
    if(!ReadCloneMovementIdentity(base,body,id,Read,identity) || identity.mode!=1 ||
       Word(body+0x2CD0)!=body)return false;
    steering=Word(body+0x42A8);
    uint32_t policy=0,speed=0;
    // Existing native steering policy is retained, not guessed or borrowed.
    return steering && steering!=Word(identity.player+0x42A8) &&
        Word(body+0x42AC) && Read(steering+0x190,&policy) && policy==0 &&
        Read(steering+0x194,&speed) && speed<=3;
}
bool NpcLease(uintptr_t body,uint32_t id,uint32_t generation){
    const auto idle=NpcIdleRead();const auto observed=NpcLiveRead();
    return generation && CharacterSpawnGeneration()==generation &&
        idle.active && idle.body==body && idle.id==id && idle.generation==generation &&
        observed.active && observed.body==body && observed.id==id && observed.generation==generation;
}
void SchedulerVisit(uintptr_t component,uintptr_t caller){
    // 3BFE5E calls288640 on Character+2CD0. Its ordinary enabled update
    // calls282900 at288751 before the request-list iterator begins.
    if(caller!=base+0x288756)return;
    frame_cost::Scope cost(frame_cost::Part::NpcHooks);
    InterlockedIncrement(&schedulerCalls);
    const uintptr_t actor=Word(component);
    if(actor && component==actor+0x2CD0 && Word(actor)==base+0xEF5D80){
        GamepadDemoTick(actor);
        CloneStanceTick(actor);
        CloneWalkTick(actor);
        NpcReplicaNativeSchedulerTick(actor);
    }
}
void __fastcall Scheduler(void* component,void*){
    SchedulerVisit(reinterpret_cast<uintptr_t>(component),reinterpret_cast<uintptr_t>(_ReturnAddress()));
    originalScheduler(component); // Exactly once, with the original this pointer.
}
}
void CloneWalkInstall(){
    if(installed)return;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t factory[]={0x51,0x56,0x8B,0x74,0x24,0x0C,0x56};
    const uint8_t submitBytes[]={0x8B,0x06,0x8B,0x50,0x04,0xFF,0xD2};
    const uint8_t cancelBytes[]={0x83,0x7E,0x0C,0x00,0xC6,0x46,0x18,0x00};
    const uint8_t releaseBytes[]={0x56,0x8B,0x71,0x04,0x85,0xF6,0x74,0x34};
    uint8_t schedulerEntry[]={0x6A,0xFF,0x68,0,0,0,0};
    const uint32_t seh=static_cast<uint32_t>(base+0xD26F50);
    memcpy(schedulerEntry+3,&seh,4);
    const uint8_t schedulerCall[]={0xE8,0xAA,0xA1,0xFF,0xFF};
    const uint8_t speedStore[]={0x89,0x88,0x94,0x01,0x00,0x00}; // EB00 native MoveInDirection.
    uint8_t bytes[8]={};
    if(!Copy(base+0x2823B0,bytes,sizeof(factory)) || memcmp(bytes,factory,sizeof(factory)) ||
       !Copy(base+0x283CFB,bytes,sizeof(submitBytes)) || memcmp(bytes,submitBytes,sizeof(submitBytes)) ||
       !Copy(base+0x283DCB,bytes,sizeof(cancelBytes)) || memcmp(bytes,cancelBytes,sizeof(cancelBytes)) ||
       !Copy(base+0xD770,bytes,sizeof(releaseBytes)) || memcmp(bytes,releaseBytes,sizeof(releaseBytes)) ||
       !Copy(base+0x282900,bytes,sizeof(schedulerEntry)) || memcmp(bytes,schedulerEntry,sizeof(schedulerEntry)) ||
       !Copy(base+0x288751,bytes,sizeof(schedulerCall)) || memcmp(bytes,schedulerCall,sizeof(schedulerCall)) ||
       !Copy(base+0xED39,bytes,sizeof(speedStore)) || memcmp(bytes,speedStore,sizeof(speedStore)) ||
       Word(base+0xEB19AC)!=base+0x27F830 || Word(base+0xEB19B4)!=base+0x2815A0 ||
       Word(base+0xEB19B8)!=base+0x2813A0){AIMP_WARN("clone walk: signature mismatch; disabled");return;}
    create=reinterpret_cast<CreateFn>(base+0x2823B0);
    submit=reinterpret_cast<SubmitFn>(base+0x283CE0);
    stop=reinterpret_cast<StopFn>(base+0x283DB0);
    release=reinterpret_cast<ReleaseFn>(base+0xD770);
    installed=HookFunction(reinterpret_cast<void*>(base+0x282900),reinterpret_cast<void*>(&Scheduler),reinterpret_cast<void**>(&originalScheduler));
    if(installed){CloneStanceInstall(base);GamepadDemoInstall();}
    AIMP_INFO("clone walk: regular request-update hook=%d; Ctrl+Shift+8 short test; Ctrl+Shift+5 arrow drive uses native Slow=1 with scoped restore",installed);
}
bool CloneWalkBusy(){AcquireSRWLockShared(&lock);bool busy=walk.driving || walk.pending || walk.handle.control;ReleaseSRWLockShared(&lock);return busy;}
const char* NpcStepQueue(uint32_t id,uintptr_t body,uint32_t generation,bool directed,float yaw,float distance){
    if(!installed)return "movement_hook_unavailable";
    if(!std::isfinite(yaw)||std::fabs(yaw)>3.142f||!std::isfinite(distance)||distance<.1f||distance>.8f)return "invalid_step_arguments";
    if(!NpcLease(body,id,generation))return "requires_matching_observer_and_idle";
    CloneMovementIdentity identity;uintptr_t steering=0;
    if(!Preflight(id,body,identity,steering))return "native_step_preflight_refused";
    AcquireSRWLockExclusive(&lock);
    if(walk.driving || walk.pending || walk.handle.control){ReleaseSRWLockExclusive(&lock);return "movement_already_active";}
    npcStep={};npcStep.active=true;npcStep.body=body;npcStep.id=id;npcStep.generation=generation;npcStep.state="queued";
    walk={};walk.nativeNpc=true;walk.generation=generation;walk.pending=true;
    walk.directed=directed;walk.stepYaw=yaw;walk.stepDistance=distance;
    walk.identity=identity;walk.steering=steering;walk.queuedAt=GetTickCount();
    walk.phaseAtQueue=InterlockedCompareExchange(&schedulerCalls,0,0);
    ReleaseSRWLockExclusive(&lock);
    return "queued";
}
void NpcStepCancel(){AcquireSRWLockExclusive(&lock);if(walk.nativeNpc)walk.cancel=true;ReleaseSRWLockExclusive(&lock);}
NpcStepSnapshot NpcStepRead(){AcquireSRWLockShared(&lock);auto s=npcStep;s.available=installed;ReleaseSRWLockShared(&lock);return s;}
const char* NpcDriveBegin(uint32_t id,uintptr_t body,uint32_t generation){
    if(!installed)return "movement_hook_unavailable";
    if(!NpcLease(body,id,generation))return "requires_matching_observer_and_idle";
    CloneMovementIdentity identity;uintptr_t steering=0;float origin[3]={};
    if(!Preflight(id,body,identity,steering)||!Copy(body+0x70,origin,sizeof(origin))||!CloneRootInTestRange(origin,origin))return "native_step_preflight_refused";
    AcquireSRWLockExclusive(&lock);
    if(walk.driving||walk.pending||walk.handle.control){ReleaseSRWLockExclusive(&lock);return "movement_already_active";}
    walk={};walk.nativeNpc=walk.directed=walk.driving=true;walk.generation=generation;
    walk.identity=identity;walk.steering=steering;walk.inputAt=walk.armedAt=GetTickCount();
    memcpy(walk.driveOrigin,origin,sizeof(origin));
    npcStep={};npcStep.active=true;npcStep.body=body;npcStep.id=id;npcStep.generation=generation;npcStep.state="drive_armed";
    ReleaseSRWLockExclusive(&lock);return "armed";
}
bool NpcDriveUpdate(uint32_t id,uintptr_t body,uint32_t generation,float yaw){
    if(!std::isfinite(yaw)||std::fabs(yaw)>3.142f)return false;
    AcquireSRWLockExclusive(&lock);
    const bool accepted=walk.nativeNpc&&walk.driving&&!walk.cancel&&walk.identity.body==body&&walk.identity.id==id&&walk.generation==generation&&
        GetTickCount()-walk.inputAt<=250 && GetTickCount()-walk.armedAt<6000;
    if(accepted){walk.forward=1;walk.right=0;walk.stepYaw=yaw;walk.inputAt=GetTickCount();}
    ReleaseSRWLockExclusive(&lock);return accepted;
}
void CloneWalkCancel(){AcquireSRWLockExclusive(&lock);walk.cancel=true;ReleaseSRWLockExclusive(&lock);}
bool CloneWalkQueue(uint32_t id,uintptr_t body){
    if(!installed || !focused())return false;
    CloneMovementIdentity identity;uintptr_t steering=0;
    if(!Preflight(id,body,identity,steering))return false;
    AcquireSRWLockExclusive(&lock);
    const bool accepted=!walk.driving && !walk.pending && !walk.handle.control;
    if(accepted){walk={};walk.pending=true;walk.identity=identity;walk.steering=steering;walk.queuedAt=GetTickCount();walk.phaseAtQueue=InterlockedCompareExchange(&schedulerCalls,0,0);}
    ReleaseSRWLockExclusive(&lock);
    if(accepted)AIMP_INFO("clone walk: queued id=%u; awaiting regular request-update phase (250ms deadline)",id);
    return accepted;
}
bool CloneDriveArm(uint32_t id,uintptr_t body){
    if(!installed || !focused())return false;
    CloneMovementIdentity identity;uintptr_t steering=0;float yaw=0;
    if(!Preflight(id,body,identity,steering) || !Copy(body+0x174,&yaw,4) ||
       !std::isfinite(yaw) || std::fabs(yaw)>3.142f)return false;
    AcquireSRWLockExclusive(&lock);
    const bool accepted=!walk.driving && !walk.pending && !walk.handle.control;
    if(accepted){
        walk={};walk.driving=true;walk.identity=identity;walk.steering=steering;
        walk.heading=yaw;walk.inputAt=walk.armedAt=GetTickCount();
    }
    ReleaseSRWLockExclusive(&lock);
    if(accepted)AIMP_INFO("clone drive: ARMED id=%u heading=%.3f; arrows relative to initial heading, release stops, Ctrl+Shift+5 cancels; 120s lease",id,yaw);
    return accepted;
}
void CloneDriveInput(int forward,int right,bool allowed){
    AcquireSRWLockExclusive(&lock);
    if(walk.driving && !walk.nativeNpc){
        if(!allowed || forward < -1 || forward > 1 || right < -1 || right > 1)walk.cancel=true;
        else {walk.forward=forward;walk.right=right;walk.inputAt=GetTickCount();}
    }
    ReleaseSRWLockExclusive(&lock);
}
void CloneWalkTick(uintptr_t actor){
    // Scheduler calls this before iterating its list, only from288756.
    // Present only queues/cancels; handles are
    // created/submitted/stopped/released exclusively here.
    AcquireSRWLockExclusive(&lock);
    if(!walk.driving && !walk.pending && !walk.handle.control){ReleaseSRWLockExclusive(&lock);return;}
    const DWORD now=GetTickCount();
    if(!SameOwner(walk)){Finish("owner lifetime changed; no stale owner call");ReleaseSRWLockExclusive(&lock);return;}
    if(actor!=walk.identity.body){ReleaseSRWLockExclusive(&lock);return;}
    if(walk.nativeNpc){
        ++npcStep.visits;
        if(!NpcLease(actor,walk.identity.id,walk.generation) || (GetAsyncKeyState(VK_F10)&0x8000)){
            Finish("npc_lease_or_world_changed");ReleaseSRWLockExclusive(&lock);return;
        }
    }
    if(walk.cancel || (!walk.nativeNpc && !focused())){Finish("cancel/focus loss");ReleaseSRWLockExclusive(&lock);return;}
    CloneMovementIdentity live;
    bool valid=ReadCloneMovementIdentity(base,actor,walk.identity.id,Read,live);
    // Our native action is allowed to change locomotion mode. Paired/dead
    // checks above remain mandatory; request state detects native replacement.
    live.mode=walk.identity.mode;
    valid=valid && live.Same(walk.identity) && Word(actor+0x42A8)==walk.steering;
    if(!valid){Finish("interaction/death/identity changed");ReleaseSRWLockExclusive(&lock);return;}
    if(walk.driving){
        const uint32_t mode=Word(actor+0x2CF0);
        float nativeRoot[3]={};
        if(walk.nativeNpc && (now-walk.armedAt>=6000 || !Copy(actor+0x70,nativeRoot,sizeof(nativeRoot)) ||
            !CloneRootInTestRange(walk.driveOrigin,nativeRoot))){Finish("npc_drive_duration_or_range");ReleaseSRWLockExclusive(&lock);return;}
        if(now-walk.inputAt>250 || now-walk.armedAt>=120000 ||
           (mode!=1 && mode!=2) || Word(walk.steering+0x190)!=0 ||
           (walk.speedOwned && (Word(actor+0x42AC)!=walk.steeringControl || Word(walk.steering+0x194)!=1))){
            Finish("drive input expired/lease/action changed");ReleaseSRWLockExclusive(&lock);return;
        }
        if(!walk.forward && !walk.right){
            if(walk.handle.control)Finish("drive keys released",true);
            ReleaseSRWLockExclusive(&lock);return;
        }
        if(!walk.handle.control){
            // Wait for native deceleration to return to idle before a new request.
            if(mode!=1){ReleaseSRWLockExclusive(&lock);return;}
            walk.pending=true;walk.queuedAt=now;
        }
    }
    if(walk.pending){
        CloneMovementIdentity fresh;uintptr_t steering=0;float yaw=0;
        if(now-walk.queuedAt>250 || !Preflight(walk.identity.id,actor,fresh,steering) ||
           !fresh.Same(walk.identity) || steering!=walk.steering ||
           !Copy(actor+0x174,&yaw,4) || !std::isfinite(yaw) || std::fabs(yaw)>3.142f ||
           !Copy(actor+0x70,walk.origin,sizeof(walk.origin)) || !CloneRootInTestRange(walk.origin,walk.origin)){
            Finish("stale queue/preflight");ReleaseSRWLockExclusive(&lock);return;
        }
        create(reinterpret_cast<void*>(actor+0x2CD0),&walk.handle);
        if(walk.nativeNpc)++npcStep.creates;
        if(!OwnedRequest(walk)){Finish("factory result rejected");ReleaseSRWLockExclusive(&lock);return;}
        if(walk.driving){
            walk.steeringControl=Word(actor+0x42AC);walk.previousSpeed=Word(walk.steering+0x194);
            if(!walk.steeringControl || walk.previousSpeed>3 ||
               InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(walk.steering+0x194),1,walk.previousSpeed)!=static_cast<LONG>(walk.previousSpeed)){
                Finish("speed ownership changed before submit");ReleaseSRWLockExclusive(&lock);return;
            }
            walk.speedOwned=true;
            AIMP_INFO("clone drive: scoped native speed Slow=1 (previous=%u)",walk.previousSpeed);
        }
        const uintptr_t request=walk.handle.request;
        if(walk.nativeNpc && walk.directed)yaw=walk.stepYaw;
        if(walk.driving)yaw=std::remainder(walk.heading+std::atan2(static_cast<float>(walk.right),static_cast<float>(walk.forward)),6.283185307f);
        if(walk.nativeNpc && walk.directed)yaw=walk.stepYaw;
        const float distance=walk.nativeNpc?walk.stepDistance:0.8f;
        Put<float>(request+0x1C,yaw);Put<float>(request+0x20,1.0f);Put<float>(request+0x24,distance);
        if(walk.nativeNpc){npcStep.yaw=yaw;npcStep.distance=distance;}
        Put<uint8_t>(request+0x34,1);
        walk.pending=false;walk.started=walk.reported=now;
        memcpy(walk.startRoot,walk.origin,sizeof(walk.startRoot));
        const bool accepted=submit(reinterpret_cast<void*>(request));
        if(walk.nativeNpc){++npcStep.submits;npcStep.requestState=Word(request+0xC);npcStep.state=accepted?"submitted":"submission_refused";}
        if(!accepted){Finish("native submission refused");ReleaseSRWLockExclusive(&lock);return;}
        Put<uint8_t>(request+0x18,1); // Same ordering as native EB00.
        AIMP_INFO("clone walk: SUBMITTED id=%u request=%08X state=%u yaw=%.3f distance=%.3f speedType=%u thread=%lu; engine owns locomotion",
            walk.identity.id,static_cast<unsigned>(request),Word(request+0xC),yaw,distance,Word(walk.steering+0x194),GetCurrentThreadId());
    }else{
        float root[3]={};const uint32_t state=Word(walk.handle.request+0xC);
        if(walk.nativeNpc)npcStep.requestState=state;
        if(!OwnedRequest(walk) || (state!=1 && state!=2)){
            Finish("native request completed/replaced/ownership invalid");ReleaseSRWLockExclusive(&lock);return;
        }
        if(!walk.driving && now-walk.started>=3000){
            Finish("three-second test deadline");ReleaseSRWLockExclusive(&lock);return;
        }
        if(
           !Copy(actor+0x70,root,sizeof(root)) || !CloneRootInTestRange(walk.origin,root)){
            Finish("root displacement range guard");ReleaseSRWLockExclusive(&lock);return;
        }
        if(walk.nativeNpc){
            const float dx=root[0]-walk.startRoot[0],dz=root[2]-walk.startRoot[2];
            npcStep.horizontal=std::sqrt(dx*dx+dz*dz);
            if(Word(actor+0x2CF0)!=1 && Word(actor+0x2CF0)!=2){Finish("npc_mode_changed");ReleaseSRWLockExclusive(&lock);return;}
        }
        if(walk.driving){
            // Refresh only our owned request. Native callback2813A0 consumes +34,
            // reanchors distance at the current root and updates steering itself.
            const float yaw=walk.nativeNpc?walk.stepYaw:std::remainder(walk.heading+std::atan2(static_cast<float>(walk.right),static_cast<float>(walk.forward)),6.283185307f);
            if(walk.nativeNpc)npcStep.yaw=yaw;
            Put<float>(walk.handle.request+0x1C,yaw);
            Put<uint8_t>(walk.handle.request+0x34,1);
            memcpy(walk.origin,root,sizeof(root)); // Per-native-visit jump guard, not a teleport.
        }
        if(now-walk.reported>=500){walk.reported=now;float remaining=0;Copy(walk.steering+4,&remaining,4);
            AIMP_INFO("clone walk: id=%u state=%u mode=%u root=(%.3f,%.3f,%.3f) remaining=%.3f; animation requires observation",
                walk.identity.id,state,Word(actor+0x2CF0),root[0],root[1],root[2],remaining);
        }
    }
    ReleaseSRWLockExclusive(&lock);
}
void CloneWalkPoll(){
    CloneStancePoll();
    AcquireSRWLockExclusive(&lock);
    if(walk.pending && GetTickCount()-walk.queuedAt>250){
        const LONG visits=InterlockedCompareExchange(&schedulerCalls,0,0)-walk.phaseAtQueue;
        const auto id=walk.identity.id;
        if(walk.nativeNpc){npcStep.active=false;npcStep.state="queue_expired";}
        walk={};
        AIMP_INFO("clone walk: queue expired id=%u; regular scheduler visits=%ld, no matching clone phase; no native allocation or call",id,visits);
    }
    if(walk.handle.control && !walk.driving && GetTickCount()-walk.started>=3000)walk.cancel=true;
    if(walk.driving && ((!walk.nativeNpc && !focused()) || GetTickCount()-walk.inputAt>250 ||
        GetTickCount()-walk.armedAt>=(walk.nativeNpc?6000u:120000u)))walk.cancel=true;
    ReleaseSRWLockExclusive(&lock);
}
}
