#include "game/clone_sight.h"
#include "game/test_lease.h"
#include "game/clone_movement_guard.h"
#include "game/clone_pose.h"
#include "game/sight_points.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>

namespace aimp { namespace {
uintptr_t sightBase=0;
bool sightInstalled=false;
SRWLOCK sightLock=SRWLOCK_INIT;
// Native vector is begin/end/capacity pointers, NOT a Havok array header.
struct NativePoints {sight::Vec* begin; sight::Vec* end; sight::Vec* capacity; uint32_t allocator=0;};
static_assert(sizeof(sight::Vec)==12 && sizeof(NativePoints)==16);
using PointsFn=void (__thiscall*)(void*,const sight::Vec*,NativePoints*);
using ReserveFn=void (__thiscall*)(NativePoints*,unsigned);
PointsFn originalSight=nullptr;ReserveFn reserveSight=nullptr;
bool SightCopy(uintptr_t at,void* out,size_t bytes){
    __try{memcpy(out,reinterpret_cast<const void*>(at),bytes);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool SightRead(uintptr_t at,uint32_t* out){return SightCopy(at,out,4);}
uint32_t SightWord(uintptr_t at){uint32_t v=0;SightRead(at,&v);return v;}
// Separate from the adapter lock: renderer capture holds poseLock while
// copying this cache. The visibility hook never holds this lock across pose APIs.
SRWLOCK sourceSightLock=SRWLOCK_INIT;
struct SourceSight {uintptr_t body=0;uint32_t id=0,link=0,at=0,captured=0,rejected=0;sight::Basis basis;};
SourceSight sourceSight;
uintptr_t SightPlayer(){
    const auto world=SightWord(sightBase+0x12F0C88),manager=world?SightWord(world+8):0;
    const auto array=manager&&SightWord(manager+0x84)?SightWord(manager+0x80):0;
    return array?SightWord(array):0;
}
void CaptureSourceSight(uintptr_t body,const sight::Vec* observer,const NativePoints* output){
    if(!body||SightPlayer()!=body||SightWord(body)!=sightBase+0xEF5D80)return;
    const auto id=SightWord(body+0x50),link=SightWord(body+0x7C8),profile=SightWord(body+0x64);
    sight::Root root;sight::Vec eye;sight::Points points;NativePoints vector;
    bool valid=id&&link&&profile&&SightWord(profile+4)==0&&(SightWord(body+0x33C)&0xffff)&&
        SightCopy(body+0x70,&root.position,12)&&SightCopy(body+0x174,&root.yaw,4)&&
        SightCopy(reinterpret_cast<uintptr_t>(observer),&eye,sizeof(eye))&&
        SightCopy(reinterpret_cast<uintptr_t>(output),&vector,sizeof(vector));
    sight::Basis basis;
    if(valid){const auto begin=reinterpret_cast<uintptr_t>(vector.begin),end=reinterpret_cast<uintptr_t>(vector.end),cap=reinterpret_cast<uintptr_t>(vector.capacity);
        valid=begin && end>=begin && end-begin==sizeof(points) && cap>=end &&
            SightCopy(begin,&points,sizeof(points)) && sight::Capture(points,root,eye,basis) &&
            SightPlayer()==body && SightWord(body+0x50)==id && SightWord(body+0x7C8)==link &&
            SightWord(body+0x64)==profile && SightWord(profile+4)==0 && (SightWord(body+0x33C)&0xffff);
    }
    if(!TryAcquireSRWLockExclusive(&sourceSightLock))return;
    sourceSight.body=body;sourceSight.id=id;sourceSight.link=link;
    sourceSight.basis=valid?basis:sight::Basis{};sourceSight.at=GetTickCount();
    if(valid)++sourceSight.captured;else ++sourceSight.rejected;
    ReleaseSRWLockExclusive(&sourceSightLock);
}
struct SightState {bool active=false;DWORD start=0,report=0;CloneMovementIdentity identity;
    uint32_t applied=0,rejected=0;uint64_t peer=0,stream=0;uint32_t generation=0;};
SightState sightState;
bool SightFocus(){DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId() || TestLeaseActive();}
bool SightRoot(uintptr_t body,sight::Root& root){
    return SightCopy(body+0x70,&root.position,12) && SightCopy(body+0x174,&root.yaw,4) && sight::Valid(root);
}
bool SightLive(){
    CloneMovementIdentity live;
    if(GetTickCount()-sightState.start>=120000 ||
        !ReadCloneMovementIdentity(sightBase,sightState.identity.body,sightState.identity.id,SightRead,live,true) ||
        !sightState.identity.Same(live))return false;
    if(sightState.peer){uint64_t peer=0,stream=0;uint32_t generation=0;
        return ClonePosePeerBinding(live.id,live.body,peer,stream,generation) &&
            peer==sightState.peer && stream==sightState.stream && generation==sightState.generation;
    }
    return ClonePoseLocalActive() && (SightWord(live.player+0x33C)&0xffff) &&
        SightWord(live.player+0x64) && SightWord(SightWord(live.player+0x64)+4)==0;
}
void SightEnd(const char* why){
    if(sightState.active)AIMP_INFO("clone sight: off (%s); applied=%u rejected=%u; native sight restored",why,sightState.applied,sightState.rejected);
    sightState.active=false;
}
bool AdaptSight(uintptr_t body,const sight::Vec* observer,NativePoints* output){
    // Called synchronously from the real visibility query, never Present or
    // an external thread. Stack storage has room for the verified four points;
    // the native reserve/append helpers will not allocate or own it.
    if(body!=sightState.identity.body || !SightLive())return false;
    sight::Root source,target;sight::Vec eye;
    if(!SightRoot(body,target)||
       !SightCopy(reinterpret_cast<uintptr_t>(observer),&eye,12)||!sight::Valid(eye))return false;
    sight::Points local,translated;
    if(sightState.peer){
        sight::Basis basis;
        if(!ClonePosePeerSightRead(sightState.identity.id,body,sightState.peer,sightState.stream,sightState.generation,basis)||
           !sight::Generate(basis,target,eye,translated))return false;
    }else{
        if(!SightRoot(sightState.identity.player,source))return false;
        const sight::Vec localEye=sight::Map(eye,target,source);
        if(!sight::Valid(localEye))return false;
        NativePoints scratch{local.point,local.point,local.point+4,0};
        originalSight(reinterpret_cast<void*>(sightState.identity.player),&localEye,&scratch);
        if(scratch.begin!=local.point || scratch.end!=local.point+4 || scratch.capacity!=local.point+4 ||
           !sight::Remap(local,source,target,translated))return false;
    }
    if(!SightLive())return false;
    // The caller owns this native vector; use its allocator to grow it. Never
    // return a pointer to the scratch array or replace ownership with our memory.
    reserveSight(output,4);
    memcpy(output->begin,translated.point,sizeof(translated.point));
    output->end=output->begin+4;
    ++sightState.applied;
    if(sightState.applied<=4)AIMP_INFO("clone sight: id=%u points=4 first=(%.3f,%.3f,%.3f) observer=(%.3f,%.3f,%.3f)",
        sightState.identity.id,translated.point[0].x,translated.point[0].y,translated.point[0].z,eye.x,eye.y,eye.z);
    return true;
}
void __fastcall SightQuery(void* body,void*,const sight::Vec* observer,NativePoints* output){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    // All original queries run first. Unrelated callers/actors are unmodified.
    originalSight(body,observer,output);
    if(caller==sightBase+0x3257AA)CaptureSourceSight(reinterpret_cast<uintptr_t>(body),observer,output);
    if(caller!=sightBase+0x3257AA || !TryAcquireSRWLockExclusive(&sightLock))return;
    if(sightState.active && reinterpret_cast<uintptr_t>(body)==sightState.identity.body){
        if(!SightLive())SightEnd("identity, pose lease or native combat/death");
        else if(!AdaptSight(reinterpret_cast<uintptr_t>(body),observer,output))++sightState.rejected;
    }
    ReleaseSRWLockExclusive(&sightLock);
}
} // namespace
void CloneSightInstall(){
    if(sightInstalled)return;sightBase=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const uint8_t query[]={0x83,0xEC,0x2C,0x56,0x6A,0,0x8D,0x44,0x24,0x28};
    const uint8_t caller[]={0xE8,0x46,0x57,0x0A,0,0x8B,0x4D,8};
    const uint8_t reserve[]={0x55,0x8B,0xEC,0x6A,0xFF};
    const uint8_t append[]={0x56,0x8B,0x74,0x24,8,0x57,0x8B,0xF9};
    uint8_t bytes[16];
    if(!SightCopy(sightBase+0x3CAEF0,bytes,sizeof(query)) || memcmp(bytes,query,sizeof(query)) ||
       !SightCopy(sightBase+0x3257A5,bytes,sizeof(caller)) || memcmp(bytes,caller,sizeof(caller)) ||
       !SightCopy(sightBase+0x313A80,bytes,sizeof(reserve)) || memcmp(bytes,reserve,sizeof(reserve)) ||
       !SightCopy(sightBase+0x3C5B30,bytes,sizeof(append)) || memcmp(bytes,append,sizeof(append))){
        AIMP_WARN("clone sight: signature mismatch; disabled");return;
    }
    reserveSight=reinterpret_cast<ReserveFn>(sightBase+0x313A80);
    sightInstalled=HookFunction(reinterpret_cast<void*>(sightBase+0x3CAEF0),reinterpret_cast<void*>(&SightQuery),reinterpret_cast<void**>(&originalSight));
    AIMP_INFO("clone sight: hook=%d; Ctrl+Shift+2 toggles 120s native-player sight loopback; raycasts unchanged",sightInstalled);
}
bool CloneSightBegin(uint32_t id,uintptr_t body){
    SightState fresh;
    if(!sightInstalled || !SightFocus() ||
       !ReadCloneMovementIdentity(sightBase,body,id,SightRead,fresh.identity,true) ||
       (fresh.identity.mode!=1 && fresh.identity.mode!=2))return false;
    if(!ClonePoseLocalActive() && !ClonePosePeerBinding(id,body,fresh.peer,fresh.stream,fresh.generation))return false;
    fresh.active=true;fresh.start=fresh.report=GetTickCount();
    AcquireSRWLockExclusive(&sightLock);sightState=fresh;ReleaseSRWLockExclusive(&sightLock);
    AIMP_INFO("clone sight: armed id=%u peer=%llu; observer-dependent points, host raycasts; locker occupancy unchanged",id,fresh.peer);return true;
}
bool CloneSightActive(){AcquireSRWLockShared(&sightLock);bool active=sightState.active;ReleaseSRWLockShared(&sightLock);return active;}
void CloneSightClear(){AcquireSRWLockExclusive(&sightLock);SightEnd("cancelled");ReleaseSRWLockExclusive(&sightLock);}
void CloneSightPoll(){
    AcquireSRWLockExclusive(&sightLock);
    if(sightState.active){
        if(!SightFocus()||!SightLive())SightEnd("focus/identity/pose/combat/death/lease");
        else if(GetTickCount()-sightState.report>=2000){sightState.report=GetTickCount();
            AIMP_INFO("clone sight: peer=%llu applied=%u rejected=%u; host raycasts active",sightState.peer,sightState.applied,sightState.rejected);}
    }ReleaseSRWLockExclusive(&sightLock);
}
bool CloneSightSourceRead(uintptr_t body,uint32_t id,uint32_t link,sight::Basis& out){
    out={};bool ok=false;AcquireSRWLockShared(&sourceSightLock);
    if(body && sourceSight.body==body && sourceSight.id==id && sourceSight.link==link &&
       GetTickCount()-sourceSight.at<=100 && sourceSight.basis.valid){out=sourceSight.basis;ok=true;}
    ReleaseSRWLockShared(&sourceSightLock);return ok;
}
CloneSightSnapshot CloneSightGetSnapshot(){
    CloneSightSnapshot out;AcquireSRWLockShared(&sightLock);
    out.active=sightState.active;out.peer=sightState.peer!=0;out.applied=sightState.applied;out.rejected=sightState.rejected;
    ReleaseSRWLockShared(&sightLock);AcquireSRWLockShared(&sourceSightLock);
    out.captured=sourceSight.captured;out.captureRejected=sourceSight.rejected;
    if(sourceSight.basis.valid)out.sourceAgeMs=GetTickCount()-sourceSight.at;
    ReleaseSRWLockShared(&sourceSightLock);return out;
}
}
