#include "game/npc_lifecycle_native.h"
#include "net/session_timeouts.h"
#include "game/npc_replica_ai.h"
#include "game/npc_replica_native.h"
#include "game/npc_pose_native.h"
#include "game/npc_paired_native.h"
#include "game/native_health_sync.h"
#include "game/full_player_retirement.h"
#include "game/character_spawn.h"
#include "game/authored_alien_policy.h"
#include "game/second_alien.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>
#include <limits>
#include <atomic>
using namespace aimp::session_timeouts;

namespace aimp { namespace {
uintptr_t image=0;
bool attempted=false,installed=false,eventHook=false,flagsHook=false,sourceEnabled=false;
// 5389F0 derives entity+4 from its strong handle; ECX is not an argument.
// Both generic authored dispatch51D9F0 and Character pin92710 call this RET8
// operation. Observing only the Character override misses the generic graph.
using Despawn=bool(__stdcall*)(void*,void*);
using DespawnPin=bool(__thiscall*)(void*,void*,void*);
Despawn originalDespawn=nullptr;
DespawnPin originalPin=nullptr;
uint64_t nextSerial=0,nextRevision=0;
std::atomic<unsigned> liveReplicaRows{0};
std::atomic<bool> referencesQuarantined{false};
std::atomic<unsigned> referenceScopes{0};
struct Pin {
    NpcPositionActor actor;
    uint32_t entity=0,allocation=0,parentRef=0,leaf=0,parent=0,profile=0,link=0;
    uint32_t manager=0,pool=0,world=0;
};
struct Row {
    Pin pin;uint64_t serial=0;
    bool source=false,reset=false,closed=false,retired=false,dispatching=false;uint32_t resetAt=0;
    uint32_t nativeHandle=0,nativeMessage=0;
    bool despawnActive=false,releaseActive=false,bodyActive=false;
    NpcLifecycleSourceReceipt host;
    NpcLifecycleNativeSnapshot receiver;
};
Row sources[18],replicas[18];
const char* enrollRefusal="none";
thread_local uint64_t pinPermit=0,despawnScope=0;
// Host-driven creation on a client: the authority streams a script pair this
// process has no actor for. The client's own CATHODE Character entity of that
// pair receives the ordinary authored spawn flag (shared 5389C0, the operation
// the script's spawn_npc input reaches; authored_alien.cpp uses it for the M07
// Xenomorph). The client's character manager then builds the NPC from its own
// entity parameters through RequestCreate, the same pair and template as the
// host's, and its mission script sees finished_spawning. Nothing is copied
// from the host but the pair. Guarded by the native on_spawn predicate.
struct SpawnRow {
    uint64_t authority=0;uint32_t leaf=0,parent=0,generation=0;
    uint32_t requestedAt=0,nextAt=0,calledAt=0,attempts=0,calls=0,cycles=0;
    uint32_t entity=0,allocation=0,flags=0,lifecycle=0,request=0,result=0,body=0,kind=0;
    bool used=false,called=false,observed=false,failed=false;
    const char* state="queued";
};
SpawnRow spawns[18];
// Client: a body whose life is over by the host's word and that this machine still has (its removal failed, or it died and the host's
// script pair already lives again). It stands in the way of the pair's next life: one CATHODE Character entity has one body.
struct Leftover {Pin pin;uint32_t at=0;unsigned tries=0;bool used=false;};
Leftover leftovers[18];
constexpr uint32_t kLeftoverWaitMs=500,kLeftoverRetryMs=5000;constexpr unsigned kLeftoverTries=4;
// The host has removed it already: how long a living replica may still finish what it is in, and how long its borrowers may.
constexpr uint32_t kOwnerWaitMs=3000,kDrainMs=10000;
constexpr uint32_t kReceiptKeepMs=10000;
// A pair whose spawn failed is asked for again after this while: the level may not have been ready for it.
constexpr uint32_t kSpawnAgainMs=10000;
// cycles: the same pair created again in one load after its body went away
// while the authority still streamed it (bounded: a local script that keeps
// despawning it wins after kSpawnCycles).
constexpr uint32_t kSpawnObserveMs=20000,kSpawnRetryMs=2000,kSpawnAttempts=3,kSpawnCycles=3;
bool Copy(uintptr_t at,void* out,size_t size){
    if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t out=0;Read(at,&out);return out;}
struct Execution {
    CRITICAL_SECTION* section=nullptr;
    Execution(){if(!image)return;const auto manager=Word(image+0x134EF40);if(!manager)return;
        auto* lock=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(lock);
        if(Word(image+0x134EF40)!=manager){LeaveCriticalSection(lock);return;}section=lock;}
    ~Execution(){if(section)LeaveCriticalSection(section);}
};
bool SameActor(const NpcPositionActor& a,const NpcPositionActor& b){
    return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&a.entry==b.entry&&a.physical==b.physical&&
        npc_position_native::SamePath(a.path,b.path);
}
bool World(const Pin& p){return p.actor.generation==CharacterSpawnGeneration()&&p.manager&&p.pool&&p.world&&
    Word(image+0x134EF40)==p.manager&&Word(image+0x134EF3C)==p.pool&&Word(image+0x12F0C88)==p.world;}
bool Logical(const Pin& p){
    if(!World(p)||Word(p.allocation+12)!=p.entity||Word(p.entity)!=image+0xDD08D8||
       Word(p.entity+0x14)!=image+0xDD0540||Word(p.entity+8)!=p.parentRef||Word(p.entity+12)!=p.leaf)return false;
    entity_path::Path path;npc_position_native::LogicalBinding binding;
    return npc_position_native::BindPair(image,p.leaf,p.parent,Read,path,&binding)&&binding.entity==p.entity&&
        binding.allocation==p.allocation&&npc_position_native::SamePath(path,p.actor.path);
}
bool Current(const Pin& p){
    NpcPositionActor current;
    return Logical(p)&&npc_position_native::CaptureGeneric(image,p.actor.entry,p.actor.generation,Read,current)&&SameActor(current,p.actor)&&
        Word(p.actor.body+0x64)==p.profile&&Word(p.actor.body+0x7C8)==p.link;
}
bool Capture(const NpcPositionActor& a,Pin& p){
    p={};p.actor=a;p.manager=Word(image+0x134EF40);p.pool=Word(image+0x134EF3C);p.world=Word(image+0x12F0C88);
    p.leaf=Word(a.body+0x54);p.parent=Word(a.body+0x58);p.profile=Word(a.body+0x64);p.link=Word(a.body+0x7C8);
    entity_path::Path path;npc_position_native::LogicalBinding binding;
    if(!npc_position_native::BindPair(image,p.leaf,p.parent,Read,path,&binding))return false;
    p.entity=binding.entity;p.allocation=binding.allocation;p.parentRef=Word(p.entity+8);
    return p.profile&&p.parentRef&&Current(p)&&Word(p.entity+0xD4)==a.id;
}
Row* BySerial(uint64_t serial){if(!serial)return nullptr;for(auto& r:sources)if(r.serial==serial)return &r;
    for(auto& r:replicas)if(r.serial==serial)return &r;return nullptr;}
Row* ByPath(Row* rows,const entity_path::Path& path){for(unsigned i=0;i<18;++i)
    if(rows[i].serial&&npc_position_native::SamePath(rows[i].pin.actor.path,path))return rows+i;return nullptr;}
// A replica's row that still speaks for a live body. A proven removal ends that: the same script pair may live again, and nothing of the
// old row may refuse its spawn flag, its despawn or its enrolment. (Until 0.10.15 a cleanly removed replica did all three for good.)
bool Open(const Row& r){return r.serial&&!r.closed&&!r.retired;}
void Fail(Row& r,const char* why){
    if(!(r.source?r.host.failed:r.receiver.failed))AIMP_ERR("NPC lifecycle: %s source=%u gen=%u id=%u body=%08X observed=%u pending=%u despawn=%u release=%u destructor=%u queued=%u",
        why,unsigned(r.source),r.pin.actor.generation,r.pin.actor.id,unsigned(r.pin.actor.body),unsigned(r.host.observed),
        unsigned(r.source?r.host.pending:r.receiver.pending),unsigned(r.source?r.host.despawnReturned:r.receiver.despawnReturned),
        unsigned(r.source?r.host.releaseReturned:r.receiver.releaseReturned),unsigned(r.source?r.host.bodyReturned:r.receiver.bodyReturned),
        unsigned(r.source?r.host.exerciseQueued:r.receiver.nativeQueued));
    if(r.source){if(!r.host.failed){r.host.failed=true;r.host.reason=why;}}
    else if(!r.receiver.failed){r.receiver.failed=true;r.receiver.reason=why;}
}
bool Failed(const Row& r){return r.source?r.host.failed:r.receiver.failed;}
bool Pending(const Row& r){return r.source?r.host.pending:r.receiver.pending;}
bool Returned(const Row& r){return r.source?r.host.despawnReturned:r.receiver.despawnReturned;}
bool Released(const Row& r){return r.source?r.host.releaseReturned:r.receiver.releaseReturned;}
bool Destroyed(const Row& r){return r.source?r.host.bodyReturned:r.receiver.bodyReturned;}
void ForgetSpawn(uint32_t leaf,uint32_t parent){for(auto& s:spawns)if(s.used&&s.leaf==leaf&&s.parent==parent)s={};}
bool KeepLeftover(const Pin& pin){
    Leftover* free=nullptr;
    for(auto& l:leftovers){if(l.used&&l.pin.actor.body==pin.actor.body&&l.pin.actor.id==pin.actor.id)return true;if(!l.used&&!free)free=&l;}
    if(!free)return false;
    *free={};free->pin=pin;free->at=GetTickCount()+kLeftoverWaitMs;free->used=true;return true;
}
// The saved body is never dereferenced here. Registry slots are live native
// storage; a recycled address or id is refused rather than adopted.
int Absent(const Pin& p){
    if(!Logical(p))return -1;
    for(unsigned i=0;i<18;++i){uint32_t body=0,id=0;
        if(!Read(image+0x1307A48+i*0xB0,&body))return -1;
        if(!body)continue;
        if(!Read(body+0x50,&id))return body==p.actor.body?0:-1;
        // Its memory can be another character's already (asked only after the destructor has returned): that one is not it.
        if(body==p.actor.body){if(!id||id==p.actor.id)return 0;continue;}
        if(id==p.actor.id)return -1;
    }
    uint32_t request=1,state=0,flags=0;
    if(!Read(p.entity+0xD4,&request)||!Read(p.entity+0xF0,&state)||!Read(p.entity+4,&flags))return -1;
    return request==0&&state==5&&!(flags&2)?1:0;
}
void Poll(Row& r){
    if(r.source&&r.host.exerciseRequested&&!r.host.observed&&uint32_t(GetTickCount()-r.host.exerciseAt)>5000)
        Fail(r,"native_source_exercise_dispatch_timeout");
    if(!r.serial||r.retired||!Pending(r))return;
    const auto began=r.source?r.host.beganMs:r.receiver.startedAt;
    if(uint32_t(GetTickCount()-began)>kNativeApplicationMs)Fail(r,"native_authored_despawn_timeout");
    if((r.source?r.host.exerciseRequested:true)&&!(r.source?r.host.pinReturned&&r.host.referencesReleased:r.receiver.pinReturned&&r.receiver.referencesReleased))return;
    if(!Returned(r)||!Released(r)||!Destroyed(r)||
       r.despawnActive||r.releaseActive||r.bodyActive||r.dispatching)return;
    const auto absent=Absent(r.pin);if(absent<0){Fail(r,"native_despawn_absence_identity_changed");return;}
    if(!absent)return;
    r.retired=true;
    if(r.source){r.host.completed=!r.host.failed;r.host.pending=false;r.host.sourceMs=GetTickCount();
        if(!r.host.failed)r.host.reason="native_authored_despawn_completed";}
    else{r.receiver.absent=true;r.receiver.pending=false;
        if(!r.receiver.failed){r.receiver.appliedRevision=r.receiver.requestedRevision;r.receiver.reason="native_authored_despawn_applied";}
        ForgetSpawn(r.pin.leaf,r.pin.parent);   // the host ended this life itself: the next one is no repeat (kSpawnCycles)
        NpcReplicaGateForgetRetired(r.pin.actor);}
}
bool Quiet(const Row& r){
    return NpcPairedNativeRetireReady(r.pin.actor)&&NpcReplicaNativeLifecycleQuiescent(r.pin.actor);
}
bool Drain(Row& r){
    // These legacy removal APIs are keyed by path. Call them only while the
    // immutable old native lifetime still exists; an already dispatched body
    // was drained before dispatch, and its saved pointer is never reread.
    if(r.retired||r.receiver.nativeQueued||r.dispatching)return true;
    if(!Current(r.pin)){Fail(r,"native_despawn_cleanup_identity_changed");return false;}
    // Query authority closes before native motion. The mover retains its AI
    // gate after request retirement until this component observes absence.
    NpcPoseRemove(r.pin.actor.path);NativeHealthSyncRemove(r.pin.actor.path);
    NpcPairedNativeRemove(r.pin.actor.path);NpcReplicaNativeRemoveForLifecycle(r.pin.actor.path);
    return true;
}
bool Target(const Row& r,uintptr_t handle){
    return Word(handle)==r.pin.allocation&&Logical(r.pin);
}
bool ReplicaDespawnAllowed(Row& r){
    return !r.receiver.failed&&!r.receiver.despawnReturned&&r.receiver.pending&&
        (r.receiver.nativeQueued||(r.dispatching&&pinPermit==r.serial))&&Current(r.pin)&&Quiet(r);
}
bool __fastcall GuardDespawnPin(void* self,void*,void* handle,void* trigger){
    Execution execution;
    if(execution.section)for(auto& r:replicas)if(Open(r)&&reinterpret_cast<uintptr_t>(self)==r.pin.entity+0x14&&
        Target(r,reinterpret_cast<uintptr_t>(handle))&&!ReplicaDespawnAllowed(r)){
        ++r.receiver.localDenied;return false;
    }
    // Keep the override's preliminary AI cancellation behind the same owner
    // guard; its nested shared operation is the single original-return receipt.
    return originalPin(self,handle,trigger);
}
bool __stdcall ObserveDespawn(void* handle,void* trigger){
    Execution execution;if(!execution.section)return originalDespawn(handle,trigger);
    Row* row=nullptr;
    for(auto& r:replicas)if(Open(r)&&Target(r,reinterpret_cast<uintptr_t>(handle))){
        if(!ReplicaDespawnAllowed(r)){
            ++r.receiver.localDenied;return false;
        }row=&r;break;
    }
    if(!row&&sourceEnabled)for(auto& r:sources)if(r.serial&&Target(r,reinterpret_cast<uintptr_t>(handle))){
        // Scripts despawn the same character twice (M04's civilians, at the two-man switch and again at the end of its scene): the
        // second one finds nobody and changes nothing. It ended the session.
        if(r.host.completed||r.host.failed||r.host.pending||!Current(r.pin)||nextRevision==UINT64_MAX)break;
        r.host.observed=true;r.host.pending=true;r.host.revision=++nextRevision;r.host.beganMs=GetTickCount();
        r.host.reason="native_authored_despawn_entered";row=&r;break;
    }
    const auto serial=row?row->serial:0;
    if(row){if(row->despawnActive){Fail(*row,"native_despawn_reentered");return false;}row->despawnActive=true;}
    const auto previous=despawnScope;despawnScope=serial;
    const bool result=originalDespawn(handle,trigger);despawnScope=previous;
    if(auto* retained=BySerial(serial)){
        retained->despawnActive=false;
        if(!result||!Logical(retained->pin)||(Word(retained->pin.entity+4)&2))Fail(*retained,"native_despawn_original_return_refused");
        else if(retained->source)retained->host.despawnReturned=true;
        else{retained->receiver.despawnReturned=true;retained->receiver.returnedAt=GetTickCount();}
        Poll(*retained);
    }
    return result;
}
// "Owned" (npc_replica_ai.cpp GateQuiet) is said of living bodies only, so a corpse never was: every replica that had been killed failed
// its removal here (native_despawn_owner_changed), was given up, and the host waited for ever for the receipt before it streamed the
// pair's next life. Nothing drives a corpse. A living one has a moment to finish; then the host's word counts.
bool Releasable(const Row& r){
    return NpcReplicaGateOwned(r.pin.actor.body,r.pin.actor.id,r.pin.actor.generation)||!(Word(r.pin.actor.body+0x33C)&0xffff)||
        uint32_t(GetTickCount()-r.receiver.startedAt)>=kOwnerWaitMs;
}
bool AssignCall(NpcLifecycleAssign fn,uint32_t* out,const uint32_t* value){
    __try{fn(out,value);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool CallbackCall(NpcLifecycleCallback fn,void* manager,uint32_t* message,const uint32_t* handle){
    __try{fn(manager,message,handle,0x4000000,0,nullptr);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool PinCall(Row& r,bool& result){
    __try{result=GuardDespawnPin(reinterpret_cast<void*>(r.pin.entity+0x14),nullptr,&r.nativeHandle,&r.nativeMessage);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
void DispatchPin(Row& r,void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback){
    // Reuse the same673C0/526FF0/AA130 reference/factory contract as authored
    // spawn and doors. Invoke the complete Character interface+264 operation:
    //92710 owns preliminary AI cancellation and5389F0 owns the shared flag
    // transition. A queued AI event is not proof this script pin was invoked.
    if(referencesQuarantined.load()||r.nativeHandle||r.nativeMessage||r.dispatching||!Current(r.pin)){
        Fail(r,"native_despawn_pin_context_changed");return;
    }
    r.dispatching=true;++referenceScopes;
    bool ready=AssignCall(entityAssign,&r.nativeHandle,&r.pin.allocation)&&r.nativeHandle==r.pin.allocation;
    if(ready&&World(r.pin))ready=CallbackCall(callback,manager,&r.nativeMessage,&r.nativeHandle)&&r.nativeMessage;
    else ready=false;
    ready=ready&&!r.reset&&!Failed(r)&&Current(r.pin)&&
        (r.source?sourceEnabled&&NpcPairedNativeSourceQuiet(r.pin.actor):Quiet(r)&&Releasable(r));
    if(ready){
        if(r.source)r.host.pinCalled=true;else{r.receiver.pinCalled=true;++r.receiver.queueCalls;}
        const auto previous=pinPermit;pinPermit=r.serial;bool result=false;
        const bool returned=PinCall(r,result);pinPermit=previous;
        if(!returned||!result||!Returned(r)||!Logical(r.pin))Fail(r,"native_despawn_pin_return_refused");
        else if(r.source)r.host.pinReturned=true;else r.receiver.pinReturned=true;
    }else Fail(r,"native_despawn_callback_or_owner_refused");
    // Shared despawn may already have retired the body. Only the original
    // manager/pool and logical reference lifetime authorize these releases.
    uint32_t empty=0;bool released=World(r.pin);
    if(released&&r.nativeMessage)released=AssignCall(triggerAssign,&r.nativeMessage,&empty)&&!r.nativeMessage;
    if(released&&World(r.pin)&&r.nativeHandle)released=AssignCall(entityAssign,&r.nativeHandle,&empty)&&!r.nativeHandle;
    released=released&&World(r.pin)&&!r.nativeMessage&&!r.nativeHandle;
    if(!released){referencesQuarantined=true;Fail(r,"native_despawn_reference_release_failed");}
    else{--referenceScopes;if(r.source)r.host.referencesReleased=true;else r.receiver.referencesReleased=true;}
    r.dispatching=false;
    if(!Failed(r)){
        // Retain legacy dispatch fields for recording/readback compatibility.
        // pinReturned/referencesReleased specify the actual completed route.
        if(r.source){r.host.exerciseQueued=true;r.host.exerciseQueuedAt=GetTickCount();}
        else{r.receiver.nativeQueued=true;r.receiver.queuedAt=GetTickCount();r.receiver.reason="native_authored_pin_dispatched";}
    }
    Poll(r);
}
bool SpawnFlagCall(uint32_t entity,unsigned& handle,unsigned& message,uint32_t& result){
    using SpawnFn=unsigned(__thiscall*)(void*,void*,void*);
    __try{result=reinterpret_cast<SpawnFn>(image+0x5389C0)(reinterpret_cast<void*>(entity+4),&handle,&message)&255;return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// The bits an entity has from its suspended script, each with the engine's setters (thunks like 5389C0: they take the handle and the trigger).
struct Inherited {uint32_t bit,set,clear;};
constexpr Inherited kInheritedBits[]={{0x80000,0x538E40,0x538E70},{0x100000,0x538BA0,0x538BD0},{0x200000,0x538D80,0x538DB0},{0x400000,0x538CC0,0x538CF0}};
// A suspended script gets no ticks, and the ticks are what takes its Character from "spawn asked for" to a body: update E41F0 (interface slot +200)
// runs the state at entity+F0: 0 sends the create request, 1..3 wait for the body, 4 is its life. So whoever wakes one ticks it too, once a frame, as
// long as it is awake (twin alien_everywhere: woken, spawn flag taken, and nothing came).
struct Awake {uint32_t leaf=0,parent=0,bits=0,generation=0,entity=0,allocation=0,ticks=0,state=99;};Awake awake[6];
bool FlagCall(uint32_t rva,uint32_t entity,unsigned& handle,unsigned& message){
    using Fn=unsigned(__thiscall*)(void*,void*,void*);
    __try{reinterpret_cast<Fn>(image+rva)(reinterpret_cast<void*>(entity+4),&handle,&message);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool TickCall(uint32_t entity,unsigned& handle,unsigned& message){
    using Fn=bool(__thiscall*)(void*,void*,void*);
    __try{reinterpret_cast<Fn>(image+0xE41F0)(reinterpret_cast<void*>(entity+0x14),&handle,&message);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void TickAwake(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback){
    for(auto& a:awake){
        if(!a.leaf||!a.bits||a.generation!=CharacterSpawnGeneration())continue;
        // The very entity that was woken, and still ours to tick: its script has not taken it back.
        if(Word(a.allocation+12)!=a.entity||Word(a.entity)!=image+0xDD08D8||Word(a.entity+0x14)!=image+0xDD0540)continue;
        const auto state=Word(a.entity+0xF0);if(state>4)continue;
        unsigned handle=0,message=0,empty=0;
        if(!AssignCall(entityAssign,&handle,&a.allocation)||handle!=a.allocation)continue;
        if(CallbackCall(callback,manager,&message,&handle)&&message){
            const bool ok=TickCall(a.entity,handle,message);++a.ticks;
            if(!ok){AIMP_ERR("NPC lifecycle: pair=%08X:%08X: its tick faulted in state %u; it is not ticked any more",a.leaf,a.parent,state);a.bits=0;}
            else if(const auto now=Word(a.entity+0xF0);now!=a.state){a.state=now;
                AIMP_INFO("NPC lifecycle: pair=%08X:%08X woken: state %u after %u ticks",a.leaf,a.parent,now,a.ticks);}
            AssignCall(triggerAssign,&message,&empty);}
        AssignCall(entityAssign,&handle,&empty);
    }
}
bool InheritedSignatures(){
    for(const auto& b:kInheritedBits)for(const bool set:{true,false}){
        const uint8_t head[]={0x55,0x8B,0xEC,0x8B,0x4D,0x08,0x8B,0x01};uint8_t got[0x26]{};
        if(!Copy(image+(set?b.set:b.clear),got,sizeof(got))||std::memcmp(got,head,sizeof(head))||got[0x16]!=0x6A||got[0x17]!=(set?1:0)||got[0x18]!=0x68||
           std::memcmp(got+0x19,&b.bit,4))return false;}
    return true;
}
void WakeCharacter(uint32_t leaf,uint32_t parent,uint32_t entity,uint32_t allocation,uint32_t flags,unsigned& handle,unsigned& message){
    if(!(flags&0x80000)||!InheritedSignatures())return;
    Awake* row=nullptr;for(auto& a:awake)if(a.leaf==leaf&&a.parent==parent&&a.generation==CharacterSpawnGeneration())return;else if(!row&&(!a.leaf||a.generation!=CharacterSpawnGeneration()))row=&a;
    if(!row)return;
    uint32_t bits=0;for(const auto& b:kInheritedBits)if(flags&b.bit&&FlagCall(b.clear,entity,handle,message))bits|=b.bit;
    *row={};row->leaf=leaf;row->parent=parent;row->bits=bits;row->generation=CharacterSpawnGeneration();row->entity=entity;row->allocation=allocation;
    AIMP_INFO("NPC lifecycle: pair=%08X:%08X belongs to a suspended script; woken for its spawn (flags %08X -> %08X)",leaf,parent,flags,Word(entity+4));
}
bool SpawnSignatures(){
    // Complete native spawn-flag command (RVA 5389C0, RET8; the native
    // dispatcher 51DD99 supplies ECX=entity+4, handle&, trigger&) and the
    // Character interface on_spawn/update slots it leads to (905C0, E41F0).
    const unsigned char code[]={0x55,0x8B,0xEC,0x8B,0x4D,0x08,0x8B,0x01,0x85,0xC0,0x74,0x05,
        0x8B,0x40,0x0C,0xEB,0x02,0x33,0xC0,0x8B,0x55,0x0C,0x6A,0x01,0x6A,0x02,0x52,0x51,
        0x8D,0x48,0x04,0xE8,0x8C,0xEC,0xFF,0xFF,0xB0,0x01,0x5D,0xC2,0x08,0x00};
    unsigned char actual[sizeof(code)]{};
    return Copy(image+0x5389C0,actual,sizeof(actual))&&!std::memcmp(actual,code,sizeof(code))&&
        Word(image+0xDD0540+0x2CC)==image+0x905C0&&Word(image+0xDD0540+0x200)==image+0xE41F0;
}
// The registry body of a script pair, any species, or 0.
uint32_t PairBody(uint32_t leaf,uint32_t parent,uint32_t* kind=nullptr){
    for(unsigned i=0;i<18;++i){const auto body=Word(image+0x1307A48+i*0xB0);
        if(body&&Word(body)==image+0xEF5D80&&Word(body+0x54)==leaf&&Word(body+0x58)==parent){
            if(kind){const auto profile=Word(body+0x64);*kind=profile?Word(profile+4):0;}return body;}}
    return 0;
}
bool LeftoverPinCall(const Pin& pin,unsigned& handle,unsigned& message,bool& result){
    __try{result=originalPin(reinterpret_cast<void*>(pin.entity+0x14),&handle,&message);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// The authored despawn of a leftover body, through the same entity pin a script uses. No row speaks for it, so there is no receipt.
void LeftoverPhase(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback){
    const auto now=GetTickCount();
    for(auto& l:leftovers){if(!l.used)continue;
        // The very same character, not only its address: a row of an earlier one there must not keep this one alive.
        bool taken=false;for(const auto& r:replicas)taken=taken||(Open(r)&&r.pin.actor.body==l.pin.actor.body&&r.pin.actor.id==l.pin.actor.id);
        if(taken||!Current(l.pin)){l={};continue;}
        if(int32_t(now-l.at)<0)continue;
        // The channel keeps presentation and grab rows for every body it captures, this one too, and makes them anew 20 times a second: they are
        // closed here, in the very phase that removes it. For a while no living Joe was ever removed.
        const auto& path=l.pin.actor.path;NpcPoseRemove(path);NativeHealthSyncRemove(path);NpcPairedNativeRemove(path);NpcReplicaNativeRemoveForLifecycle(path);
        if(!NpcPairedNativeRetireReady(l.pin.actor)||!NpcReplicaNativeLifecycleQuiescent(l.pin.actor))continue;
        if(l.tries++>=kLeftoverTries){
            AIMP_WARN("NPC lifecycle: the old body of actor %u (pair %08X:%08X) does not go; its next life cannot be shown here",l.pin.actor.id,l.pin.leaf,l.pin.parent);
            l={};continue;}
        l.at=now+kLeftoverRetryMs;
        unsigned handle=0,message=0,empty=0;bool result=false;
        if(!AssignCall(entityAssign,&handle,&l.pin.allocation)||handle!=l.pin.allocation)continue;
        if(CallbackCall(callback,manager,&message,&handle)&&message){
            const auto pin=l.pin;const bool returned=LeftoverPinCall(pin,handle,message,result);
            AIMP_INFO("NPC lifecycle: the old body of actor %u (pair %08X:%08X) is removed for the pair's next life: returned=%u result=%u",
                pin.actor.id,pin.leaf,pin.parent,unsigned(returned),unsigned(result));
            ForgetSpawn(pin.leaf,pin.parent);AssignCall(triggerAssign,&message,&empty);
        }
        AssignCall(entityAssign,&handle,&empty);
    }
}
SpawnRow* SpawnByPair(uint32_t leaf,uint32_t parent){for(auto& s:spawns)if(s.used&&s.leaf==leaf&&s.parent==parent)return &s;return nullptr;}
void SpawnPhase(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback){
    const auto now=GetTickCount();
    for(auto& s:spawns){if(!s.used||s.failed||s.observed)continue;
        if(s.generation!=CharacterSpawnGeneration()){s={};continue;}
        uint32_t kind=0;const auto body=PairBody(s.leaf,s.parent,&kind);
        if(body){s.body=body;s.kind=kind;s.observed=true;s.state=s.calls?"native_body_created":"native_body_present";
            AIMP_INFO("NPC lifecycle: host-driven spawn pair=%08X:%08X %s body=%08X kind=%u calls=%u after %u ms",
                s.leaf,s.parent,s.state,body,kind,s.calls,now-s.requestedAt);continue;}
        if(s.called){
            if(now-s.calledAt<=kSpawnObserveMs)continue;
            s.called=false;s.nextAt=now+kSpawnRetryMs;s.state="native_spawn_not_observed";
            if(s.attempts>=kSpawnAttempts){s.failed=true;s.state="native_spawn_not_observed_giving_up";}
            continue;
        }
        if(int32_t(now-s.nextAt)<0)continue;
        if(!SpawnSignatures()){s.failed=true;s.state="native_spawn_signature_changed";continue;}
        entity_path::Path path;npc_position_native::LogicalBinding binding;
        if(!npc_position_native::BindPair(image,s.leaf,s.parent,Read,path,&binding)){
            s.nextAt=now+kSpawnRetryMs;s.state="pair_not_resolved";continue;}
        s.entity=binding.entity;s.allocation=binding.allocation;
        uint32_t cached=0,tag=0,validated=0,required=0,forbidden=0;
        if(Word(s.entity)!=image+0xDD08D8||Word(s.entity+0x14)!=image+0xDD0540||
           !Read(s.entity+4,&s.flags)||!Read(s.entity+0xF0,&s.lifecycle)||!Read(s.entity+0xD4,&s.request)||
           !Read(s.entity+0xE4,&cached)||!Read(s.entity+0xE8,&tag)||!authored_alien::ResolveBodyCache(cached,tag,Read,validated)||
           !Read(image+0x134F7C4,&required)||!Read(image+0x134F7C8,&forbidden)){s.nextAt=now+kSpawnRetryMs;s.state="native_entity_unreadable";continue;}
        if(const char* refusal=authored_alien::Refusal(s.flags,s.lifecycle,s.request,validated,required,forbidden)){
            // A request already in flight is this pair being created: observe it.
            s.state=refusal;s.nextAt=now+(s.request?250:kSpawnRetryMs);continue;}
        unsigned handle=0,message=0,empty=0;
        if(!AssignCall(entityAssign,&handle,&s.allocation)||handle!=s.allocation){s.failed=true;s.state="native_handle_failed";continue;}
        if(CallbackCall(callback,manager,&message,&handle)&&message){
            WakeCharacter(s.leaf,s.parent,s.entity,s.allocation,s.flags,handle,message);
            ++s.calls;++s.attempts;s.called=true;s.calledAt=now;s.state="native_spawn_flag_requested";
            if(!SpawnFlagCall(s.entity,handle,message,s.result)){s.failed=true;s.state="native_spawn_fault";}
            AIMP_INFO("NPC lifecycle: host-driven spawn pair=%08X:%08X entity=%08X flags=%08X lifecycle=%u result=%u attempt=%u",
                s.leaf,s.parent,s.entity,s.flags,s.lifecycle,s.result,s.attempts);
            AssignCall(triggerAssign,&message,&empty);
        }else s.state="native_callback_allocation_failed";
        AssignCall(entityAssign,&handle,&empty);
    }
}
} // namespace
void NpcLifecycleNativeSetEventHook(bool value){eventHook=value;}
void NpcLifecycleNativeSetFlagsHook(bool value){flagsHook=value;}
bool NpcLifecycleNativeAvailable(){return installed&&eventHook&&flagsHook&&!referencesQuarantined.load();}
void NpcLifecycleNativeInstall(){
    if(attempted)return;attempted=true;image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t expected[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68};uint8_t actual[sizeof(expected)]{};
    const uint8_t shared[]={0x55,0x8B,0xEC,0x8B,0x4D,0x08};uint8_t sharedActual[sizeof(shared)]{};
    if(!Copy(image+0x92710,actual,sizeof(actual))||std::memcmp(actual,expected,sizeof(actual))||
       !Copy(image+0x5389F0,sharedActual,sizeof(sharedActual))||std::memcmp(sharedActual,shared,sizeof(shared))||
       (Word(image+0x538A0F)&255)!=0xE8||uint32_t(0x538A14+Word(image+0x538A10))!=0x537670||
       (Word(image+0x538A17)&0xFFFFFF)!=0x0008C2||
       Word(image+0xDD0540+0x264)!=image+0x92710||Word(image+0xDD0540+0x280)!=image+0x91E90||
       Word(image+0xDD0540+0x2D0)!=image+0xBE020||!FullPlayerRetirementInstall(image))return;
    installed=HookFunction(reinterpret_cast<void*>(image+0x92710),reinterpret_cast<void*>(GuardDespawnPin),reinterpret_cast<void**>(&originalPin))&&
        HookFunction(reinterpret_cast<void*>(image+0x5389F0),reinterpret_cast<void*>(ObserveDespawn),reinterpret_cast<void**>(&originalDespawn));
}
void NpcLifecycleNativeObserveRoster(const NpcPositionActor* actors,unsigned count,bool enabled){
    Execution execution;if(!execution.section||count>18||(!actors&&count))return;
    sourceEnabled=enabled&&NpcLifecycleNativeAvailable()&&NpcPositionScopeMatches();if(!sourceEnabled)return;
    for(auto& r:sources)if(r.serial&&r.pin.actor.generation!=CharacterSpawnGeneration()){
        if(r.nativeHandle||r.nativeMessage||r.dispatching){referencesQuarantined=true;Fail(r,"native_source_references_crossed_world");return;}
        r={};
    }
    for(unsigned i=0;i<count;++i){
        auto* row=ByPath(sources,actors[i].path);
        if(row){
            // Present may have captured this exact actor before its native
            // retirement completed. Preserve that immutable tombstone only
            // while current registry/logical absence still proves it; never
            // reread the saved body or adopt a reappearing lifetime.
            if(SameActor(row->pin.actor,actors[i])){if(!row->host.failed)continue;}
            else if(!row->retired&&!row->host.failed){Fail(*row,"native_source_lifetime_replaced");continue;}
            // The same script pair respawned after its recorded end: a new lifetime with a row of its own.
            if(row->dispatching||row->nativeHandle||row->nativeMessage)continue;
            *row={};
        }
        Pin p;if(!Capture(actors[i],p))continue;
        if(nextSerial==UINT64_MAX)return;
        Row* free=nullptr;for(auto& r:sources)if(!r.serial){free=&r;break;}
        // The channel keeps its own copy of a completed receipt: the oldest one makes room for the 19th character of a level.
        if(!free)for(auto& r:sources)if(r.retired&&r.host.completed&&!r.dispatching&&!r.nativeHandle&&!r.nativeMessage&&
            uint32_t(GetTickCount()-r.host.sourceMs)>=kReceiptKeepMs&&(!free||r.serial<free->serial))free=&r;
        if(free){auto& r=*free;r={};r.pin=p;r.serial=++nextSerial;r.source=true;r.host.actor=actors[i];
            r.host.reason="observing_authored_lifetime";}
    }
    for(auto& r:sources)Poll(r);
}
bool NpcLifecycleNativeSourceRead(const NpcPositionActor& actor,NpcLifecycleSourceReceipt& out){
    out={};Execution execution;if(!execution.section)return false;
    auto* r=ByPath(sources,actor.path);if(!r||!SameActor(r->pin.actor,actor))return false;
    // A completed removal was proven when it completed; what its script pair does afterwards says nothing about it any more.
    if(!r->host.completed&&!r->host.observed&&!r->host.failed&&!Current(r->pin))Fail(*r,"native_source_enrollment_identity_changed");
    Poll(*r);out=r->host;return true;
}
void NpcLifecycleNativeResetSource(){Execution execution;if(!execution.section)return;sourceEnabled=false;for(auto& r:sources){
    if(r.dispatching||r.nativeHandle||r.nativeMessage){r.reset=true;Fail(r,"native_source_revoked_during_pin");}else r={};}}
bool NpcLifecycleNativeSettleSource(const NpcPositionActor& actor){
    Execution execution;if(!execution.section||actor.generation!=CharacterSpawnGeneration())return false;
    bool alive=false;for(unsigned i=0;i<18&&!alive;++i){uint32_t body=0,id=0;
        alive=Read(image+0x1307A48+i*0xB0,&body)&&body&&body==actor.body&&Read(body+0x50,&id)&&id==actor.id;}
    auto* r=ByPath(sources,actor.path);
    if(r&&(r->dispatching||r->nativeHandle||r->nativeMessage||r->despawnActive||r->releaseActive||r->bodyActive))return false;
    if(alive){if(r&&r->host.failed)*r={};return false;}
    if(r&&r->host.completed&&!r->host.failed&&SameActor(r->pin.actor,actor))return true;
    if(!r)for(auto& free:sources)if(!free.serial){r=&free;break;}
    if(!r||nextSerial==UINT64_MAX||nextRevision==UINT64_MAX)return false;
    const auto revision=r->serial&&SameActor(r->pin.actor,actor)&&r->host.revision?r->host.revision:++nextRevision;
    const char* was=r->serial&&r->host.reason?r->host.reason:"not_watched";
    *r={};r->pin.actor=actor;r->serial=++nextSerial;r->source=r->retired=true;auto& h=r->host;h.actor=actor;h.revision=revision;
    h.observed=h.completed=h.despawnReturned=h.releaseReturned=h.bodyReturned=true;h.beganMs=h.sourceMs=GetTickCount();h.reason="native_lifetime_gone";
    AIMP_WARN("NPC lifecycle: actor %u is gone (%s); the others go on",actor.id,was);
    return true;
}
bool NpcLifecycleNativeTwinFail(){
    Execution execution;if(!execution.section)return false;
    for(auto& r:replicas)if(r.serial&&!r.closed&&!r.receiver.failed){Fail(r,"twin_injected_failure");return true;}
    if(sourceEnabled)for(auto& r:sources)if(r.serial&&!r.retired&&!r.host.failed){Fail(r,"twin_injected_failure");return true;}
    return false;
}
bool NpcLifecycleNativeForgetReplica(const entity_path::Path& path){
    Execution execution;if(!execution.section)return false;auto* r=ByPath(replicas,path);
    if(!r||r->closed)return true;
    if(r->dispatching||r->nativeHandle||r->nativeMessage||r->despawnActive||r->releaseActive||r->bodyActive)return false;
    AIMP_WARN("NPC lifecycle: the replica of actor %u is given up (%s); the others go on",r->pin.actor.id,r->receiver.reason?r->receiver.reason:"");
    NpcPoseRemove(path);NativeHealthSyncRemove(path);NpcPairedNativeRemove(path);NpcReplicaNativeRemoveForLifecycle(path);
    // Given up is this body, never its pair: the host had ended this life, so what is left of it here goes too.
    if(r->receiver.requestedRevision&&!r->retired&&Current(r->pin))KeepLeftover(r->pin);
    NpcReplicaGateForgetRetired(r->pin.actor);r->closed=true;r->receiver.enrolled=false;--liveReplicaRows;return true;
}
bool NpcLifecycleNativeRemoveLeftover(const NpcPositionActor& actor){
    if(!installed)return false;Execution execution;if(!execution.section||sourceEnabled)return false;
    if(const auto* r=ByPath(replicas,actor.path);r&&Open(*r))return false;
    for(const auto& l:leftovers)if(l.used&&l.pin.actor.body==actor.body&&l.pin.actor.id==actor.id)return true;
    Pin p;return Capture(actor,p)&&KeepLeftover(p);
}
bool NpcLifecycleNativeHolds(const entity_path::Path& path,uint32_t incarnation){
    Execution execution;if(!execution.section)return true;   // nothing can be said now
    for(const auto& r:replicas)if(Open(r)&&npc_position_native::SamePath(r.pin.actor.path,path)&&r.receiver.incarnation==incarnation)return true;
    return false;
}
bool NpcLifecycleNativeExerciseSource(const entity_path::Path& path){
    if(!NpcLifecycleNativeAvailable()||!NpcPositionScopeMatches())return false;
    Execution execution;if(!execution.section||!sourceEnabled||liveReplicaRows.load())return false;
    auto* r=ByPath(sources,path);
    if(!r||r->host.exerciseRequested||r->host.observed||r->host.failed||r->host.pending||!Current(r->pin)||
       !NpcPairedNativeSourceQuiet(r->pin.actor)||(Word(r->pin.actor.body+0x33C)&65535)==0)return false;
    r->host.exerciseRequested=true;r->host.exerciseAt=GetTickCount();r->host.reason="authored_source_exercise_queued_for_native_phase";
    return true;
}
const char* NpcLifecycleNativeEnrollRefusal(){return enrollRefusal;}
bool NpcLifecycleNativeDropStale(const NpcPositionActor& actor){
    for(unsigned n=0;n<18;++n){
        entity_path::Path path;bool found=false;
        {Execution execution;if(!execution.section)return false;
            for(const auto& r:replicas)if(Open(r)&&(npc_position_native::SamePath(r.pin.actor.path,actor.path)||r.pin.actor.body==actor.body)){path=r.pin.actor.path;found=true;break;}}
        if(!found)return true;
        if(!NpcLifecycleNativeForgetReplica(path))return false;
    }
    return true;
}
bool NpcLifecycleNativeEnroll(uint64_t authority,uint64_t self,const npc_position::Epoch& epoch,
        const NpcPositionActor& actor,uint32_t incarnation){
    enrollRefusal="the channel is not ready";
    if(!NpcLifecycleNativeAvailable()||!authority||!self||authority==self||!epoch.Valid()||!incarnation||
       epoch.clientGeneration!=actor.generation||!NpcPositionScopeMatches())return false;
    Execution execution;if(!execution.section)return false;
    if(auto* r=ByPath(replicas,actor.path);r&&Open(*r)){
        const bool same=!r->reset&&!r->receiver.failed&&SameActor(r->pin.actor,actor)&&
            r->receiver.authority==authority&&r->receiver.self==self&&r->receiver.epoch==epoch&&r->receiver.incarnation==incarnation;
        enrollRefusal=same?"none":r->reset?"its record is being reset":r->receiver.failed?r->receiver.reason:"its record is another life's";return same;}
    Row* destination=ByPath(replicas,actor.path);
    // A retired lifetime is never re-enrolled. The same script pair respawned
    // by its mission script is a new native lifetime (body/id) and may enroll.
    enrollRefusal="its body here is being removed";
    if(destination&&destination->retired&&destination->pin.actor.generation==actor.generation&&SameActor(destination->pin.actor,actor))return false;
    if(!destination)for(auto& r:replicas)if(!r.serial||r.closed){destination=&r;break;}
    // Every row used in a long level: the one whose replica was removed longest ago makes room. Until 0.10.20 a proven removal kept its row for
    // the rest of the level, and the 19th character of it could never be taken over.
    if(!destination)for(auto& r:replicas)if(r.retired&&!r.dispatching&&!r.nativeHandle&&!r.nativeMessage&&!r.reset&&
        (!destination||r.serial<destination->serial))destination=&r;
    enrollRefusal="no free row";
    if(!destination||nextSerial==UINT64_MAX)return false;
    enrollRefusal="its script entity names another body";
    Pin p;if(!Capture(actor,p))return false;
    enrollRefusal="its body here is busy";
    if(!NpcReplicaGateAcquire(actor))return false;
    enrollRefusal="none";
    if(destination->serial&&!destination->closed)--liveReplicaRows;   // the ended life's row makes way for the new one
    {auto& r=*destination;r={};r.pin=p;r.serial=++nextSerial;r.receiver.actor=actor;
        r.receiver.authority=authority;r.receiver.self=self;r.receiver.epoch=epoch;r.receiver.incarnation=incarnation;
        r.receiver.enrolled=true;r.receiver.reason="native_lifetime_enrolled";++liveReplicaRows;return true;}
}
bool NpcLifecycleNativeSubmit(uint64_t authority,const npc_position::Epoch& epoch,const entity_path::Path& path,
        uint32_t incarnation,uint64_t revision,uint32_t sourceMs){
    if(!revision)return false;Execution execution;if(!execution.section)return false;auto* r=ByPath(replicas,path);
    if(!r||r->closed||r->reset||r->receiver.failed||r->receiver.authority!=authority||r->receiver.epoch!=epoch||
       r->receiver.incarnation!=incarnation)return false;
    auto& v=r->receiver;
    if(v.requestedRevision)return v.requestedRevision==revision&&v.sourceMs==sourceMs;
    if(!Current(r->pin))return false;
    v.requestedRevision=revision;v.sourceMs=sourceMs;v.startedAt=GetTickCount();v.pending=true;v.reason="draining_native_actor_borrowers";return Drain(*r);
}
bool NpcLifecycleNativeRead(const entity_path::Path& path,NpcLifecycleNativeSnapshot& out){
    out={};Execution execution;if(!execution.section)return false;auto* r=ByPath(replicas,path);
    if(!r)return false;Poll(*r);out=r->receiver;return true;
}
void NpcLifecycleNativeResetReplica(){
    Execution execution;if(!execution.section)return;for(auto& r:replicas)if(r.serial&&!r.closed){r.reset=true;Drain(r);}
}
void NpcLifecycleNativeForget(){
    Execution execution;if(!execution.section||despawnScope||pinPermit)return;unsigned held=0;
    // The engine's message and handle were refused back, or belong to a world that is gone: one reference each, leaked. The rows are ours.
    for(auto& r:sources)if(r.nativeHandle||r.nativeMessage||r.dispatching){++held;r={};}
    for(auto& r:replicas)if(r.serial&&!r.closed&&(r.reset||r.nativeHandle||r.nativeMessage||r.pin.actor.generation!=CharacterSpawnGeneration())){
        ++held;const auto path=r.pin.actor.path;NpcPoseRemove(path);NativeHealthSyncRemove(path);NpcPairedNativeRemove(path);NpcReplicaNativeRemoveForLifecycle(path);
        NpcReplicaGateForgetRetired(r.pin.actor);r.nativeHandle=r.nativeMessage=0;r.dispatching=false;r.closed=true;r.receiver.enrolled=false;--liveReplicaRows;}
    const bool latched=referencesQuarantined.exchange(false);referenceScopes=0;
    if(held||latched)AIMP_WARN("NPC lifecycle: %u rows of the last session are forgotten (references that could not be given back: %s)",held,latched?"yes":"no");
}
void NpcLifecycleNativeTwinQuarantine(){referencesQuarantined=true;}
bool NpcLifecycleNativeQuarantined(){return referencesQuarantined.load();}
bool NpcLifecycleNativeQuiescent(){if(referencesQuarantined.load()||referenceScopes.load())return false;
    if(!liveReplicaRows.load())return true;Execution execution;if(!execution.section)return false;
    for(const auto& r:replicas)if(r.serial&&!r.closed)return false;return true;}
void NpcLifecycleNativePhase(uintptr_t base,void* manager,unsigned mode,
        NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback){
    if(!installed||base!=image||mode==1||mode==2||!entityAssign||!triggerAssign||!callback)return;Execution execution;
    if(!execution.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    for(auto& r:sources){Poll(r);
        if(!sourceEnabled||!r.serial||!r.host.exerciseRequested||r.host.exerciseQueued||r.host.observed||r.host.failed)continue;
        if(!Current(r.pin)||!NpcPairedNativeSourceQuiet(r.pin.actor)||liveReplicaRows.load()){
            Fail(r,"native_source_exercise_owner_changed");continue;}
        DispatchPin(r,manager,entityAssign,triggerAssign,callback);
    }
    for(auto& r:replicas)if(r.serial&&!r.closed){
        if(r.pin.actor.generation!=CharacterSpawnGeneration()){
            // New world: revoke only software rows, never call the old body.
            NpcReplicaGateForgetRetired(r.pin.actor);r.closed=true;r.receiver.enrolled=false;--liveReplicaRows;continue;
        }
        Poll(r);
        // Its body is not ours any more, so its clean-up can never be proven: after a while only the records are closed.
        if(r.reset&&!r.resetAt)r.resetAt=(std::max)(uint32_t(GetTickCount()),1u);
        if(r.reset&&!r.dispatching&&!r.nativeHandle&&!r.nativeMessage&&!Current(r.pin)&&GetTickCount()-r.resetAt>10000){
            NpcPoseRemove(r.pin.actor.path);NativeHealthSyncRemove(r.pin.actor.path);NpcPairedNativeRemove(r.pin.actor.path);NpcReplicaNativeRemoveForLifecycle(r.pin.actor.path);
            NpcReplicaGateForgetRetired(r.pin.actor);r.closed=true;r.receiver.enrolled=false;--liveReplicaRows;continue;}
        if(r.reset&&!r.receiver.nativeQueued&&!r.dispatching){if(Drain(r)&&Quiet(r)){NpcReplicaGateForgetRetired(r.pin.actor);r.closed=true;r.receiver.enrolled=false;--liveReplicaRows;}continue;}
        if(r.reset&&r.receiver.absent){r.closed=true;r.receiver.enrolled=false;--liveReplicaRows;continue;}
        if(!r.receiver.pending||r.receiver.failed||r.receiver.nativeQueued)continue;
        if(!Drain(r))continue;
        if(!Quiet(r)){if(uint32_t(GetTickCount()-r.receiver.startedAt)>=kDrainMs)Fail(r,"native_despawn_borrowers_never_left");continue;}
        if(!Current(r.pin)){Fail(r,"native_despawn_cleanup_identity_changed");continue;}
        if(!Releasable(r))continue;
        DispatchPin(r,manager,entityAssign,triggerAssign,callback);
    }
    if(referencesQuarantined.load())return;
    LeftoverPhase(manager,entityAssign,triggerAssign,callback);
    SpawnPhase(manager,entityAssign,triggerAssign,callback);
    TickAwake(manager,entityAssign,triggerAssign,callback);
}
bool NpcLifecycleNativeOwnPairBody(uint32_t leaf,uint32_t parent){return image&&PairBody(leaf,parent)!=0;}
uint32_t NpcLifecycleNativeWoken(uint32_t leaf,uint32_t parent){
    for(const auto& a:awake)if(a.leaf==leaf&&a.parent==parent&&a.generation==CharacterSpawnGeneration())return a.bits;return 0;}
bool NpcLifecycleNativeSuspended(uint32_t leaf,uint32_t parent){
    entity_path::Path path;npc_position_native::LogicalBinding binding;
    return image&&npc_position_native::BindPair(image,leaf,parent,Read,path,&binding)&&(Word(binding.entity+4)&0x80000);}
bool NpcLifecycleNativeSleep(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback,uint32_t leaf,uint32_t parent){
    Awake* row=nullptr;for(auto& a:awake)if(a.leaf==leaf&&a.parent==parent&&a.generation==CharacterSpawnGeneration())row=&a;
    if(!row||!row->bits)return true;
    if(NpcLifecycleNativeOwnPairThere(leaf,parent))return false;
    Execution execution;if(!execution.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return false;
    entity_path::Path path;npc_position_native::LogicalBinding binding;if(!npc_position_native::BindPair(image,leaf,parent,Read,path,&binding))return false;
    unsigned handle=0,message=0,empty=0;
    if(!AssignCall(entityAssign,&handle,&binding.allocation)||handle!=binding.allocation)return false;
    if(CallbackCall(callback,manager,&message,&handle)&&message){
        for(const auto& b:kInheritedBits)if(row->bits&b.bit)FlagCall(b.set,binding.entity,handle,message);
        AIMP_INFO("NPC lifecycle: pair=%08X:%08X sleeps again with its script (flags %08X)",leaf,parent,Word(binding.entity+4));
        *row={};AssignCall(triggerAssign,&message,&empty);}
    AssignCall(entityAssign,&handle,&empty);
    return !row->bits;
}
bool NpcLifecycleNativeOwnPairHosts(uint32_t leaf,uint32_t parent){
    Execution execution;if(!execution.section)return true;   // nothing can be said now
    const auto body=PairBody(leaf,parent);if(body)for(const auto& r:replicas)if(Open(r)&&r.pin.actor.body==body)return true;
    return false;
}
bool NpcLifecycleNativeOwnPairThere(uint32_t leaf,uint32_t parent){
    if(!image||!CharacterSpawnGeneration())return false;
    if(PairBody(leaf,parent))return true;
    entity_path::Path path;npc_position_native::LogicalBinding binding;uint32_t flags=0,request=0;
    // Not in this level, or its mission is not loaded: nothing of it can be saved as living.
    if(!npc_position_native::BindPair(image,leaf,parent,Read,path,&binding))return false;
    return Read(binding.entity+4,&flags)&&Read(binding.entity+0xD4,&request)&&((flags&2)||request);
}
const char* NpcLifecycleNativeDespawnOwn(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,
        NpcLifecycleCallback callback,uint32_t leaf,uint32_t parent){
    if(!installed||!originalPin||referencesQuarantined.load())return "despawn_not_available";
    Execution execution;if(!execution.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return "native_manager_unavailable";
    entity_path::Path path;npc_position_native::LogicalBinding binding;
    if(!npc_position_native::BindPair(image,leaf,parent,Read,path,&binding))return "pair_not_resolved";
    if(Word(binding.entity)!=image+0xDD08D8||Word(binding.entity+0x14)!=image+0xDD0540)return "not_a_character_entity";
    if(const auto body=PairBody(leaf,parent)){
        for(const auto& r:replicas)if(Open(r)&&r.pin.actor.body==body)return "a_replica_of_the_hosts";
        // The grabs of npc_paired_native.cpp (NpcPairedNativeSourceQuiet), for a game without a session too.
        const auto action=Word(body+0x36C),vt=Word(action);
        if(!action||Word(action+4)!=body)return "no_action_yet";
        for(const auto grab:{0xEAE1B8u,0xEAE278u,0xEAE4B8u,0xEAE5D0u,0xEAE690u})if(vt==image+grab)return "in_a_grab";
        if(Word(body+0x294)>>24)return "in_a_grab";
    }
    unsigned handle=0,message=0,empty=0;bool result=false;const char* why="native_handle_failed";
    if(!AssignCall(entityAssign,&handle,&binding.allocation)||handle!=binding.allocation)return why;
    if(CallbackCall(callback,manager,&message,&handle)&&message){
        Pin pin;pin.entity=binding.entity;
        why=LeftoverPinCall(pin,handle,message,result)&&result?nullptr:"native_despawn_refused";
        ForgetSpawn(leaf,parent);AssignCall(triggerAssign,&message,&empty);
    }else why="native_callback_allocation_failed";
    AssignCall(entityAssign,&handle,&empty);
    return why;
}
bool NpcLifecycleNativeRequestSpawn(uint64_t authority,uint32_t leaf,uint32_t parent){
    if(!installed||!authority||!leaf||!parent||!CharacterSpawnGeneration())return false;
    SecondAlienSpawned(leaf,parent);
    Execution execution;if(!execution.section)return false;
    uint32_t cycles=0;
    if(auto* s=SpawnByPair(leaf,parent)){
        // One that failed a while ago is tried once more from the start.
        if(s->generation==CharacterSpawnGeneration()&&!(s->failed&&uint32_t(GetTickCount()-s->requestedAt)>=kSpawnAgainMs)){
            if(s->failed)return false;
            // In flight, or created and still in the registry: nothing to add.
            if(!s->observed||PairBody(leaf,parent))return true;
            // Created earlier in this load and gone again while the authority streams it.
            if(s->cycles+1>=kSpawnCycles){AIMP_WARN("NPC lifecycle: host-driven spawn pair=%08X:%08X gone again after %u creations; next try in %u s",
                leaf,parent,s->cycles+1,kSpawnAgainMs/1000u);s->failed=true;s->requestedAt=GetTickCount();s->state="native_spawn_cycles_exhausted";return false;}
            cycles=s->cycles+1;
        }
        *s={};
    }
    // All used in a long level: a pair that was made here and is gone again needs its row no more.
    bool room=false;for(const auto& s:spawns)room=room||!s.used;
    if(!room)for(auto& s:spawns)if(s.observed&&!PairBody(s.leaf,s.parent)){s={};break;}
    for(auto& s:spawns)if(!s.used){s={};s.used=true;s.authority=authority;s.leaf=leaf;s.parent=parent;s.cycles=cycles;
        s.generation=CharacterSpawnGeneration();s.requestedAt=s.nextAt=GetTickCount();
        AIMP_INFO("NPC lifecycle: host-driven spawn queued pair=%08X:%08X cycle=%u (authority streams it, no local actor)",leaf,parent,cycles);return true;}
    return false;
}
void NpcLifecycleNativeResetSpawns(){Execution execution;for(auto& s:spawns)s={};for(auto& l:leftovers)l={};}
bool NpcLifecycleNativeSpawnPending(uint32_t leaf,uint32_t parent){
    if(!installed)return false;Execution execution;if(!execution.section)return false;
    const auto* s=SpawnByPair(leaf,parent);
    return s&&s->called&&!s->observed&&!s->failed&&s->generation==CharacterSpawnGeneration();
}
const char* NpcLifecycleNativeSpawnState(uint32_t leaf,uint32_t parent){
    Execution execution;const auto* s=execution.section?SpawnByPair(leaf,parent):nullptr;return s?s->state:"not asked for yet";
}
std::string NpcLifecycleNativeSpawnJson(){
    std::string out="[";char row[400];Execution execution;
    for(const auto& s:spawns){if(!s.used)continue;
        snprintf(row,sizeof(row),"%s{\"pair\":\"%08X:%08X\",\"state\":\"%s\",\"calls\":%u,\"result\":%u,\"observed\":%s,\"failed\":%s,"
            "\"entity\":\"%08X\",\"flags\":%u,\"lifecycle\":%u,\"request\":%u,\"body\":\"%08X\",\"kind\":%u,\"cycles\":%u,\"ageMs\":%u}",
            out.size()>1?",":"",s.leaf,s.parent,s.state,s.calls,s.result,s.observed?"true":"false",s.failed?"true":"false",
            s.entity,s.flags,s.lifecycle,s.request,s.body,s.kind,s.cycles,GetTickCount()-s.requestedAt);
        out+=row;}
    return out+"]";
}
bool NpcLifecycleNativeAllowEvent(uintptr_t manager,const uint32_t* target,const uint32_t* source,uint32_t type){
    if(type!=0x100061||!installed)return true;Execution execution;if(!execution.section)return true;
    uint32_t pair[2]{};if(!Copy(reinterpret_cast<uintptr_t>(target),pair,8))return true;
    for(auto& r:replicas)if(Open(r)&&r.pin.manager==manager&&pair[0]==r.pin.leaf&&pair[1]==r.pin.parent){
        ++r.receiver.localDenied;return false;
    }
    // Ordinary host events still pass. Receiver teardown uses the exact pin
    // permit, so unrelated local AI can never enqueue a second removal.
    return true;
}
bool NpcLifecycleNativeAllowFlags(uintptr_t subject,uintptr_t handle,uintptr_t,uint32_t mask,uint32_t set){
    if(!(mask&2)||!installed)return true;Execution execution;if(!execution.section)return true;
    const auto allocation=Word(handle);for(auto& r:replicas)if(Open(r)&&r.pin.allocation==allocation&&subject==r.pin.entity+4){
        if(!Logical(r.pin))return false;
        const bool before=(Word(subject)&2)!=0;
        if(before==(set!=0))return true;
        const bool allowed=!set&&despawnScope==r.serial&&r.receiver.pending&&
            (r.receiver.nativeQueued||(r.dispatching&&pinPermit==r.serial));
        if(!allowed)++r.receiver.localDenied;return allowed;
    }return true;
}
uint64_t NpcLifecycleNativeBodyBegin(uintptr_t body,bool destructor,uintptr_t caller){
    if(!installed)return 0;Execution execution;if(!execution.section)return 0;
    // Two rows can name one address: a replica whose end nobody saw, and the character that was made in its memory since.
    Row* selected=nullptr;for(auto& r:replicas)if(Open(r)&&r.pin.actor.body==body&&
        (!selected||(destructor?Released(r):Word(body+0x50)==r.pin.actor.id)))selected=&r;
    // A completed row's address can belong to a later character.
    if(!selected)for(auto& r:sources)if(r.serial&&!r.retired&&(sourceEnabled||r.host.pending)&&r.pin.actor.body==body)selected=&r;
    if(!selected)return 0;auto& r=*selected;
    if(!Pending(r)||!Logical(r.pin)){Fail(r,"native_body_retirement_without_authored_despawn");return 0;}
    // At destructor ENTRY the body is still live. Release retired id/AI data;
    // never re-run CaptureActor after that original has returned.
    const bool valid=destructor?Released(r)&&caller==image+0x3D2F98&&!r.bodyActive&&
        Word(body)==image+0xEF5D80&&Word(body+0x50)==0&&Word(body+0x64)==r.pin.profile&&Word(body+0x7C8)==r.pin.link:
        !r.releaseActive&&!Released(r)&&Current(r.pin);
    if(!valid){Fail(r,"native_body_retirement_identity_or_order_changed");return 0;}
    if(destructor)r.bodyActive=true;else r.releaseActive=true;return r.serial;
}
void NpcLifecycleNativeBodyReturned(uint64_t token,bool destructor){
    if(!token)return;Execution execution;if(!execution.section)return;auto* r=BySerial(token);if(!r)return;
    if(destructor)r->bodyActive=false;else r->releaseActive=false;
    if(!Logical(r->pin)){Fail(*r,"native_body_retirement_world_changed");return;}
    if(r->source){if(destructor)r->host.bodyReturned=true;else r->host.releaseReturned=true;}
    else{if(destructor)r->receiver.bodyReturned=true;else r->receiver.releaseReturned=true;}
    Poll(*r);
}
} // namespace aimp
