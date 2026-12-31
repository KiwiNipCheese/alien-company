#include "game/alien_replica_owner.h"
#include "game/npc_lifecycle_native.h"
#include "game/story_triggers.h"
#include "game/full_player_traversal.h"
#include "game/vent_ambush.h"
#include "game/player_hiding_kill_native.h"
#include "game/alien_traversal_native.h"
#include "game/alien_relocation_native.h"
#include "game/npc_paired_native.h"
#include "game/authored_alien_policy.h"
#include "game/character_spawn.h"
#include "game/gamepad_branch_guard.h"
#include "core/hooks.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>

namespace aimp {namespace {
uintptr_t base=0;bool attempted=false,installed=false,idleHook=false,requestHook=false;
SRWLOCK ownerLock=SRWLOCK_INIT;
struct Pin {
    AlienReplicaOwnerBinding binding;AlienReplicaOwnerSnapshot stats;
    uintptr_t manager=0,pool=0,entity=0,allocation=0,parentRef=0;
    uintptr_t profile=0,executor=0,wrapper=0,link=0,player=0;
    uint32_t playerId=0,playerLink=0;uint64_t serial=0;bool cachePublished=true;
};
Pin owner;AlienReplicaOwnerBinding primed;uint64_t serial=0;uintptr_t ownRequest=0;
bool bootstrapPrimed=false;
struct SourceAdmission {
    Pin pin;uint64_t host=0,ownerSerial=0;uint32_t started=0;
    AlienSourceAdmissionSnapshot phase;
    bool enrolled=false,failed=false;const char* reason="waiting_native_ordinary_phase";
} sourceAdmission;
constexpr uint32_t SourceAdmissionMs=15000;
struct RequestPermit {uint64_t serial=0;uintptr_t request=0;};thread_local RequestPermit requestPermit;
thread_local uint64_t refusedOwnerSerial=0;
struct Permit {uint64_t serial=0,revision=0;bool used=false;};
thread_local Permit permit;
bool Copy(uintptr_t at,void* out,size_t n){
    if(!at)return false;
    __try{memcpy(out,reinterpret_cast<void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t w=0;Read(at,&w);return w;}
struct Execution {
    CRITICAL_SECTION* section=nullptr;
    Execution(){
        if(!base)return;const auto manager=Word(base+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
        EnterCriticalSection(candidate);
        if(Word(base+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}section=candidate;
    }
    ~Execution(){if(section)LeaveCriticalSection(section);}
};
bool SameActor(const NpcPositionActor& a,const NpcPositionActor& b){
    return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&a.entry==b.entry&&a.physical==b.physical&&
        npc_position_native::SamePath(a.path,b.path);
}
bool SameBinding(const AlienReplicaOwnerBinding& a,const AlienReplicaOwnerBinding& b){
    return a.authority==b.authority&&a.self==b.self&&a.epoch==b.epoch&&a.incarnation==b.incarnation&&SameActor(a.actor,b.actor);
}
bool CacheMatches(const Pin& p){
    const auto body=Word(p.entity+0xE4),id=Word(p.entity+0xE8);uint32_t valid=0;
    if(!authored_alien::ResolveBodyCache(body,id,Read,valid))return false;
    return valid?p.binding.actor.body==valid&&p.binding.actor.id==id:!p.cachePublished;
}
bool Exact(const Pin& p){
    const auto& a=p.binding.actor;const auto& path=authored_alien::Candidate();
    if(!a.body||!a.id||a.generation!=CharacterSpawnGeneration()||!p.manager||!p.pool||
       Word(base+0x134EF40)!=p.manager||Word(base+0x134EF3C)!=p.pool||
       Word(a.body)!=base+0xEF5D80||Word(a.body+0x50)!=a.id||
       Word(a.body+0x54)!=path.leaf||Word(a.body+0x58)!=path.parent||
       Word(a.body+0x64)!=p.profile||Word(p.profile+4)!=1||Word(a.body+0x7C8)!=p.link||
       Word(a.body+0x34D8)!=p.executor||Word(p.executor)!=base+0xEEDF24||
       Word(p.executor+12)!=a.body||Word(p.executor+16)!=a.id||Word(a.body+0x2CD0)!=a.body||
       Word(a.entry)!=a.body||Word(a.entry+12)!=p.wrapper||Word(p.wrapper+16)!=a.physical||Word(a.physical)!=base+0x1013974||
       Word(p.allocation+12)!=p.entity||Word(p.entity)!=base+0xDD08D8||Word(p.entity+8)!=p.parentRef||
       Word(p.entity+12)!=path.leaf||!CacheMatches(p)||Word(p.entity+0xD4)!=a.id||
       npc_position_native::NativePlayer(base,Read)!=p.player||a.body==p.player||
       Word(p.player+0x50)!=p.playerId||Word(p.player+0x7C8)!=p.playerLink)return false;
    unsigned bodies=0,ids=0;
    for(unsigned i=0;i<18;++i){const auto body=Word(base+0x1307A48+i*0xB0);bodies+=body==a.body;if(body)ids+=Word(body+0x50)==a.id;}
    return bodies==1&&ids==1;
}
bool Living(const Pin& p){return (Word(p.binding.actor.body+0x33C)&65535)!=0;}
bool Requests(const Pin& p,bool ordinary){
    const auto body=p.binding.actor.body;
    const auto mode=Word(body+0x2CF0);
    if(!Exact(p)||!Living(p)||(Word(body+0x294)>>24)||(mode!=1&&mode!=2))return false;
    // Observation only; never cancel another owner or reinterpret traversal as
    // ordinary locomotion. Native idle must quiesce old requests itself.
    for(unsigned list=0;list<2;++list){const auto manager=body+0x2CD0;
        const auto sentinel=Word(manager+4+list*12),count=Word(manager+8+list*12);auto node=Word(sentinel);
        if(!sentinel||count>64)return false;
        uintptr_t seen[64]{};
        for(unsigned i=0;i<count;++i){if(!node||node==sentinel)return false;for(unsigned j=0;j<i;++j)if(seen[j]==node)return false;seen[i]=node;
            const auto request=Word(node+8);const auto type=Word(request+0x10);
            if(!request||Word(request+0x14)!=manager||(type!=3&&(!ordinary||(type!=4&&type!=9))))return false;node=Word(node);}
        if(node!=sentinel)return false;
    }return true;
}
bool Quiet(const Pin& p){return Requests(p,false);}
bool SourceOrdinary(const Pin& p){
    if(!Requests(p,true))return false;
    // Alien attackers do not reliably set Character+297. Preserve the exact
    // native paired attacker/victim action even before a capture row exists.
    uint32_t action=0,vt=0;
    return Read(p.binding.actor.body+0x36C,&action)&&(!action||(Read(action,&vt)&&
        vt!=base+0xEAE5D0&&vt!=base+0xEAE690&&vt!=base+0xEAE4B8));
}
void ObserveSourcePhase(uintptr_t body){
    AcquireSRWLockShared(&ownerLock);const auto a=sourceAdmission;ReleaseSRWLockShared(&ownerLock);
    if(!a.host||body!=a.pin.binding.actor.body)return;
    auto phase=a.phase;++phase.phaseVisits;phase.phaseMs=GetTickCount();
    phase.phaseIdentity=Exact(a.pin);phase.ordinary=phase.traversalIdle=phase.pairedOwned=phase.hidingOwned=false;
    phase.mode=phase.actionVtableRva=0;phase.requestCount[0]=phase.requestCount[1]=phase.firstRequestType[0]=phase.firstRequestType[1]=0;
    phase.phaseReason="native_source_phase_identity_changed";
    if(phase.phaseIdentity){
        phase.mode=Word(body+0x2CF0);const auto action=Word(body+0x36C),vt=Word(action);
        if(vt>=base)phase.actionVtableRva=uint32_t(vt-base);
        for(unsigned i=0;i<2;++i){const auto manager=body+0x2CD0,sentinel=Word(manager+4+i*12);
            phase.requestCount[i]=Word(manager+8+i*12);
            const auto first=Word(sentinel);if(phase.requestCount[i]&&first&&first!=sentinel)phase.firstRequestType[i]=Word(Word(first+8)+0x10);
        }
        phase.ordinary=SourceOrdinary(a.pin);
        phase.hidingOwned=PlayerHidingKillNativeOwns(a.pin.binding.actor);
        phase.pairedOwned=NpcPairedNativeOwned(a.pin.binding.actor);
        phase.traversalIdle=AlienTraversalNativeSourceIdle(a.pin.binding.actor);
        phase.phaseReason=!Living(a.pin)?"native_source_not_living":
            phase.mode!=1&&phase.mode!=2?"native_source_mode_not_ordinary":
            !phase.ordinary?"native_source_request_or_action_not_ordinary":
            phase.hidingOwned?"native_source_hiding_action_owned":phase.pairedOwned?"native_source_pair_owned":
            !phase.traversalIdle?"native_source_traversal_history_active":"native_source_ordinary_phase";
    }
    AcquireSRWLockExclusive(&ownerLock);
    if(sourceAdmission.host==a.host&&sourceAdmission.started==a.started&&SameActor(sourceAdmission.pin.binding.actor,a.pin.binding.actor)){
        sourceAdmission.phase=phase;
        if(!sourceAdmission.failed&&!sourceAdmission.ownerSerial)sourceAdmission.reason=phase.phaseReason;
    }
    ReleaseSRWLockExclusive(&ownerLock);
}
bool Capture(Pin& out,uintptr_t observedBody=0){
    out={};const auto generation=CharacterSpawnGeneration();if(!generation)return false;
    const auto& expected=authored_alien::Candidate();npc_position_native::LogicalBinding logical;entity_path::Path path;
    if(!npc_position_native::Bind(base,expected.leaf,expected.parent,&expected,1,Read,path,&logical))return false;
    auto body=Word(logical.entity+0xE4),id=Word(logical.entity+0xE8);uint32_t valid=0;
    if(!authored_alien::ResolveBodyCache(body,id,Read,valid))return false;
    if(!valid){
        // The spawn completion callback publishes E4/E8 after initialization.
        // A first scheduler/submit may already have the fully constructed
        // body. Its logical request ID and unique native registry identity
        // provide the provisional proof, without changing initialization.
        if(!observedBody||Word(logical.entity+0xD4)!=Word(observedBody+0x50))return false;
        body=static_cast<uint32_t>(observedBody);id=Word(body+0x50);out.cachePublished=false;
    }
    if(!body||!id||Word(body+0x50)!=id)return false;
    auto& a=out.binding.actor;a.path=path;a.body=body;a.id=id;a.generation=generation;
    for(unsigned i=0;i<18;++i){const auto entry=base+0x1307A48+i*0xB0;if(Word(entry)==body){if(a.entry)return false;a.entry=entry;}}
    if(!a.entry)return false;
    out.manager=Word(base+0x134EF40);out.pool=Word(base+0x134EF3C);out.entity=logical.entity;out.allocation=logical.allocation;out.parentRef=Word(logical.entity+8);
    out.profile=Word(body+0x64);out.executor=Word(body+0x34D8);out.wrapper=Word(a.entry+12);out.link=Word(body+0x7C8);a.physical=Word(out.wrapper+16);
    out.player=npc_position_native::NativePlayer(base,Read);out.playerId=Word(out.player+0x50);out.playerLink=Word(out.player+0x7C8);
    if(!out.profile||!out.executor||!out.wrapper||!out.link||!out.playerId||!out.playerLink||!out.parentRef||!Exact(out))return false;
    const auto hp=Word(body+0x33C);a.health=hp&65535;a.maxHealth=hp>>16;a.paired=(Word(body+0x294)>>24)!=0;
    if(!Copy(body+0x70,a.root,12)||!Copy(a.physical+0x120,a.physics,12)||!npc_position::ValidVector(a.root)||!npc_position::ValidVector(a.physics))return false;
    float yaw=0;if(Copy(body+0x174,&yaw,4)&&std::isfinite(yaw)&&std::fabs(yaw)<100000){a.yaw=std::remainder(yaw,6.283185307f);a.yawValid=true;}
    return Exact(out);
}
void Adopt(uintptr_t body,bool actorPhase=false){
    AlienReplicaOwnerBinding pending;AcquireSRWLockExclusive(&ownerLock);
    if(owner.stats.registered&&!owner.cachePublished&&owner.binding.actor.body==body&&
       Word(owner.entity+0xE4)==body&&Word(owner.entity+0xE8)==owner.binding.actor.id)owner.cachePublished=true;
    const bool needed=!owner.stats.registered&&primed.authority&&primed.actor.generation==CharacterSpawnGeneration();pending=primed;
    const auto admission=sourceAdmission;
    ReleaseSRWLockExclusive(&ownerLock);if(!needed||Word(body+0x54)!=authored_alien::Candidate().leaf||Word(body+0x58)!=authored_alien::Candidate().parent)return;
    // A recording of an already-running world may encounter a real vent,
    // kill or scripted action. Do not acquire the owner from a predicate or
    // submission callback and cut off that action's genuine source producer.
    if(admission.host){
        if(!actorPhase||admission.failed||admission.ownerSerial||body!=admission.pin.binding.actor.body||
           GetTickCount()-admission.started>=SourceAdmissionMs||!Exact(admission.pin)||!SourceOrdinary(admission.pin)||
           PlayerHidingKillNativeOwns(admission.pin.binding.actor)||NpcPairedNativeOwned(admission.pin.binding.actor)||
           !AlienTraversalNativeSourceIdle(admission.pin.binding.actor))return;
    }
    Pin captured;if(!Capture(captured,body)||captured.binding.actor.body!=body||!Living(captured))return;
    pending.actor=captured.binding.actor;captured.binding=pending;
    AcquireSRWLockExclusive(&ownerLock);
    if(!owner.stats.registered&&primed.authority==pending.authority&&primed.self==pending.self&&primed.epoch==pending.epoch&&primed.incarnation==pending.incarnation){
        captured.serial=++serial;captured.stats.registered=true;captured.stats.bootstrap=bootstrapPrimed;captured.stats.state="registered_before_native_decisions";
        captured.stats.id=pending.actor.id;captured.stats.generation=pending.actor.generation;captured.stats.incarnation=pending.incarnation;owner=captured;ownRequest=0;
        if(admission.host){sourceAdmission.ownerSerial=captured.serial;sourceAdmission.reason="quiescing_native_source_requests";}
    }
    ReleaseSRWLockExclusive(&ownerLock);
}
using Predicate=uint32_t(__thiscall*)(void*,uintptr_t,uintptr_t);
Predicate flagOriginal=nullptr,targetOriginal=nullptr,responseOriginal=nullptr,motivationOriginal=nullptr;
using Event=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,double);
Event eventOriginal=nullptr;
enum class Cut {Flag,Target,Response,Motivation,Idle};
bool Deny(Cut cut,uintptr_t node,uintptr_t actor){
    if(!installed||!idleHook)return false;Execution execution;if(!execution.section)return false;
    Adopt(actor);bool denied=false;AcquireSRWLockExclusive(&ownerLock);
    if(owner.stats.registered&&owner.binding.actor.body==actor&&Exact(owner)&&Living(owner)){
        const auto vt=Word(node);
        if(cut==Cut::Flag&&vt==base+0xED15B8&&(Word(node+0x14)==17||Word(node+0x14)==39)){denied=true;++owner.stats.flagsDenied;}
        if(cut==Cut::Target&&vt==base+0xEE6088){denied=true;++owner.stats.targetDenied;}
        if(cut==Cut::Response&&vt==base+0xEE4C70){denied=true;++owner.stats.responseDenied;}
        // Native2C9370 resolves DESPAWN_MOTIVATION to4; the XML suffix is2.
        if(cut==Cut::Motivation&&vt==base+0xECF178&&Word(node+0x14)==4){denied=true;++owner.stats.motivationDenied;}
        if(cut==Cut::Idle&&IsIdleDebugBranch(base,node,actor,actor,true,Read)){denied=true;++owner.stats.idle;}
    }
    ReleaseSRWLockExclusive(&ownerLock);return denied;
}
uint32_t __fastcall Flag(void* node,void*,uintptr_t actor,uintptr_t context){return Deny(Cut::Flag,reinterpret_cast<uintptr_t>(node),actor)?0:flagOriginal(node,actor,context);}
uint32_t __fastcall Target(void* node,void*,uintptr_t actor,uintptr_t context){return Deny(Cut::Target,reinterpret_cast<uintptr_t>(node),actor)?0:targetOriginal(node,actor,context);}
uint32_t __fastcall Response(void* node,void*,uintptr_t actor,uintptr_t context){return Deny(Cut::Response,reinterpret_cast<uintptr_t>(node),actor)?0:responseOriginal(node,actor,context);}
uint32_t __fastcall Motivation(void* node,void*,uintptr_t actor,uintptr_t context){return Deny(Cut::Motivation,reinterpret_cast<uintptr_t>(node),actor)?0:motivationOriginal(node,actor,context);}
void __fastcall Lifecycle(void* manager,void*,const uint32_t* target,const uint32_t* source,uint32_t type,uint32_t a,uint32_t b,double delay){
    if(FullPlayerTraversalDropsEvent(target,type))return;
    type=VentAmbushEvent(target,type);
    // Volume enter/exit from the phantom callbacks (3F1EEF/3F1FFF) and the client's TRG1 replays.
    uint32_t standIn[2]{};
    if(!StoryTriggersAllowEvent(reinterpret_cast<uintptr_t>(manager),target,source,type,a,b,reinterpret_cast<uintptr_t>(_ReturnAddress()),standIn))return;
    if(standIn[0]||standIn[1])source=standIn;
    if(!NpcLifecycleNativeAllowEvent(reinterpret_cast<uintptr_t>(manager),target,source,type))return;
    if(type!=0x100061||!installed){eventOriginal(manager,target,source,type,a,b,delay);return;}
    Execution execution;if(!execution.section){eventOriginal(manager,target,source,type,a,b,delay);return;}
    uint32_t pair[2]{};bool deny=false,allowed=false;uint64_t ownerSerial=0,revision=0;
    AcquireSRWLockExclusive(&ownerLock);
    if(owner.stats.registered&&Exact(owner)&&reinterpret_cast<uintptr_t>(manager)==owner.manager&&
       Copy(reinterpret_cast<uintptr_t>(target),pair,8)&&pair[0]==authored_alien::Candidate().leaf&&pair[1]==authored_alien::Candidate().parent){
        // Block this exact receiver even when another script entity is sender.
        // An authority permit is narrower: native ActionDespawn's self-event.
        allowed=permit.serial==owner.serial&&!permit.used&&permit.revision>owner.stats.lifecycleQueuedRevision&&
            Copy(reinterpret_cast<uintptr_t>(source),pair,8)&&pair[0]==authored_alien::Candidate().leaf&&pair[1]==authored_alien::Candidate().parent;
        deny=Living(owner)&&!allowed;if(deny)++owner.stats.lifecycleDenied;
        else if(allowed){permit.used=true;ownerSerial=owner.serial;revision=permit.revision;}
    }
    ReleaseSRWLockExclusive(&ownerLock);if(deny)return;
    eventOriginal(manager,target,source,type,a,b,delay);
    if(allowed){AcquireSRWLockExclusive(&ownerLock);if(owner.serial==ownerSerial)owner.stats.lifecycleQueuedRevision=revision;ReleaseSRWLockExclusive(&ownerLock);}
}
}
void AlienReplicaOwnerInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto match=[](uintptr_t rva,const char* bytes,size_t n){uint8_t actual[16]{};return Copy(base+rva,actual,n)&&!memcmp(actual,bytes,n);};
    if(Word(base+0xED15B8+0x3E0)!=base+0x2C3F20||Word(base+0xEE6088+0x3E0)!=base+0x2EFAF0||
       Word(base+0xEE4C70+0x3E0)!=base+0x2F5600||Word(base+0xECF178+0x3E0)!=base+0x2D3630||
       !match(0x2C3F20,"\x8B\x41\x14\x8B\x4C\x24\x04",7)||!match(0x2EFAF0,"\x8B\x44\x24\x04\x8B\x80\xE8\x31\x00\x00",10)||
       !match(0x2F5600,"\x55\x8B\xEC\x83\xE4\xF0",6)||!match(0x2D3630,"\x8B\x44\x24\x04\x8B\x80\xEC\x31\x00\x00",10)||
       !match(0x530640,"\x55\x8B\xEC\x6A\xFF",5))return;
    installed=HookFunction(reinterpret_cast<void*>(base+0x2C3F20),reinterpret_cast<void*>(&Flag),reinterpret_cast<void**>(&flagOriginal))&&
        HookFunction(reinterpret_cast<void*>(base+0x2EFAF0),reinterpret_cast<void*>(&Target),reinterpret_cast<void**>(&targetOriginal))&&
        HookFunction(reinterpret_cast<void*>(base+0x2F5600),reinterpret_cast<void*>(&Response),reinterpret_cast<void**>(&responseOriginal))&&
        HookFunction(reinterpret_cast<void*>(base+0x2D3630),reinterpret_cast<void*>(&Motivation),reinterpret_cast<void**>(&motivationOriginal))&&
        HookFunction(reinterpret_cast<void*>(base+0x530640),reinterpret_cast<void*>(&Lifecycle),reinterpret_cast<void**>(&eventOriginal));
    NpcLifecycleNativeSetEventHook(installed);StoryTriggersSetEventHook(installed);
}
void AlienReplicaOwnerSetIdleHook(bool available){AcquireSRWLockExclusive(&ownerLock);idleHook=available;ReleaseSRWLockExclusive(&ownerLock);}
void AlienReplicaOwnerSetRequestHook(bool available){AcquireSRWLockExclusive(&ownerLock);requestHook=available;ReleaseSRWLockExclusive(&ownerLock);}
bool AlienReplicaOwnerIdleOverride(uintptr_t node,uintptr_t actor){return Deny(Cut::Idle,node,actor);}
bool AlienReplicaOwnerCapture(NpcPositionActor& out){
    out={};if(!NpcPositionScopeMatches())return false;if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    Execution execution;if(!execution.section)return false;Pin captured;if(!Capture(captured))return false;out=captured.binding.actor;return true;
}
bool AlienReplicaOwnerCaptureBody(uintptr_t body,NpcPositionActor& out){
    out={};if(!body||!NpcPositionScopeMatches()||!installed)return false;
    Execution execution;if(!execution.section)return false;Pin captured;
    if(!Capture(captured,body)||captured.binding.actor.body!=body)return false;
    out=captured.binding.actor;return true;
}
bool AlienReplicaOwnerRegister(const AlienReplicaOwnerBinding& binding){
    if(!installed||!idleHook||!requestHook||!binding.authority||!binding.self||binding.authority==binding.self||!binding.epoch.Valid()||!binding.incarnation||
       binding.epoch.clientGeneration!=binding.actor.generation||!NpcPositionScopeMatches())return false;
    Execution execution;if(!execution.section)return false;Pin captured;
    if(!Capture(captured)||!SameActor(captured.binding.actor,binding.actor)||!Living(captured))return false;
    AcquireSRWLockExclusive(&ownerLock);
    if(owner.stats.registered){const bool same=SameBinding(owner.binding,binding)&&Exact(owner)&&!owner.stats.failed;ReleaseSRWLockExclusive(&ownerLock);return same;}
    captured.binding=binding;captured.serial=++serial;captured.stats.registered=true;captured.stats.state="registered_native_lifecycle";
    captured.stats.id=binding.actor.id;captured.stats.generation=binding.actor.generation;captured.stats.incarnation=binding.incarnation;
    owner=captured;ReleaseSRWLockExclusive(&ownerLock);return true;
}
void AlienReplicaOwnerClear(){Execution execution;AcquireSRWLockExclusive(&ownerLock);owner={};primed={};ownRequest=0;bootstrapPrimed=false;sourceAdmission={};ReleaseSRWLockExclusive(&ownerLock);}
AlienReplicaOwnerSnapshot AlienReplicaOwnerRead(){
    AlienReplicaOwnerSnapshot out;AcquireSRWLockShared(&ownerLock);out=owner.stats;out.available=installed&&idleHook&&requestHook;
    out.bootstrap=bootstrapPrimed;out.identityValid=out.registered&&!out.failed&&Exact(owner);out.requestsQuiet=out.identityValid&&out.idle&&Quiet(owner);
    out.state=out.failed?"native_request_refusal_failed":!out.available?"unavailable":!out.registered?"unregistered":!out.identityValid?"actor_lifetime_changed":out.requestsQuiet?"native_requests_quiet":"quiescing_native_requests";
    ReleaseSRWLockShared(&ownerLock);return out;
}
bool AlienReplicaOwnerPrime(uint64_t authority,uint64_t self,const npc_position::Epoch& epoch,uint32_t generation,uint32_t incarnation){
    if(!installed||!idleHook||!requestHook||!authority||!self||authority==self||!epoch.Valid()||generation!=epoch.clientGeneration||generation!=CharacterSpawnGeneration())return false;
    Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&ownerLock);
    bool valid=!bootstrapPrimed&&(!owner.stats.registered||(owner.binding.authority==authority&&owner.binding.self==self&&owner.binding.epoch==epoch&&
        (owner.binding.incarnation==incarnation||!owner.binding.incarnation)&&Exact(owner)&&!owner.stats.failed));
    if(valid){primed={};primed.authority=authority;primed.self=self;primed.epoch=epoch;primed.incarnation=incarnation;primed.actor.generation=generation;
        if(owner.stats.registered&&!owner.binding.incarnation){owner.binding.incarnation=incarnation;owner.stats.incarnation=incarnation;}}
    ReleaseSRWLockExclusive(&ownerLock);return valid;
}
bool AlienReplicaOwnerBootstrapPrime(uint64_t host,uint32_t generation){
    const auto current=CharacterSpawnGeneration();
    if(!installed||!idleHook||!requestHook||!host||!generation||(generation!=current&&(current==UINT32_MAX||generation!=current+1)))return false;
    Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&ownerLock);
    const bool duplicate=bootstrapPrimed&&primed.authority==host&&primed.self==host&&primed.actor.generation==generation&&!owner.stats.failed;
    const bool fresh=!bootstrapPrimed&&!primed.authority&&!owner.stats.registered;
    if(fresh){bootstrapPrimed=true;primed={};primed.authority=primed.self=host;primed.actor.generation=generation;}
    ReleaseSRWLockExclusive(&ownerLock);return fresh||duplicate;
}
bool AlienReplicaOwnerBootstrapBind(uint64_t host,const npc_position::Epoch& epoch,uint32_t generation){
    if(!epoch.Valid()||generation!=epoch.hostGeneration||generation!=CharacterSpawnGeneration())return false;
    Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&ownerLock);
    const bool valid=bootstrapPrimed&&primed.authority==host&&primed.self==host&&primed.actor.generation==generation&&
        (!primed.epoch.Valid()||primed.epoch==epoch)&&!owner.stats.failed&&(!owner.stats.registered||(owner.stats.bootstrap&&Exact(owner)));
    if(valid){primed.epoch=epoch;if(owner.stats.registered)owner.binding.epoch=epoch;}
    ReleaseSRWLockExclusive(&ownerLock);return valid;
}
bool AlienReplicaOwnerBootstrapRelease(uint64_t host,const npc_position::Epoch& epoch,uint32_t generation){
    Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&ownerLock);
    const bool valid=bootstrapPrimed&&primed.authority==host&&primed.self==host&&primed.actor.generation==generation&&primed.epoch==epoch&&
        generation==CharacterSpawnGeneration()&&!owner.stats.failed&&!ownRequest&&
        (!sourceAdmission.host||(sourceAdmission.host==host&&sourceAdmission.enrolled&&sourceAdmission.ownerSerial==owner.serial))&&
        (!owner.stats.registered||(owner.stats.bootstrap&&Exact(owner)&&Quiet(owner)));
    if(valid){owner={};primed={};bootstrapPrimed=false;sourceAdmission={};}
    ReleaseSRWLockExclusive(&ownerLock);return valid;
}
bool AlienReplicaOwnerBootstrapCancel(uint64_t host,uint32_t generation){
    Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&ownerLock);
    const bool reservation=!sourceAdmission.host||(sourceAdmission.host==host&&
        sourceAdmission.pin.binding.actor.generation==generation&&
        (!owner.stats.registered||(sourceAdmission.ownerSerial&&owner.serial==sourceAdmission.ownerSerial&&
          SameActor(owner.binding.actor,sourceAdmission.pin.binding.actor))));
    const bool valid=bootstrapPrimed&&primed.authority==host&&primed.self==host&&primed.actor.generation==generation&&
        !ownRequest&&reservation&&(!owner.stats.registered||(owner.stats.bootstrap&&owner.binding.authority==host&&
        owner.binding.self==host&&owner.binding.actor.generation==generation&&owner.binding.epoch==primed.epoch));
    // The lifecycle phase may already have released this provisional owner
    // after generation loss. Empty bookkeeping has no replacement to revoke.
    const bool empty=!bootstrapPrimed&&!primed.authority&&!owner.stats.registered&&!sourceAdmission.host&&!ownRequest;
    if(valid){owner={};primed={};ownRequest=0;bootstrapPrimed=false;sourceAdmission={};}
    ReleaseSRWLockExclusive(&ownerLock);return valid||empty;
}
bool AlienReplicaOwnerSourceBegin(uint64_t host,const NpcPositionActor& actor){
    if(!installed||!idleHook||!requestHook||!host||!NpcPositionScopeMatches())return false;
    Execution execution;if(!execution.section)return false;Pin captured;
    if(!Capture(captured)||!SameActor(captured.binding.actor,actor)||!Living(captured))return false;
    AcquireSRWLockExclusive(&ownerLock);
    const bool duplicate=sourceAdmission.host==host&&SameActor(sourceAdmission.pin.binding.actor,actor)&&!sourceAdmission.failed;
    const bool fresh=!sourceAdmission.host&&!primed.authority&&!owner.stats.registered;
    if(fresh){sourceAdmission={};sourceAdmission.host=host;sourceAdmission.pin=captured;sourceAdmission.started=GetTickCount();}
    ReleaseSRWLockExclusive(&ownerLock);return fresh||duplicate;
}
AlienSourceAdmissionSnapshot AlienReplicaOwnerSourceRead(uint64_t host,const NpcPositionActor& actor){
    AlienSourceAdmissionSnapshot out;Execution execution;AcquireSRWLockExclusive(&ownerLock);
    if(sourceAdmission.host!=host||!SameActor(sourceAdmission.pin.binding.actor,actor)){
        out.failed=true;out.reason="alien_source_reservation_changed";
    }else{
        auto& a=sourceAdmission;out=a.phase;out.pending=true;out.startedMs=a.started;out.generation=actor.generation;out.id=actor.id;out.body=uint32_t(actor.body);
        if(!execution.section||!Exact(a.pin)){a.failed=true;a.reason="alien_source_lifetime_changed";}
        else if(GetTickCount()-a.started>=SourceAdmissionMs){a.failed=true;a.reason="alien_source_admission_timeout";}
        else if(owner.stats.failed){a.failed=true;a.reason="alien_source_native_refusal_failed";}
        else if(a.ownerSerial&&(!owner.stats.registered||owner.serial!=a.ownerSerial||!SameActor(owner.binding.actor,actor))){
            a.failed=true;a.reason="alien_source_owner_changed";
        }
        out.held=a.ownerSerial&&owner.serial==a.ownerSerial&&owner.stats.registered;
        out.ready=!a.failed&&out.held&&owner.stats.idle&&Quiet(owner);
        out.failed=a.failed;out.reason=out.ready?"native_source_quiet":a.reason;
    }
    ReleaseSRWLockExclusive(&ownerLock);return out;
}
bool AlienReplicaOwnerSourceEnroll(uint64_t host,const NpcPositionActor& actor){
    Execution execution;if(!execution.section||!AlienReplicaOwnerSourceRead(host,actor).ready)return false;
    // No native callbacks while ownerLock is held. CATHODE retains the exact
    // quiet body across both journal enrollments and the final owner recheck.
    if(!AlienTraversalNativeEnrollSource(actor)||!AlienRelocationNativeEnrollSource(actor)||!NpcPairedNativeEnrollSourceAlien(actor))return false;
    AcquireSRWLockExclusive(&ownerLock);
    const bool valid=sourceAdmission.host==host&&!sourceAdmission.failed&&sourceAdmission.ownerSerial==owner.serial&&
        SameActor(sourceAdmission.pin.binding.actor,actor)&&Exact(owner)&&Quiet(owner);
    if(valid)sourceAdmission.enrolled=true;
    ReleaseSRWLockExclusive(&ownerLock);return valid;
}
void AlienReplicaOwnerSourceAbort(uint64_t host){
    Execution execution;AcquireSRWLockExclusive(&ownerLock);
    if(sourceAdmission.host==host){
        // Bookkeeping revocation only. Never cancel a native request or act
        // through the replacement of the originally reserved actor.
        const bool owns=!owner.stats.registered||(sourceAdmission.ownerSerial&&owner.serial==sourceAdmission.ownerSerial&&SameActor(owner.binding.actor,sourceAdmission.pin.binding.actor));
        if(owns&&owner.stats.registered){
            owner={};ownRequest=0;
        }
        if(owns&&bootstrapPrimed&&primed.authority==host&&primed.self==host&&
           primed.actor.generation==sourceAdmission.pin.binding.actor.generation){primed={};bootstrapPrimed=false;}
        sourceAdmission={};
    }
    ReleaseSRWLockExclusive(&ownerLock);
}
void AlienReplicaOwnerActorPhase(uintptr_t body){if(!installed||!body)return;Execution execution;if(execution.section){ObserveSourcePhase(body);Adopt(body,true);}}
bool AlienReplicaOwnerMatches(const AlienReplicaOwnerBinding& binding){
    if(!installed)return false;Execution execution;if(!execution.section)return false;Adopt(binding.actor.body);
    AcquireSRWLockShared(&ownerLock);const bool valid=owner.stats.registered&&!owner.stats.failed&&SameBinding(owner.binding,binding)&&Exact(owner);ReleaseSRWLockShared(&ownerLock);return valid;
}
bool AlienReplicaOwnerIdentity(const AlienReplicaOwnerBinding& binding,bool allowFailed){
    AcquireSRWLockShared(&ownerLock);const bool valid=owner.stats.registered&&(allowFailed||!owner.stats.failed)&&SameBinding(owner.binding,binding)&&Exact(owner);
    ReleaseSRWLockShared(&ownerLock);return valid;
}
bool AlienReplicaOwnerOwned(const NpcPositionActor& actor){
    if(!installed)return false;
    AcquireSRWLockShared(&ownerLock);const bool valid=owner.stats.registered&&!owner.stats.failed&&SameActor(owner.binding.actor,actor)&&Exact(owner);ReleaseSRWLockShared(&ownerLock);return valid;
}
bool AlienReplicaOwnerOwns(uintptr_t body){
    // Called from health gates, including native construction. Never adopt or
    // invoke native work here; the scheduler/decision/submit entry owns that.
    if(!installed||!body)return false;
    AcquireSRWLockShared(&ownerLock);const bool registered=owner.stats.registered;
    const bool valid=registered&&owner.binding.actor.body==body&&Exact(owner);
    const auto pending=primed;const bool recordingReservation=sourceAdmission.host!=0;
    ReleaseSRWLockShared(&ownerLock);if(registered)return valid;
    if(recordingReservation)return false;
    // Read-only priming proof closes the interval before the first scheduler
    // callback. It does not register an owner or call any native function from
    // the health hook. Uninitialized construction (including HP0) is untouched.
    if(!pending.authority||pending.actor.generation!=CharacterSpawnGeneration())return false;
    Pin captured;return Capture(captured,body)&&captured.binding.actor.body==body&&Living(captured);
}
bool AlienReplicaOwnerRequestAllowed(uintptr_t request){
    if(!installed)return true;const auto manager=Word(request+0x14),body=Word(manager);
    if(!body||manager!=body+0x2CD0)return true;
    Execution execution;if(!execution.section)return true;Adopt(body);
    const bool hidingControl=PlayerHidingKillNativeControlAllowed(request);
    AcquireSRWLockExclusive(&ownerLock);
    bool allowed=true;
    if(owner.stats.registered&&owner.binding.actor.body==body&&Exact(owner)&&Living(owner)){
        const auto type=Word(request+0x10);
        // Native idle/stop retains its engine constructor and notifications.
        // Host health commits HP0 before constructing type10; that already
        // dead body bypasses this living-only gate and keeps native cleanup.
        // A local positive-HP death request is not an authoritative outcome.
        allowed=type==3;
        if(type==5&&hidingControl&&!owner.stats.failed)allowed=true;
        const auto selector=Word(request+0x1C);uint8_t activityFlags[3]{};
        // Authored286010 uses this same type5 constructor for animation18.
        // It receives only the exact scoped replica permit, never a blanket
        // exception for local authored actions or another request instance.
        const bool backstage=type==5&&Word(request)==base+0xEB198C&&(selector==18||selector==75||selector==76)&&
            Copy(request+0x20,activityFlags,3)&&!activityFlags[0]&&activityFlags[1]==(selector==76?1:0)&&activityFlags[2]==1;
        if(backstage&&!owner.stats.failed&&requestPermit.serial==owner.serial&&requestPermit.request==request){allowed=true;ownRequest=request;}

        // Authored vent traversal uses the proven type1 path constructor;
        // only its exact native request receives the same scoped permit.
        if((type==1||type==4||type==9)&&!owner.stats.failed&&requestPermit.serial==owner.serial&&requestPermit.request==request){allowed=true;ownRequest=request;}
        if(!allowed)refusedOwnerSerial=owner.serial;
    }
    ReleaseSRWLockExclusive(&ownerLock);return allowed;
}
void AlienReplicaOwnerForgetRequest(uintptr_t body,uintptr_t request){AcquireSRWLockExclusive(&ownerLock);if(owner.binding.actor.body==body&&ownRequest==request)ownRequest=0;ReleaseSRWLockExclusive(&ownerLock);}
void AlienReplicaOwnerRequestRefusalFailed(uintptr_t){
    // The native failure callback may already have destroyed its request
    // before raising. Retain the exact refused owner serial instead of reading
    // through that possibly released request or faulting a replacement owner.
    AcquireSRWLockExclusive(&ownerLock);
    if(owner.stats.registered&&owner.serial==refusedOwnerSerial){owner.stats.failed=true;owner.stats.state="native_request_refusal_failed";}
    ReleaseSRWLockExclusive(&ownerLock);
}
AlienReplicaRequestPermit::AlienReplicaRequestPermit(const AlienReplicaOwnerBinding& binding,uintptr_t request){
    if(!request||!AlienReplicaOwnerMatches(binding)||Word(request+0x14)!=binding.actor.body+0x2CD0)return;
    AcquireSRWLockShared(&ownerLock);if(owner.stats.registered&&!owner.stats.failed&&SameBinding(owner.binding,binding)&&Exact(owner)){
        previousRequest_=requestPermit.request;previousSerial_=requestPermit.serial;requestPermit={owner.serial,request};active_=true;
    }ReleaseSRWLockShared(&ownerLock);
}
AlienReplicaRequestPermit::~AlienReplicaRequestPermit(){if(active_)requestPermit={previousSerial_,previousRequest_};}
AlienReplicaLifecyclePermit::AlienReplicaLifecyclePermit(const AlienReplicaOwnerBinding& binding,uint64_t revision){
    if(!base||!revision)return;const auto manager=Word(base+0x134EF40);if(!manager)return;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    AcquireSRWLockShared(&ownerLock);
    const bool valid=Word(base+0x134EF40)==manager&&owner.stats.registered&&SameBinding(owner.binding,binding)&&Exact(owner)&&revision>owner.stats.lifecycleQueuedRevision;
    if(valid){previousSerial_=permit.serial;previousRevision_=permit.revision;previousUsed_=permit.used;permit={owner.serial,revision,false};section_=section;active_=true;}
    ReleaseSRWLockShared(&ownerLock);if(!valid)LeaveCriticalSection(section);
}
AlienReplicaLifecyclePermit::~AlienReplicaLifecyclePermit(){
    if(active_){permit={previousSerial_,previousRevision_,previousUsed_};LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(section_));}
}
}
