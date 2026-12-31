#include "game/gamepad_demo.h"
#include "game/npc_replica_ai.h"
#include "game/alien_replica_owner.h"
#include "game/alien_paired_native.h"
#include "game/alien_perception.h"
#include "game/gamepad_branch_guard.h"
#include "game/clone_movement_guard.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>
#include <cmath>
namespace aimp { namespace {
uintptr_t base=0;
bool installed=false;
SRWLOCK mutex=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&mutex);} ~Lock(){ReleaseSRWLockExclusive(&mutex);}};
using Predicate=uint32_t(__thiscall*)(void*,uintptr_t,uintptr_t);
using Action=void(__thiscall*)(void*,uintptr_t,uintptr_t);
Predicate originalPredicate=nullptr; Action originalAction=nullptr;
struct Trial {
    GamepadDemoSnapshot status;
    CloneMovementIdentity identity;
    uint32_t generation=0; uintptr_t world=0,manager=0,camera=0;
    ULONGLONG deadline=0; uint8_t activeBefore=0;
    float orbitBefore=0,origin[3]={};
} trial;
struct IdleTrial {
    NpcIdleSnapshot status;
    CloneMovementIdentity identity;
    uintptr_t executor=0;
    uint64_t deadline=0;
} idle;
bool Copy(uintptr_t at,void* out,size_t n){
    __try{memcpy(out,reinterpret_cast<void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t n=0;Read(at,&n);return n;}
uint8_t Byte(uintptr_t at){uint8_t n=0;Copy(at,&n,1);return n;}
template<class T> void Put(uintptr_t at,T n){memcpy(reinterpret_cast<void*>(at),&n,sizeof(n));}
bool CameraOwned(){return Word(base+0x12F0C88)==trial.world &&
    Word(trial.world+0x58)==trial.manager && Word(trial.manager+0x1F0)==trial.camera &&
    Word(trial.camera)==base+0xDC6914;}
bool ActorOwned(){
    const auto& t=trial.identity; CloneMovementIdentity now;
    return CharacterSpawnGeneration()==trial.generation &&
        ReadCloneMovementIdentity(base,t.body,t.id,Read,now) &&
        now.body==t.body && now.link==t.link && now.pairA==t.pairA && now.pairB==t.pairB &&
        now.player==t.player && now.playerId==t.playerId && now.playerLink==t.playerLink;
}
void End(const char* reason){
    // Relinquish selection before letting the tree shut down its own requests.
    // No request handles, transforms, controller pointers or role flags written.
    if(trial.status.active && CameraOwned() && Word(trial.camera+0x20C)==trial.identity.body){
        if(Byte(trial.manager+0x221)==1)Put<uint8_t>(trial.manager+0x221,0);
        Put<uint32_t>(trial.camera+0x20C,0);
        if(Byte(trial.camera+0x14D)==1)Put(trial.camera+0x14D,trial.activeBefore);
        // Orbit distance is our temporary view preference; native input may
        // change it during the lease, and it is restored on releasing this camera.
        Put(trial.camera+0x240,trial.orbitBefore);
    }
    trial.status.active=false;trial.status.pending=false;trial.status.state=reason;
    trial.status.remainingMs=0;
    AIMP_INFO("gamepad demo: %s id=%u branches=%u actionCalls=%u distance=%.3f",reason,
        trial.status.id,trial.status.branches,trial.status.actions,trial.status.distance);
}
bool IdleOwned(){
    CloneMovementIdentity now;
    const auto& t=idle.identity;
    return CharacterSpawnGeneration()==idle.status.generation &&
        ReadCloneMovementIdentity(base,t.body,t.id,Read,now) &&
        now.body==t.body && now.id==t.id && now.link==t.link &&
        now.pairA==t.pairA && now.pairB==t.pairB &&
        now.player==t.player && now.playerId==t.playerId && now.playerLink==t.playerLink &&
        Word(t.body+0x34D8)==idle.executor && Word(idle.executor)==base+0xEEDF24 &&
        Word(idle.executor+0xC)==t.body && Word(idle.executor+0x10)==t.id &&
        Word(t.body+0x64) && Word(Word(t.body+0x64)+4)==2;
}
void IdleEnd(const char* reason){
    idle.status.active=false;idle.status.state=reason;idle.status.remainingMs=0;
    AIMP_INFO("npc idle: %s id=%u branchHits=%u; native tree owns action teardown",
        reason,idle.status.id,idle.status.branchHits);
}
void IdlePoll(){
    if(!idle.status.active)return;
    const auto now=GetTickCount64();
    if(GetAsyncKeyState(VK_F10)&0x8000)IdleEnd("F10_released");
    else if(now>=idle.deadline)IdleEnd("lease_expired");
    else if(!IdleOwned())IdleEnd("actor_changed_or_interacting");
    else idle.status.remainingMs=uint32_t(idle.deadline-now);
}
uint32_t __fastcall Debug(void* node,void*,uintptr_t actor,uintptr_t context){
    if(NpcReplicaGateIdleOverride(reinterpret_cast<uintptr_t>(node),actor))return 1;
    if(AlienReplicaOwnerIdleOverride(reinterpret_cast<uintptr_t>(node),actor))return 1;
    bool force=false;
    {Lock lock;
        if(idle.status.active && actor==idle.identity.body)IdlePoll();
        if(IsIdleDebugBranch(base,reinterpret_cast<uintptr_t>(node),actor,
                idle.identity.body,idle.status.active,Read)){
            ++idle.status.branchHits;idle.status.state="branch_overridden";
            return 1; // Lock releases before returning to the engine's normal traversal.
        }
        force=IsGamepadDebugBranch(base,reinterpret_cast<uintptr_t>(node),actor,
            trial.identity.body,trial.status.active,Read) && ActorOwned() && CameraOwned() &&
            Byte(trial.manager+0x221)==1 && Word(trial.camera+0x20C)==actor;
        if(force)++trial.status.branches;
    }
    return force?1:originalPredicate(node,actor,context);
}
void __fastcall Move(void* node,void*,uintptr_t actor,uintptr_t context){
    {Lock lock;if(trial.status.active && actor==trial.identity.body)++trial.status.actions;}
    originalAction(node,actor,context);
}
} // namespace
void GamepadDemoInstall(){
    if(installed)return;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t predicate[]={0x33,0xC0,0x38,0x41,0x14,0x0F,0x95,0xC0,0xC2,0x08,0x00};
    const uint8_t action[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    uint8_t bytes[16]={};
    if(!Copy(base+0x2EF6F0,bytes,sizeof(predicate)) || memcmp(bytes,predicate,sizeof(predicate)) ||
       !Copy(base+0xE580,bytes,sizeof(action)) || memcmp(bytes,action,sizeof(action)) ||
       Word(base+0xEE4870+0x3E0)!=base+0x2EF6F0 || Word(base+0xEDFF28+0x3E0)!=base+0x123F0 ||
       Word(base+0xEBF208+0x3E0)!=base+0xE580){AIMP_WARN("gamepad demo: signature mismatch");return;}
    const bool p=HookFunction(reinterpret_cast<void*>(base+0x2EF6F0),reinterpret_cast<void*>(&Debug),reinterpret_cast<void**>(&originalPredicate));
    AlienReplicaOwnerSetIdleHook(p);
    if(p){AlienReplicaOwnerInstall();AlienPairedNativeInstall(base);AlienPerceptionInstall();}
    const bool a=p && HookFunction(reinterpret_cast<void*>(base+0xE580),reinterpret_cast<void*>(&Move),reinterpret_cast<void**>(&originalAction));
    installed=p&&a;AIMP_INFO("gamepad demo: installed=%d; 60s native gamepad lease, F10 release",installed);
}
const char* GamepadDemoStart(const CharacterSpawnSnapshot& spawn){
    Lock lock;
    if(idle.status.active)return "release_npc_idle_first";
    if(!installed)return "gamepad_hooks_unavailable";
    if(trial.status.active || trial.status.pending)return "gamepad_already_active";
    CloneMovementIdentity identity;
    if(!spawn.verified || spawn.poisoned || !spawn.generation ||
       !ReadCloneMovementIdentity(base,spawn.body,spawn.requestedId,Read,identity) || identity.mode!=1)
        return "requires_verified_idle_independent_actor";
    const auto profile=Word(spawn.body+0x64),kind=profile?Word(profile+4):0;
    if(kind!=1 && kind!=2)return "requires_alien_or_android_profile";
    trial={};trial.identity=identity;trial.generation=spawn.generation;
    trial.status.id=spawn.requestedId;trial.status.pending=true;trial.status.state="queued";
    trial.deadline=GetTickCount64()+5000;
    return "queued";
}
void GamepadDemoTick(uintptr_t actor){
    Lock lock;
    if(!trial.status.pending || actor!=trial.identity.body)return;
    if(!ActorOwned()){End("actor_changed");return;}
    trial.world=Word(base+0x12F0C88);trial.manager=Word(trial.world+0x58);
    trial.camera=Word(trial.manager+0x1F0);
    if(!trial.world || !trial.manager || !trial.camera || !CameraOwned() ||
       Byte(trial.manager+0x221)!=0 || Word(trial.camera+0x20C)!=0 ||
       !Copy(trial.camera+0x240,&trial.orbitBefore,4) || !std::isfinite(trial.orbitBefore) ||
       !Copy(actor+0x70,trial.origin,sizeof(trial.origin))){End("camera_preflight_refused");return;}
    trial.activeBefore=Byte(trial.camera+0x14D);
    Put<float>(trial.camera+0x240,3.0f);
    Put<uint8_t>(trial.camera+0x14D,1);
    Put<uint32_t>(trial.camera+0x20C,static_cast<uint32_t>(actor));
    Put<uint8_t>(trial.manager+0x221,1);
    trial.status.pending=false;trial.status.active=true;trial.status.state="active";
    trial.deadline=GetTickCount64()+60000;
    AIMP_INFO("gamepad demo: ACTIVE id=%u body=%08X camera=%08X; F10 release; 60 seconds",trial.status.id,actor,trial.camera);
}
void GamepadDemoStop(){Lock lock;if(trial.status.active || trial.status.pending)End("released");}
bool GamepadDemoBusy(){Lock lock;return trial.status.active||trial.status.pending;}
void GamepadDemoPoll(){
    Lock lock;IdlePoll();if(!trial.status.active && !trial.status.pending)return;
    const auto now=GetTickCount64();
    if(GetAsyncKeyState(VK_F10)&0x8000){End("F10_released");return;}
    if(now>=trial.deadline){End(trial.status.pending?"scheduler_timeout":"timeout_released");return;}
    if(!ActorOwned()){End("actor_changed");return;}
    if(trial.status.active && (!CameraOwned() || Word(trial.camera+0x20C)!=trial.identity.body || Byte(trial.manager+0x221)!=1)){
        End("camera_changed");return;
    }
    float position[3]={};
    if(Copy(trial.identity.body+0x70,position,sizeof(position))){
        const float x=position[0]-trial.origin[0],z=position[2]-trial.origin[2];
        if(std::isfinite(x)&&std::isfinite(z))trial.status.distance=std::sqrt(x*x+z*z);
    }
    trial.status.remainingMs=static_cast<uint32_t>(trial.deadline-now);
}
GamepadDemoSnapshot GamepadDemoRead(){Lock lock;return trial.status;}
const char* NpcIdleBegin(uintptr_t actor,uint32_t id,uint32_t generation){
    Lock lock;
    if(!installed || Word(base+0xEC2C10+0x34)!=base+0x2DC600)return "idle_hooks_unavailable";
    if(idle.status.active)return "npc_idle_already_active";
    if(trial.status.active || trial.status.pending)return "release_gamepad_first";
    idle={};idle.status.body=actor;idle.status.id=id;idle.status.generation=generation;
    if(!generation || !ReadCloneMovementIdentity(base,actor,id,Read,idle.identity))return "requires_living_unpaired_independent_joe";
    idle.executor=Word(actor+0x34D8);
    if(!idle.executor || !IdleOwned())return "idle_identity_refused";
    idle.deadline=GetTickCount64()+60000;idle.status.remainingMs=60000;
    idle.status.active=true;idle.status.state="armed";
    AIMP_INFO("npc idle: armed id=%u body=%08X generation=%u; 60s, F10 release",id,actor,generation);
    return "armed";
}
void NpcIdleStop(){Lock lock;if(idle.status.active)IdleEnd("released");}
NpcIdleSnapshot NpcIdleRead(){Lock lock;auto s=idle.status;s.available=installed && Word(base+0xEC2C10+0x34)==base+0x2DC600;return s;}
}
