#include "game/player_teleport.h"
#include "game/npc_replica_native.h"
#include "game/player_baseline.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/teleport_guard.h"
#include "game/player_keys_gate.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cmath>
#include <cstring>
namespace aimp { namespace {
uintptr_t base;bool installed;SRWLOCK lock=SRWLOCK_INIT;
using PhaseFn=int(__cdecl*)();PhaseFn original;
using ResetFn=void(__thiscall*)(void*,const float*);ResetFn resetFn;
PlayerTeleportSnapshot state;
constexpr uint64_t TotalBudgetMs=30000,ProofMs=10000;
// point: a fixed, previously proven floor point (twin arrival placement);
// there is no Joe anchor, every player/controller/physics guard still holds.
// proofMs/proofTicks: how long the landing must hold (10 s and 80 samples unless a fixed point asks less).
struct Lease {uintptr_t player=0,joe=0,playerLink=0,joeLink=0,playerPairA=0,playerPairB=0,joePairA=0,joePairB=0,entry=0,wrapper=0,physical=0,aux=0;uint64_t armed=0,called=0,lastSample=0,trailSince=0,proofMs=ProofMs;uint32_t proofTicks=80;bool selfTest=false,trail=false,point=false;float origin[3]{},anchor[3]{};};Lease lease;
bool ProofFits(uint64_t now){return now>=lease.armed&&now-lease.armed<=TotalBudgetMs-lease.proofMs;}
bool Copy(uintptr_t p,void* out,size_t n){__try {memcpy(out,reinterpret_cast<const void*>(p),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Word(uintptr_t p,uintptr_t* out){return Copy(p,out,4);}
uintptr_t Ptr(uintptr_t p){uintptr_t out=0;Word(p,&out);return out;}
bool Point(uintptr_t p,float out[3]){if(!Copy(p,out,12))return false;for(unsigned i=0;i<3;++i)if(!std::isfinite(out[i])||fabsf(out[i])>100000)return false;return true;}
float Distance(const float a[3],const float b[3]){float n=0;for(unsigned i=0;i<3;++i){const float d=a[i]-b[i];n+=d*d;}return sqrtf(n);}
void Fail(const char* why){state.state=PlayerTeleportState::Failed;strcpy_s(state.reason,why);}
// Returns nullptr when every guard holds, else the first failing check.
const char* CharacterGuard(uintptr_t p,uint32_t id,uintptr_t link,bool moved){
    uint16_t hp=0;uint8_t paired=0;
    const auto mode=Ptr(p+0x2CF0);
    if(!p||!id||Ptr(p)!=base+0xEF5D80||Ptr(p+0x50)!=id||Ptr(p+0x7C8)!=link||!link)return moved?"player_identity":"joe_identity";
    if(!Copy(p+0x33C,&hp,2)||!Copy(p+0x297,&paired,1))return moved?"player_unreadable":"joe_unreadable";
    if(!TeleportRoleAllowed(moved,hp,paired,static_cast<uint32_t>(mode))){
        if(!moved)return "joe_dead";
        return !hp?"player_dead":paired?"player_paired":mode==5?"player_mode5":"player_mode9";
    }
    return nullptr;
}
const char* Guard(){
    if(CharacterSpawnGeneration()!=state.generation)return "generation";
    if(player_baseline::Resolve(base,state.playerId,Word,true)!=lease.player)return "native_player_registry";
    if(const char* why=CharacterGuard(lease.player,state.playerId,lease.playerLink,true))return why;
    if(!lease.point)if(const char* why=CharacterGuard(lease.joe,state.joeId,lease.joeLink,false))return why;
    if(!lease.playerPairA||!lease.playerPairB||
       Ptr(lease.player+0x54)!=lease.playerPairA||Ptr(lease.player+0x58)!=lease.playerPairB)return "player_entity_pair";
    if(!lease.point&&(!lease.joePairA||!lease.joePairB||
       Ptr(lease.joe+0x54)!=lease.joePairA||Ptr(lease.joe+0x58)!=lease.joePairB||
       !Ptr(lease.joe+0x64)||Ptr(Ptr(lease.joe+0x64)+4)!=2))return "joe_entity_pair_or_profile";
    unsigned found=0,joes=0;
    for(unsigned i=0;i<18;++i){const auto body=Ptr(base+0x1307A48+i*0xB0);if(body==lease.player)++found;if(lease.joe&&body==lease.joe)++joes;}
    uint8_t enabled=0;
    if(found!=1||joes!=(lease.point?0u:1u))return "controller_table_membership";
    if(Ptr(lease.entry)!=lease.player)return "controller_entry_body";
    if(!Copy(lease.entry+0xA8,&enabled,1)||!enabled)return "controller_entry_disabled";
    if(Ptr(lease.entry+0xC)!=lease.wrapper||Ptr(lease.wrapper+0x10)!=lease.physical)return "controller_physical_wrapper";
    if(Ptr(lease.entry+0x44)!=lease.aux)return "controller_auxiliary_body";
    if(Ptr(lease.physical)!=base+0x1013974)return "physical_vtable";
    // Both mandatory physics objects, plus every optional shape that reset touches.
    for(unsigned i=0;i<14;++i){
        const auto object=i==0?lease.physical:(i==1?lease.aux:Ptr(lease.entry+0x14+(i-2)*4));
        if(!object){if(i<2)return "physics_object_missing";continue;}
        const auto vt=Ptr(object+0xE0);
        if(!Ptr(object+8)||!vt||!Ptr(vt+0x30)||!Ptr(vt+0x40))return "physics_shape_incomplete";
    }
    return nullptr;
}
// Queue-time check: on refusal the reason names the guard ("queue_identity_guard:player_mode5").
bool Validate(){
    const char* why=Guard();
    if(why){char reason[96];_snprintf_s(reason,sizeof(reason),_TRUNCATE,"queue_identity_guard:%s",why);Fail(reason);}
    return why==nullptr;
}
bool CallReset(uintptr_t entry,const float* target){
    __try {resetFn(reinterpret_cast<void*>(entry),target);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void AtPhaseEnd(){
    // A native callback must always run its original phase, but must not reenter
    // our pending command while Reset is inside the outer phase callback.
    if(!TryAcquireSRWLockExclusive(&lock))return;
    if(state.state!=PlayerTeleportState::Queued&&state.state!=PlayerTeleportState::Verifying){ReleaseSRWLockExclusive(&lock);return;}
    if(GetTickCount64()-lease.armed>TotalBudgetMs){Fail("phase_timeout_no_retry");ReleaseSRWLockExclusive(&lock);return;}
    if(const char* why=Guard()){
        char reason[96];_snprintf_s(reason,sizeof(reason),_TRUNCATE,"lifecycle_or_controller_guard:%s",why);
        Fail(reason);ReleaseSRWLockExclusive(&lock);return;
    }
    if(state.state==PlayerTeleportState::Queued){
        if(!ProofFits(GetTickCount64())){Fail("proof_budget_exhausted_before_dispatch");ReleaseSRWLockExclusive(&lock);return;}
        float player[3]{},joe[3]{};
        if(!Point(lease.player+0x70,player)||(!lease.point&&!Point(lease.joe+0x70,joe))){Fail("invalid_root");ReleaseSRWLockExclusive(&lock);return;}
        const auto now=GetTickCount64();
        if(lease.selfTest) memcpy(state.target,player,12);
        else if(lease.point){memcpy(state.target,lease.anchor,12);state.target[1]+=0.25f;}
        else {
            // A vacated point on this exact Joe's observed path, not an arbitrary
            // radial offset that might lie through a wall or off a platform.
            if(!lease.trail){memcpy(lease.anchor,joe,12);lease.trail=true;lease.trailSince=now;}
            const float dx=joe[0]-lease.anchor[0],dz=joe[2]-lease.anchor[2];
            const float separation=sqrtf(dx*dx+dz*dz);
            if(fabsf(joe[1]-lease.anchor[1])>0.15f||separation>4.0f){lease.trail=false;ReleaseSRWLockExclusive(&lock);return;}
            if(separation<1.25f||now-lease.trailSince<500){strcpy_s(state.reason,"waiting_for_joe_to_vacate_observed_path_point");ReleaseSRWLockExclusive(&lock);return;}
            memcpy(state.target,lease.anchor,12);state.target[1]+=0.25f;
        }
        memcpy(lease.origin,player,12);state.calledAtMs=GetTickCount64();
        if(!ProofFits(state.calledAtMs)){state.calledAtMs=0;Fail("proof_budget_exhausted_before_dispatch");ReleaseSRWLockExclusive(&lock);return;}
        state.thread=GetCurrentThreadId();++state.calls;
        alignas(16) float target[4]={state.target[0],state.target[1],state.target[2],0};
        if(!CallReset(lease.entry,target))Fail("native_exception_partial_effect_possible_no_retry");
        else {state.resetReturned=true;state.returnedAtMs=GetTickCount64();lease.called=lease.lastSample=state.returnedAtMs;
            if(!lease.proofMs){state.state=PlayerTeleportState::Verified;strcpy_s(state.reason,"dropped");}
            else if(!ProofFits(state.returnedAtMs))Fail("native_reset_returned_without_proof_budget");
            else {state.state=PlayerTeleportState::Verifying;strcpy_s(state.reason,"native_reset_called_waiting_physics_ticks");}}
    }else{
        const auto now=GetTickCount64();
        if(now-lease.lastSample<100){ReleaseSRWLockExclusive(&lock);return;}
        lease.lastSample=now;state.elapsedMs=static_cast<uint32_t>(now-lease.called);
        float velocity[3]{};
        if(!Point(lease.player+0x70,state.root)||!Point(lease.physical+0x120,state.physical)||!Point(lease.physical+0x1B0,velocity))Fail("unreadable_position_no_retry");
        else if(state.root[1]<state.target[1]-1.25f || velocity[1]<-8.0f){
            // One bounded recovery on the same validated actor and phase. Never
            // replay the failed destination or enter a reset loop.
            alignas(16) float origin[4]={lease.origin[0],lease.origin[1],lease.origin[2],0};
            ++state.recoveryCalls;
            Fail(CallReset(lease.entry,origin)?"landing_fell_native_origin_recovery_called":"landing_fell_recovery_exception");
        }
        else if(Distance(state.root,state.physical)>0.5f)Fail("physics_root_diverged_no_retry");
        else if(Distance(state.root,state.target)>3.0f)Fail("left_landing_area_or_snapped_back");
        else {
            ++state.verificationTicks;
            if(state.elapsedMs>=lease.proofMs&&state.verificationTicks>=lease.proofTicks){state.state=PlayerTeleportState::Verified;
                strcpy_s(state.reason,lease.proofMs>=ProofMs?"position_persisted_ten_seconds_visual_check_separate":"position_persisted_short_proof");}
        }
    }
    ReleaseSRWLockExclusive(&lock);
}
struct Place {uintptr_t body=0;uint32_t id=0,generation=0;float at[4]{};} place;
uintptr_t NpcEntry(uint32_t id,uintptr_t& body){for(unsigned i=0;i<18;++i){const auto e=base+0x1307A48+i*0xB0;const auto b=Ptr(e);uint8_t own=0,on=0;
        if(b&&Ptr(b)==base+0xEF5D80&&Ptr(b+0x50)==id&&(Ptr(b+0x33C)&65535)&&Ptr(Ptr(b+0x64)+4)&&Copy(Ptr(b+0x64)+0x1F,&own,1)&&own&&
           Copy(e+0xA8,&on,1)&&on&&Ptr(Ptr(Ptr(e+0xC)+0x10))==base+0x1013974){body=b;return e;}}
    return 0;}
void PlaceNpc(){if(!TryAcquireSRWLockExclusive(&lock))return;const auto p=place;place={};ReleaseSRWLockExclusive(&lock);if(!p.id)return;
    uintptr_t body=0;const auto entry=p.generation==CharacterSpawnGeneration()?NpcEntry(p.id,body):0;
    alignas(16) float at[4]={p.at[0],p.at[1]+.1f,p.at[2],0};const bool done=entry&&body==p.body&&CallReset(entry,at);
    AIMP_INFO("player teleport: TWIN placed NPC %u at %.2f %.2f %.2f: %d",p.id,at[0],at[1],at[2],done);}
int __cdecl Phase(){const int result=original();AtPhaseEnd();if(const auto keys=player_keys_gate::physics.load(std::memory_order_acquire))keys();if(place.id)PlaceNpc();NpcReplicaNativePhysicsTick();FullPlayerRemotePhysicsTick();return result;}
}
void PlayerTeleportInstall(){
    if(installed)return;base=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const uint8_t phase[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x81,0xEC,0xD4,0,0,0};
    const uint8_t reset[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x44,0x53,0x56};uint8_t bytes[12]{};
    if(!Copy(base+0x4031B0,bytes,sizeof(phase))||memcmp(bytes,phase,sizeof(phase))||
       !Copy(base+0x3ECCA0,bytes,sizeof(reset))||memcmp(bytes,reset,sizeof(reset))){strcpy_s(state.reason,"native_signature_mismatch");return;}
    resetFn=reinterpret_cast<ResetFn>(base+0x3ECCA0);
    installed=HookFunction(reinterpret_cast<void*>(base+0x4031B0),reinterpret_cast<void*>(&Phase),reinterpret_cast<void**>(&original));
    if(installed){state.state=PlayerTeleportState::Ready;strcpy_s(state.reason,"ready_requires_explicit_queue");}
    AIMP_INFO("player teleport: native phase hook=%d; one-shot reset3ECCA0; no automatic replay",installed);
}
bool PlayerTeleportAvailable(){return installed;}
bool PlayerTeleportQueue(uintptr_t player,uint32_t playerId,uintptr_t joe,uint32_t joeId,uint32_t generation,bool selfTest){
    if(!installed||!player||!joe||player==joe||!playerId||!joeId||playerId==joeId||!generation)return false;
    AcquireSRWLockExclusive(&lock);
    if(state.state==PlayerTeleportState::Queued||state.state==PlayerTeleportState::Verifying){ReleaseSRWLockExclusive(&lock);return false;}
    state={};state.playerId=playerId;state.joeId=joeId;state.generation=generation;lease={};
    lease.selfTest=selfTest;lease.player=player;lease.joe=joe;lease.playerLink=Ptr(player+0x7C8);lease.joeLink=Ptr(joe+0x7C8);lease.armed=GetTickCount64();
    state.armedAtMs=lease.armed;
    lease.playerPairA=Ptr(player+0x54);lease.playerPairB=Ptr(player+0x58);lease.joePairA=Ptr(joe+0x54);lease.joePairB=Ptr(joe+0x58);
    for(unsigned i=0;i<18;++i){const auto e=base+0x1307A48+i*0xB0;if(Ptr(e)==player)lease.entry=e;}
    lease.wrapper=Ptr(lease.entry+0xC);lease.physical=Ptr(lease.wrapper+0x10);lease.aux=Ptr(lease.entry+0x44);
    const bool valid=Validate();
    if(valid){state.state=PlayerTeleportState::Queued;strcpy_s(state.reason,"queued_for_native_controller_phase");}
    ReleaseSRWLockExclusive(&lock);return valid;
}
void PlayerTeleportPoll(){
    AcquireSRWLockExclusive(&lock);
    if((state.state==PlayerTeleportState::Queued||state.state==PlayerTeleportState::Verifying)&&GetTickCount64()-lease.armed>TotalBudgetMs)Fail("phase_timeout_no_retry");
    else if(state.state==PlayerTeleportState::Queued&&!ProofFits(GetTickCount64()))Fail("proof_budget_exhausted_before_dispatch");
    ReleaseSRWLockExclusive(&lock);
}
void PlayerTeleportCancel(){
    AcquireSRWLockExclusive(&lock);
    if(state.state==PlayerTeleportState::Queued||state.state==PlayerTeleportState::Verifying)Fail("cancelled_no_further_native_calls");
    ReleaseSRWLockExclusive(&lock);
}
bool PlayerTeleportQueuePoint(uintptr_t player,uint32_t playerId,const float floor[3],uint32_t generation,uint32_t proofMs){
    if(!installed||!player||!playerId||!generation||!floor)return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(floor[i])||fabsf(floor[i])>100000)return false;
    AcquireSRWLockExclusive(&lock);
    if(state.state==PlayerTeleportState::Queued||state.state==PlayerTeleportState::Verifying){ReleaseSRWLockExclusive(&lock);return false;}
    state={};state.playerId=playerId;state.generation=generation;lease={};
    lease.point=true;lease.player=player;lease.playerLink=Ptr(player+0x7C8);lease.armed=GetTickCount64();
    if(proofMs==kPlayerTeleportDrop)lease.proofMs=0;
    else if(proofMs&&proofMs<ProofMs){lease.proofMs=proofMs<250?250:proofMs;lease.proofTicks=uint32_t(lease.proofMs/125);}
    memcpy(lease.anchor,floor,12);state.armedAtMs=lease.armed;
    lease.playerPairA=Ptr(player+0x54);lease.playerPairB=Ptr(player+0x58);
    for(unsigned i=0;i<18;++i){const auto e=base+0x1307A48+i*0xB0;if(Ptr(e)==player)lease.entry=e;}
    lease.wrapper=Ptr(lease.entry+0xC);lease.physical=Ptr(lease.wrapper+0x10);lease.aux=Ptr(lease.entry+0x44);
    const bool valid=Validate();
    if(valid){state.state=PlayerTeleportState::Queued;strcpy_s(state.reason,"queued_fixed_point_for_native_controller_phase");}
    ReleaseSRWLockExclusive(&lock);return valid;
}
bool PlayerTeleportPlaceNpc(uint32_t id,const float floor[3]){if(!installed||!id||!floor)return false;uintptr_t body=0;if(!NpcEntry(id,body))return false;
    AcquireSRWLockExclusive(&lock);place.body=body;place.generation=CharacterSpawnGeneration();memcpy(place.at,floor,12);place.id=id;ReleaseSRWLockExclusive(&lock);return true;}
PlayerTeleportSnapshot PlayerTeleportRead(){AcquireSRWLockShared(&lock);const auto result=state;ReleaseSRWLockShared(&lock);return result;}
}
