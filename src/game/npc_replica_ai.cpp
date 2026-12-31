#include "core/config.h"
#include "game/npc_cutscene_actor.h"
#include "game/npc_replica_ai.h"
#include "game/own_player_pin.h"
#include "game/gamepad_branch_guard.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "game/native_health_sync.h"
#include "game/alien_replica_owner.h"
#include "game/player_hiding_kill_native.h"
#include "game/npc_ownership.h"
#include "core/hooks.h"
#include "core/log.h"
#include "net/session_timeouts.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp {namespace {
uintptr_t gateBase=0;bool gateInstalled=false,gateDecisions=false;
SRWLOCK gateMutex=SRWLOCK_INIT;
struct GateLock {GateLock(){AcquireSRWLockExclusive(&gateMutex);}~GateLock(){ReleaseSRWLockExclusive(&gateMutex);}};
using GateSubmit=bool(__thiscall*)(void*);GateSubmit gateOriginal=nullptr;
struct GateRecord {
    NpcPositionActor actor;NpcReplicaGateSnapshot stats;
    uintptr_t executor=0,wrapper=0,profile=0,player=0;
    uint32_t pairA=0,pairB=0,link=0,playerId=0,playerLink=0;
    uintptr_t ownRequest=0,ownControl=0;bool fault=false;
    uint64_t bootstrap=0;bool adopted=false;
    // Client: since when the host's state waits for this body while a foreign request keeps it, and whether an authored activity goes too.
    uint32_t wantedSince=0;bool endActivity=false;
};
std::array<GateRecord,18> gateRecords;
// Client: the pairs the host streams (NpcReplicaGateExpect); of one world only.
uint32_t expectedPairs[18][2]{};unsigned expectedCount=0;uint32_t expectedGeneration=0;
std::atomic<uint64_t> earlyDenied{0},foreignEnded{0};
// A foreign request may end by itself for this long once the host's state asks for the body.
constexpr uint32_t ForeignMs=250;
constexpr unsigned MaxForeign=8;
using GateStop=void(__thiscall*)(void*);GateStop gateStop=nullptr;   // 283DB0, the native cancel of one request
struct BootstrapState {
    NpcReplicaBootstrapKey key;NpcReplicaBootstrapSnapshot row;
    uint64_t serial=0;uint32_t beganAt=0,firstActorAt=0,observedAt=0;bool observed=false,phaseStarted=false,actorSeen=false;
    // A host that keeps its running world (rejoin, load_wire HostStays) arms for
    // its current generation: its NPCs are mid-behaviour, so nothing is held and
    // no authored script start is deferred (a deferred start's actor moves on).
    bool live=false;
    // Client records the host does not stream (NpcReplicaBootstrapRelease). A
    // released path never re-enters this load lease; it stays native-local.
    entity_path::Path released[18];unsigned releasedCount=0;
};
BootstrapState bootstrap;uint64_t bootstrapSerial=0;
NpcReplicaBootstrapFailure bootstrapFailure;
// Roster-free: every authored Character of a generic kind (npc_kind.h) that
// reaches a native phase during the load lease is held, whatever its species
// and however many there are (0 included). Identity is its own script pair.
// From world ready to full admission (Joes, player baseline, health, peer).
// Was 15 s: a client at ~6 fps on a busy PC missed it with all eight Joes
// adopted.
constexpr uint32_t BootstrapTimeoutMs=session_timeouts::kBootstrapHoldMs;
// Client: from world ready, how long the commit waits for a record no replica takes. The position channel asks for the same
// actors and decides (NpcPositionChannelBootstrapReady); a record it went on without must not block here. It stays held.
constexpr uint32_t BootstrapStragglerMs=8000;
// Same outer bound as Session's native load admission. Explicit local replay
// additionally stops at its existing 65-second loader bound.
constexpr uint32_t BootstrapLoadTimeoutMs=135000;
struct PermitState {uintptr_t body=0,request=0;uint32_t id=0,generation=0;};
thread_local PermitState gatePermit;
bool GateCopy(uintptr_t at,void* out,size_t bytes){__try{memcpy(out,reinterpret_cast<void*>(at),bytes);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool GateReadWord(uintptr_t at,uint32_t* out){return GateCopy(at,out,4);}
uint32_t GateWord(uintptr_t at){uint32_t value=0;GateReadWord(at,&value);return value;}
struct BootstrapExecution {
    CRITICAL_SECTION* section=nullptr;uintptr_t manager=0;
    BootstrapExecution(){if(!gateBase)return;manager=GateWord(gateBase+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(gateBase+0x134EF48);EnterCriticalSection(candidate);
        if(GateWord(gateBase+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}section=candidate;}
    ~BootstrapExecution(){if(section)LeaveCriticalSection(section);}
};
using ScriptResolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,void*,void*);
using ScriptBody=uintptr_t(__cdecl*)(void*);
using ScriptAssign=void*(__thiscall*)(void*,const void*);
ScriptResolve scriptResolve=nullptr;ScriptBody scriptBody=nullptr;
ScriptAssign scriptEntityAssign=nullptr,scriptTriggerAssign=nullptr;
NpcReplicaScriptStart scriptOriginal=nullptr;bool scriptInstalled=false;
struct DeferredScript {
    NpcReplicaBootstrapKey key;GateRecord pin;
    uintptr_t manager=0,entity=0,handle=0,trigger=0;
    uint32_t queuedAt=0;bool used=false,quarantined=false;
};
std::array<DeferredScript,32> deferredScripts;
std::atomic<uint32_t> scriptPending=0,scriptVisits=0,scriptDeferred=0,scriptResumed=0,scriptDiscarded=0,scriptReleased=0,scriptRefused=0;
std::atomic<bool> scriptQuarantined=false;
NpcPositionActor scriptActor;
bool GatePath(const entity_path::Path& p){if(p.count<2||p.count>p.Capacity||p.ids[0]!=0x4AF05BFE)return false;for(unsigned i=0;i<p.count;++i)if(!p.ids[i])return false;return true;}
bool GateSamePath(const entity_path::Path& a,const entity_path::Path& b){return GatePath(a)&&GatePath(b)&&npc_position_native::SamePath(a,b);}
GateRecord* GateFind(uintptr_t body){for(auto& r:gateRecords)if(r.stats.active&&r.actor.body==body)return &r;return nullptr;}
bool GateIdentity(const GateRecord& r){
    const auto& a=r.actor;if(!a.generation||CharacterSpawnGeneration()!=a.generation||!a.body||!a.id)return false;
    // The player it was bound beside, or the one the level has put in its place in this world (own_player_pin.h).
    const auto player=npc_position_native::NativePlayer(gateBase,GateReadWord);
    if(!r.player||r.player==a.body||(player&&(player==a.body||GateWord(player)!=gateBase+0xEF5D80))||
        !own_player::Same(gateBase,a.generation,{uint32_t(r.player),r.playerId,r.playerLink},GateReadWord))return false;
    unsigned matches=0,idMatches=0;bool entryFound=false;
    for(unsigned i=0;i<18;++i){const auto entry=gateBase+0x1307A48+i*0xB0,body=GateWord(entry);
        if(body==a.body){++matches;entryFound=entry==a.entry;}
        if(body&&GateWord(body+0x50)==a.id)++idMatches;
    }
    return matches==1&&idMatches==1&&entryFound&&GateWord(a.body)==gateBase+0xEF5D80&&GateWord(a.body+0x50)==a.id&&
        GateWord(a.body+0x54)==r.pairA&&GateWord(a.body+0x58)==r.pairB&&GateWord(a.body+0x7C8)==r.link&&
        GateWord(a.body+0x64)==r.profile&&r.profile&&GateWord(r.profile+4)==a.kind&&npc_kind::Generic(a.kind)&&GateWord(a.body+0x2CD0)==a.body&&
        GateWord(a.body+0x34D8)==r.executor&&r.executor&&GateWord(r.executor)==gateBase+0xEEDF24&&
        GateWord(r.executor+12)==a.body&&GateWord(r.executor+16)==a.id&&
        GateWord(a.entry+12)==r.wrapper&&r.wrapper&&GateWord(r.wrapper+16)==a.physical&&
        a.physical&&GateWord(a.physical)==gateBase+0x1013974;
}
bool GateLiving(const GateRecord& r){return (GateWord(r.actor.body+0x33C)&0xffff)&&!(GateWord(r.actor.body+0x294)>>24);}
bool GateRequest(const GateRecord& r,uintptr_t request){
    if(request<12)return false;
    const auto vt=GateWord(request),type=GateWord(request+0x10);
    // Authored steering (type9) and stationary facing (type4) use the same
    // strong-control owner, but different exact request vtables. A type number
    // alone is not admission, and an owned turn never grants autonomous AI.
    // Type5 (activity, vt EB198C) is the host-authorized paired attack's own
    // request (npc_paired_native.cpp); like the others it needs an exact permit.
    return ((vt==gateBase+0xEB19AC&&type==9)||(vt==gateBase+0xEB19CC&&type==4)||(vt==gateBase+0xEB198C&&type==5))&&
        GateWord(request+0x14)==r.actor.body+0x2CD0&&
        GateWord(request-12)==gateBase+0xEC23C0&&GateWord(request-8)>0;
}
bool GateQuiet(GateRecord& r){
    if(!GateLiving(r)||r.fault)return false;
    const auto body=r.actor.body,manager=body+0x2CD0;
    const auto mode=GateWord(body+0x2CF0);if(mode==5||mode==9)return false;
    for(unsigned list=0;list<2;++list){uint32_t sentinel=0,count=0,node=0;
        if(!GateReadWord(manager+4+list*12,&sentinel)||!sentinel||!GateReadWord(manager+8+list*12,&count)||count>64||!GateReadWord(sentinel,&node))return false;
        uintptr_t visited[64]{};
        for(unsigned i=0;i<count;++i){if(!node||node==sentinel)return false;for(unsigned j=0;j<i;++j)if(visited[j]==node)return false;visited[i]=node;
            const auto request=GateWord(node+8);if(!request||GateWord(request+0x14)!=manager)return false;
            const auto type=GateWord(request+0x10);
            if(type!=3&&!(request==r.ownRequest&&r.ownControl==request-12&&GateRequest(r,request)))return false;
            if(!GateReadWord(node,&node))return false;
        }
        if(node!=sentinel)return false;
    }
    return true;
}
// Idle (3) and death (10) requests belong to the engine; everything else moves the body or plays something on it.
bool GateForeignType(uint32_t type){return type!=3&&type!=10;}
// The body's foreign requests, both lists; what cannot be read counts as nothing.
unsigned GateForeign(const GateRecord& r,uintptr_t out[MaxForeign],bool& activity){
    const auto manager=r.actor.body+0x2CD0;unsigned n=0;activity=GateWord(r.actor.body+0x2CF0)==5;
    for(unsigned list=0;list<2;++list){const auto sentinel=GateWord(manager+4+list*12),count=GateWord(manager+8+list*12);
        auto node=sentinel?GateWord(sentinel):0;
        for(unsigned i=0;i<count&&i<64&&node&&node!=sentinel&&n<MaxForeign;++i,node=GateWord(node)){
            const uintptr_t request=GateWord(node+8);if(!request||GateWord(request+0x14)!=manager)break;
            const auto type=GateWord(request+0x10);if(!GateForeignType(type)||request==r.ownRequest)continue;
            activity=activity||type==5;out[n++]=request;}
    }
    return n;
}
bool GateStopCall(uintptr_t request){__try{gateStop(reinterpret_cast<void*>(request));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool GateRefresh(GateRecord& r){
    if(!GateIdentity(r)){r.stats.active=r.stats.owned=false;r.stats.state="actor_replaced";return false;}
    r.stats.owned=gateInstalled&&gateDecisions&&scriptInstalled&&GateQuiet(r);r.stats.state=r.fault?"native_refusal_fault":!gateInstalled||!gateDecisions||!scriptInstalled?"decision_hooks_unavailable":r.stats.owned?"decision_owned":"quiescing_existing_requests";
    r.stats.quiescing=r.stats.owned?0:1;return true;
}
bool GateAcquireLocked(const NpcPositionActor& a,bool provisional);
void BootstrapReleaseProvisional(){
    if(!bootstrap.serial)return;
    for(auto& r:gateRecords)if(r.bootstrap==bootstrap.serial&&!r.adopted){
        r.stats.active=r.stats.owned=false;r.stats.state="bootstrap_released";
        r.bootstrap=0;r.ownRequest=r.ownControl=0;
    }
}
void BootstrapFail(const char* reason,const GateRecord* actor=nullptr,bool identityValid=false){
    if(bootstrap.row.failed)return;
    if(bootstrap.row.active&&!bootstrapFailure.retained){
        auto& f=bootstrapFailure;f.retained=true;f.key=bootstrap.key;f.reason=reason;
        f.generation=CharacterSpawnGeneration();f.beganAt=bootstrap.beganAt;f.firstActorAt=bootstrap.firstActorAt;
        f.worldReady=bootstrap.phaseStarted;f.worldReadyAt=bootstrap.observedAt;f.failedAt=GetTickCount();
        f.held=bootstrap.row.held;f.adopted=bootstrap.row.adopted;
        if(actor){f.actor=actor->actor;if(identityValid)f.mode=GateWord(actor->actor.body+0x2CF0);}
    }
    bootstrap.row.failed=true;bootstrap.row.ready=false;bootstrap.row.state=reason;
    AIMP_WARN("npc replica bootstrap failed: %s (generation %u, client=%u, committed=%u, held=%u adopted=%u)",reason,
        bootstrap.key.generation,unsigned(bootstrap.key.client),unsigned(bootstrap.row.committed),bootstrap.row.held,bootstrap.row.adopted);
    BootstrapReleaseProvisional();
}
void BootstrapRefresh(){
    if(!bootstrap.row.active||bootstrap.row.committed||bootstrap.row.failed)return;
    if(!bootstrap.phaseStarted&&uint32_t(GetTickCount()-bootstrap.beganAt)>BootstrapLoadTimeoutMs){
        BootstrapFail("bootstrap_world_ready_timeout");return;}
    const auto generation=CharacterSpawnGeneration();
    if(generation!=bootstrap.key.generation){
        if(bootstrap.observed||generation>bootstrap.key.generation)BootstrapFail("bootstrap_generation_changed");
        return;
    }
    bootstrap.observed=true;
    bootstrap.row.held=bootstrap.row.adopted=bootstrap.row.expected=0;
    const GateRecord* pending=nullptr;unsigned unwaited=0;
    const bool late=bootstrap.phaseStarted&&uint32_t(GetTickCount()-bootstrap.observedAt)>BootstrapStragglerMs;
    for(auto& r:gateRecords)if(r.bootstrap==bootstrap.serial){
        // One actor that was replaced, or whose gate failed, is let go: the others and the friend go on (for a while it ended the admission).
        if(!r.stats.active||!GateRefresh(r)||r.fault){
            AIMP_WARN("npc replica bootstrap: actor %u is let go (%s); the admission goes on",r.actor.id,r.fault?"native_gate_fault":"actor_replaced");
            r.stats.active=r.stats.owned=false;r.stats.state="bootstrap_let_go";r.bootstrap=0;r.adopted=false;r.fault=false;r.ownRequest=r.ownControl=0;continue;}
        if(bootstrap.key.client&&!r.adopted&&(late||!GateLiving(r)||NpcCutsceneActor(r.actor.body)))++unwaited;   // a body is never taken over
        ++bootstrap.row.expected;
        bootstrap.row.held+=r.stats.owned;bootstrap.row.adopted+=r.adopted;
        if(!pending&&(bootstrap.key.client?!r.adopted:!r.stats.owned))pending=&r;
    }
    // An initialized actor can execute during native loading. Its first phase
    // owns decisions immediately, but cannot consume the post-load deadline.
    if(bootstrap.phaseStarted&&uint32_t(GetTickCount()-bootstrap.observedAt)>BootstrapTimeoutMs){
        BootstrapFail("bootstrap_native_admission_timeout",pending,pending!=nullptr);return;}
    // Every record this lease took, whatever their number (0 included). On a
    // client each one is transferred to the replica adapter (whose own channel
    // readiness requires owned motion) or released because the host does not
    // stream it. The host holds what it can until commit but never waits for a
    // record busy with authored work: a mission spawn arrives with its script
    // tasks queued, and the host is the authority for whatever it then does.
    const auto expected=bootstrap.row.expected;
    bootstrap.row.ready=bootstrap.phaseStarted&&(!bootstrap.key.client||bootstrap.row.adopted+unwaited==expected);
    bootstrap.row.state=!bootstrap.phaseStarted?"bootstrap_waiting_world_ready":bootstrap.row.ready?"bootstrap_ready":
        "bootstrap_waiting_replica_transfer";
}
void BootstrapEnsure(uintptr_t body){
    BootstrapRefresh();
    if(!bootstrap.row.active||bootstrap.row.failed||bootstrap.row.committed||bootstrap.live||
       !bootstrap.observed||!body||GateFind(body))return;
    // Resolve in the original actor's phase, before its first request/idle/attack
    // decision. A delayed Present does not leave a freshly loaded Joe unowned.
    for(unsigned i=0;i<18;++i){const auto entry=gateBase+0x1307A48+i*0xB0;
        if(GateWord(entry)!=body)continue;
        NpcPositionActor actor;
        if(!npc_position_native::CaptureGeneric(gateBase,entry,bootstrap.key.generation,GateReadWord,actor))return;
        for(unsigned k=0;k<bootstrap.releasedCount;++k)if(GateSamePath(bootstrap.released[k],actor.path))return;
        if(!bootstrap.actorSeen){bootstrap.actorSeen=true;bootstrap.firstActorAt=GetTickCount();}
        GateAcquireLocked(actor,true);
        if(auto* r=GateFind(body)){r->bootstrap=bootstrap.serial;r->adopted=false;}
        BootstrapRefresh();return;
    }
}
// An authored NPC body of a generic kind: never a player (spec+1C) and never
// the Alien, whose own owner fences its scripts (alien_replica_owner.cpp).
bool GenericNpcBody(uintptr_t body){
    if(!body||GateWord(body)!=gateBase+0xEF5D80)return false;
    const auto profile=GateWord(body+0x64);
    return profile&&npc_kind::Generic(GateWord(profile+4))&&!(GateWord(profile+0x1C)&0xFF);
}
// The host streams this body's pair, and it is no character of a scene that its own script drives (npc_cutscene_actor.h).
bool GateExpected(uintptr_t body){
    if(!expectedCount||expectedGeneration!=CharacterSpawnGeneration()||!GenericNpcBody(body))return false;
    const auto leaf=GateWord(body+0x54),parent=GateWord(body+0x58);
    for(unsigned i=0;i<expectedCount;++i)if(expectedPairs[i][0]==leaf&&expectedPairs[i][1]==parent)return !NpcCutsceneActor(body);
    return false;
}
bool ScriptTarget(uintptr_t body,NpcPositionActor& actor){
    if(!GenericNpcBody(body))return false;
    entity_path::Path path;
    if(!npc_position_native::BindPair(gateBase,GateWord(body+0x54),GateWord(body+0x58),GateReadWord,path))return false;
    for(unsigned i=0;i<18;++i){const auto entry=gateBase+0x1307A48+i*0xB0;if(GateWord(entry)!=body)continue;
        return npc_position_native::CaptureGeneric(gateBase,entry,CharacterSpawnGeneration(),GateReadWord,actor);}
    return false;
}
bool ScriptAuthoredTarget(uintptr_t body){entity_path::Path path;
    return GenericNpcBody(body)&&npc_position_native::BindPair(gateBase,GateWord(body+0x54),
        GateWord(body+0x58),GateReadWord,path);}
bool ScriptCommandExact(uintptr_t self,uintptr_t allocation){const auto entity=GateWord(allocation+12);
    return allocation&&entity&&self==entity+0x20&&GateWord(self)==gateBase+0xE34960;}
uintptr_t ScriptSelectedBody(void* self,void* handle,void* trigger){
    uintptr_t selected=0;scriptResolve(self,&selected,handle,trigger);
    const auto body=selected?scriptBody(&selected):0;uintptr_t zero=0;
    if(selected)scriptEntityAssign(&selected,&zero);return body;
}
void ScriptFault(const char* reason){scriptQuarantined=true;GateLock lock;BootstrapFail(reason);}
bool ScriptReferenceExact(const DeferredScript& row){return row.manager&&row.manager==GateWord(gateBase+0x134EF40)&&
    row.key.generation==CharacterSpawnGeneration()&&row.handle&&row.trigger&&GateWord(row.handle+12)==row.entity&&
    ScriptCommandExact(row.entity+0x20,row.handle);}
bool ScriptActorExact(const DeferredScript& row){NpcPositionActor current;
    return ScriptTarget(row.pin.actor.body,current)&&current.health&&!current.paired&&current.body==row.pin.actor.body&&current.id==row.pin.actor.id&&
        current.entry==row.pin.actor.entry&&current.physical==row.pin.actor.physical&&current.generation==row.key.generation&&
        GateSamePath(current.path,row.pin.actor.path)&&GateWord(current.body+0x54)==row.pin.pairA&&
        GateWord(current.body+0x58)==row.pin.pairB&&GateWord(current.body+0x64)==row.pin.profile&&GateWord(current.body+0x7C8)==row.pin.link;}
void ScriptRelease(DeferredScript& row){
    if(!row.used)return;if(!ScriptReferenceExact(row)){row.quarantined=true;ScriptFault("bootstrap_script_reference_lifetime_changed");return;}
    // Remove queue membership before native releases, which can reenter authored
    // dispatch. Exact references remain local until both originals return.
    auto retired=row;row={};uintptr_t zero=0;
    scriptTriggerAssign(&retired.trigger,&zero);scriptEntityAssign(&retired.handle,&zero);++scriptReleased;--scriptPending;
}
void ScriptDrain(bool allowStart){
    for(auto& row:deferredScripts){if(!row.used||row.quarantined)continue;
        if(!ScriptReferenceExact(row)){row.quarantined=true;ScriptFault("bootstrap_script_reference_lifetime_changed");continue;}
        bool same=false,ready=false,failed=false;
        {GateLock lock;BootstrapRefresh();same=bootstrap.row.active&&bootstrap.key==row.key;
            ready=same&&bootstrap.row.committed&&!bootstrap.row.failed;failed=same&&bootstrap.row.failed;}
        if(!same||failed||row.key.client||!allowStart){++scriptDiscarded;
            if(!row.key.client)AIMP_WARN("npc script: %08X:%08X loses the animation %08X its own level gave it %u ms ago: the admission is over",row.pin.pairA,row.pin.pairB,GateWord(row.entity+12),uint32_t(GetTickCount()-row.queuedAt));
            ScriptRelease(row);continue;}
        // BootstrapRefresh bounds both the native load and subsequent admission.
        // An early authored callback cannot start a competing 15-second clock.
        if(!ready)continue;
        if(!ScriptActorExact(row)||ScriptSelectedBody(reinterpret_cast<void*>(row.entity+0x20),&row.handle,&row.trigger)!=row.pin.actor.body){
            {GateLock lock;BootstrapFail("bootstrap_script_selected_actor_changed");}++scriptDiscarded;ScriptRelease(row);continue;}
        // Only the original host command is resumed. Native constructor,
        // callbacks, action lifetime and completion stay entirely native.
        auto pending=row;row={};
        scriptOriginal(reinterpret_cast<void*>(pending.entity+0x20),&pending.handle,&pending.trigger);++scriptResumed;
        uintptr_t zero=0;scriptTriggerAssign(&pending.trigger,&zero);scriptEntityAssign(&pending.handle,&zero);++scriptReleased;--scriptPending;
    }
}
// Retail RVA 283CE0 failure tail at 283D7B: state4 then virtual+8 with
// (owning body,previous state,4). Preserve caller handle cleanup and avoid
// skipping the request's native failure notification. RVA283DB0 is untouched.
bool GateDecline(uintptr_t request){
    __try{const auto old=*reinterpret_cast<uint32_t*>(request+12);if(old!=4){
        using Notify=void(__thiscall*)(void*,uintptr_t,uint32_t,uint32_t);
        const auto vt=*reinterpret_cast<uintptr_t*>(request);const auto callback=*reinterpret_cast<Notify*>(vt+8);
        const auto manager=*reinterpret_cast<uintptr_t*>(request+20);const auto owner=*reinterpret_cast<uintptr_t*>(manager);
        *reinterpret_cast<uint32_t*>(request+12)=4;callback(reinterpret_cast<void*>(request),owner,old,4);
    }return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool __fastcall GateSubmitHook(void* self,void*){
    const auto request=reinterpret_cast<uintptr_t>(self);uintptr_t owner=0;bool deny=false,permit=false;
    if(!AlienReplicaOwnerRequestAllowed(request)){
        if(!GateDecline(request))AlienReplicaOwnerRequestRefusalFailed(request);return false;
    }
    {GateLock lock;const auto manager=GateWord(request+20);owner=manager?GateWord(manager):0;BootstrapEnsure(owner);auto* r=GateFind(owner);
        if(r&&manager==owner+0x2CD0&&GateRefresh(*r)){
            if(NativeHealthSyncPermitsDeath(owner,request)){
                // Host outcome owns this exact synchronous native death
                // request. Do not record it as our steering request.
                ++r->stats.permitted;
            }else{
            permit=gatePermit.body==owner&&gatePermit.request==request&&gatePermit.id==r->actor.id&&
                gatePermit.generation==r->actor.generation&&r->stats.owned&&GateRequest(*r,request)&&
                (!r->ownRequest||(r->ownRequest==request&&r->ownControl==request-12));
            if(permit){r->ownRequest=request;r->ownControl=request-12;++r->stats.permitted;}
            // A replicated hiding kill's own type5 activity (action 18) on the
            // exact attacker, inside its authored command's 286010 window.
            else if(PlayerHidingKillNativeControlAllowed(request))++r->stats.permitted;
            else if(NpcCutsceneActor(owner))++r->stats.permitted;   // its own script's (npc_cutscene_actor.h)
            // A passive replica (spec+1F=0) runs no behaviour tree from its AI
            // update, so what is declined here for it is foreign work: CATHODE
            // script requests (CMD_GoTo/CMD_Idle/NPC_* nodes are not behind the
            // byte) and the rare executor run from another 32B880 caller during
            // a paired end (twin attack run: 1). It stays as the client's fence.
            else {deny=true;++r->stats.denied;if(NpcOwnershipHeld(owner))++r->stats.scriptFenced;}
            }
        }
        // No record yet (or only one of the character that had this address before): the host's all the same.
        else if(owner&&manager==owner+0x2CD0&&!GateFind(owner)&&GateForeignType(GateWord(request+0x10))&&GateExpected(owner)&&
                !NativeHealthSyncPermitsDeath(owner,request)&&!PlayerHidingKillNativeControlAllowed(request)){
            deny=true;const auto n=++earlyDenied;
            if(n<=20)AIMP_INFO("npc replica gate: %08X:%08X id=%u: a request of type %u before the host's state was refused",GateWord(owner+0x54),GateWord(owner+0x58),
                GateWord(owner+0x50),GateWord(request+0x10));
        }
    }
    if(deny){const bool clean=GateDecline(request);if(!clean){GateLock lock;if(auto* r=GateFind(owner)){r->fault=true;r->stats.owned=false;++r->stats.conflicts;r->stats.state="native_refusal_fault";}}return false;}
    const bool result=gateOriginal(self);
    if(permit&&!result){GateLock lock;if(auto* r=GateFind(owner))if(r->ownRequest==request)r->ownRequest=r->ownControl=0;}
    return result;
}
}
void NpcReplicaGateInstall(){
    if(gateInstalled)return;gateBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t signature[]={0x64,0xA1,0,0,0,0,0x6A,0xFF},failure[]={0x8B,0x46,0x0C,0x83,0xF8,0x04};uint8_t bytes[8];
    if(!GateCopy(gateBase+0x283CE0,bytes,8)||memcmp(bytes,signature,8)||
        !GateCopy(gateBase+0x283D7B,bytes,6)||memcmp(bytes,failure,6)){AIMP_WARN("npc replica AI: submit signature mismatch");return;}
    const uint8_t cancel[]={0x83,0x7E,0x0C,0x00,0xC6,0x46,0x18,0x00};
    if(GateCopy(gateBase+0x283DCB,bytes,8)&&!memcmp(bytes,cancel,8))gateStop=reinterpret_cast<GateStop>(gateBase+0x283DB0);
    gateInstalled=HookFunction(reinterpret_cast<void*>(gateBase+0x283CE0),reinterpret_cast<void*>(&GateSubmitHook),reinterpret_cast<void**>(&gateOriginal));
    AlienReplicaOwnerSetRequestHook(gateInstalled);
}
void NpcReplicaGateSetDecisionHooks(bool available){GateLock lock;gateDecisions=available;}
namespace {
bool GateAcquireLocked(const NpcPositionActor& a,bool provisional){
    if(!gateInstalled||!gateDecisions||!scriptInstalled||!GatePath(a.path)||!a.body||!a.id||!a.generation)return false;
    for(auto& r:gateRecords)if(r.stats.active&&!GateIdentity(r))r.stats.active=r.stats.owned=false;
    if(auto* r=GateFind(a.body)){if(r->actor.id!=a.id||r->actor.generation!=a.generation||r->actor.entry!=a.entry||r->actor.physical!=a.physical||!GateSamePath(r->actor.path,a.path))return false;
        if(!provisional&&r->bootstrap){
            if(!bootstrap.row.active||bootstrap.row.failed||!bootstrap.key.client||r->bootstrap!=bootstrap.serial)return false;
            r->adopted=true;
        }
        GateRefresh(*r);if(provisional||r->stats.owned)r->wantedSince=0;else if(!r->wantedSince)r->wantedSince=(std::max)(uint32_t(GetTickCount()),1u);
        return r->stats.owned;}
    for(const auto& r:gateRecords)if(r.stats.active&&GateSamePath(r.actor.path,a.path))return false;
    GateRecord pending;pending.actor=a;pending.executor=GateWord(a.body+0x34D8);pending.wrapper=GateWord(a.entry+12);pending.profile=GateWord(a.body+0x64);
    pending.pairA=GateWord(a.body+0x54);pending.pairB=GateWord(a.body+0x58);pending.link=GateWord(a.body+0x7C8);
    pending.player=npc_position_native::NativePlayer(gateBase,GateReadWord);pending.playerId=GateWord(pending.player+0x50);pending.playerLink=GateWord(pending.player+0x7C8);
    // +7C8 (entity link) may be 0 for a display character (named humans): pinned as is.
    if(!pending.pairA||!pending.pairB||!pending.playerId||!pending.playerLink||pending.link==pending.playerLink||!GateIdentity(pending))return false;
    if(!(GateWord(a.body+0x33C)&0xffff))return false;
    for(auto& r:gateRecords)if(!r.stats.active){r=pending;r.stats.active=true;r.stats.available=true;r.stats.id=a.id;r.stats.generation=a.generation;GateRefresh(r);
        if(!provisional&&!r.stats.owned)r.wantedSince=(std::max)(uint32_t(GetTickCount()),1u);return r.stats.owned;}
    return false;
}
}
bool NpcReplicaGateAcquire(const NpcPositionActor& a){GateLock lock;BootstrapEnsure(a.body);return GateAcquireLocked(a,false);}
bool NpcReplicaGateOwned(uintptr_t body,uint32_t id,uint32_t generation){GateLock lock;auto* r=GateFind(body);return gateInstalled&&gateDecisions&&scriptInstalled&&r&&r->actor.id==id&&r->actor.generation==generation&&GateRefresh(*r)&&r->stats.owned;}
namespace {
void GateReleaseOrReturnBootstrap(GateRecord& r){
    if(r.bootstrap&&r.bootstrap==bootstrap.serial&&bootstrap.row.active&&!bootstrap.row.committed&&!bootstrap.row.failed&&GateIdentity(r)){
        // Initial channel roster/handshake resets retire motion slots. The load
        // admission lease remains in force until its explicit commit or reset.
        r.adopted=false;r.ownRequest=r.ownControl=0;GateRefresh(r);return;
    }
    r.stats.active=r.stats.owned=false;r.stats.state="released";r.ownRequest=r.ownControl=0;r.bootstrap=0;r.adopted=false;
}
}
void NpcReplicaGateExpect(const uint32_t (*pairs)[2],unsigned count){GateLock lock;
    expectedCount=pairs?(std::min)(count,18u):0;expectedGeneration=CharacterSpawnGeneration();if(expectedCount)memcpy(expectedPairs,pairs,expectedCount*sizeof(expectedPairs[0]));}
void NpcReplicaGateTakeOver(const NpcPositionActor& a,bool activity){GateLock lock;const auto now=uint32_t(GetTickCount());
    for(auto& r:gateRecords){if(!r.stats.active)continue;
        if(r.actor.body==a.body&&r.actor.id==a.id&&r.actor.generation==a.generation&&GateSamePath(r.actor.path,a.path)){
            r.wantedSince=(std::max)(now-ForeignMs,1u);r.endActivity=activity;r.fault=false;
            // A record of a lease that is over (failed, or another load's) refuses every acquisition from then on.
            if(r.bootstrap&&(r.bootstrap!=bootstrap.serial||!bootstrap.row.active||bootstrap.row.failed)){r.bootstrap=0;r.adopted=false;}
            continue;}
        if(r.actor.body==a.body||GateSamePath(r.actor.path,a.path)){r.stats.active=r.stats.owned=false;r.stats.state="replaced_by_the_hosts_actor";
            r.ownRequest=r.ownControl=0;r.bootstrap=0;r.adopted=false;}
    }}
bool NpcReplicaGateDescribe(uintptr_t body,char* text,size_t capacity){
    if(!text||!capacity)return false;text[0]=0;if(!gateBase||!body)return false;
    const auto manager=body+0x2CD0,mode=uintptr_t(GateWord(body+0x2CF0));bool activity=mode==5;
    int n=_snprintf_s(text,capacity,_TRUNCATE,"mode %u requests ",unsigned(mode));
    for(unsigned list=0;list<2&&n>=0;++list){
        if(list){const int w=_snprintf_s(text+n,capacity-n,_TRUNCATE,"|");if(w<0)break;n+=w;}
        const auto sentinel=GateWord(manager+4+list*12),count=GateWord(manager+8+list*12);auto node=sentinel?GateWord(sentinel):0;
        for(unsigned i=0;i<count&&i<6&&node&&node!=sentinel;++i,node=GateWord(node)){const auto request=GateWord(node+8);
            activity=activity||GateWord(request+0x10)==5;
            const int w=_snprintf_s(text+n,capacity-n,_TRUNCATE,"%s%u/%u",i?",":"",GateWord(request+0x10),GateWord(request+0xC));if(w<0)return activity;n+=w;}
    }
    return activity;
}
namespace {
// Still the load lease's (its own deadlines and stragglers), not yet the running game's.
bool GateLeased(const GateRecord& r){return r.bootstrap&&r.bootstrap==bootstrap.serial&&bootstrap.row.active&&!bootstrap.row.committed&&!bootstrap.row.failed;}
// In the body's own scheduler phase, before the engine goes through its request list (282900), inside the CATHODE fence. Its tree never runs
// again, so nobody else ends what is in there. No gate lock crosses the native call: its callbacks submit.
void GateEndForeign(uintptr_t body){
    uintptr_t requests[MaxForeign]{};unsigned n=0;uint32_t id=0;char text[96]{};
    {GateLock lock;auto* r=GateFind(body);if(!r||!r->wantedSince||!gateStop||uint32_t(GetTickCount()-r->wantedSince)<ForeignMs||!GateRefresh(*r))return;
        if(r->stats.owned){r->wantedSince=0;return;}
        if(GateLeased(*r)||!GateLiving(*r)||NpcCutsceneActor(body))return;
        bool activity=false;n=GateForeign(*r,requests,activity);if(!n||(activity&&!r->endActivity))return;
        r->wantedSince=(std::max)(uint32_t(GetTickCount()),1u);r->endActivity=false;id=r->actor.id;NpcReplicaGateDescribe(body,text,sizeof(text));}
    unsigned done=0;
    for(unsigned i=0;i<n;++i){
        // A cancel can retire or promote another one: only what is still in the list is touched.
        bool there=false;{GateLock lock;if(auto* r=GateFind(body)){uintptr_t now[MaxForeign]{};bool activity=false;const auto count=GateForeign(*r,now,activity);
            for(unsigned k=0;k<count;++k)there=there||now[k]==requests[i];}}
        if(there&&GateStopCall(requests[i]))++done;}
    foreignEnded+=done;
    AIMP_INFO("npc replica gate: id=%u %08X:%08X: %u of %u foreign requests ended so that the host moves it (%s)",id,GateWord(body+0x54),GateWord(body+0x58),done,n,text);
}
}
void NpcReplicaGateRemove(const entity_path::Path& path){GateLock lock;for(auto& r:gateRecords)if(GateSamePath(r.actor.path,path))GateReleaseOrReturnBootstrap(r);}
void NpcReplicaGateForgetRetired(const NpcPositionActor& actor){GateLock lock;for(auto& r:gateRecords)
    if(r.actor.body==actor.body&&r.actor.id==actor.id&&r.actor.generation==actor.generation&&GateSamePath(r.actor.path,actor.path)){
        r.stats.active=r.stats.owned=false;r.stats.state="native_lifetime_retired";
        r.ownRequest=r.ownControl=0;r.bootstrap=0;r.adopted=false;
    }}
void NpcReplicaGateReset(){GateLock lock;for(auto& r:gateRecords)GateReleaseOrReturnBootstrap(r);}
NpcReplicaGateSnapshot NpcReplicaGateRead(uintptr_t body){GateLock lock;NpcReplicaGateSnapshot out;out.available=gateInstalled&&gateDecisions&&scriptInstalled;out.state=out.available?"ready":"unavailable";
    for(auto& r:gateRecords){if(body&&r.actor.body!=body)continue;if(r.stats.active)GateRefresh(r);if(body){out=r.stats;out.available=gateInstalled&&gateDecisions&&scriptInstalled;return out;}
        out.actors+=r.stats.active;out.quiescing+=r.stats.active&&!r.stats.owned;out.denied+=r.stats.denied;out.scriptFenced+=r.stats.scriptFenced;out.permitted+=r.stats.permitted;out.idleHits+=r.stats.idleHits;out.attackDenied+=r.stats.attackDenied;out.conflicts+=r.stats.conflicts;}
    out.early=earlyDenied;out.ended=foreignEnded;
    out.active=out.actors!=0;out.owned=out.active&&!out.quiescing;return out;
}
// Behaviour-tree decision gates (idle override 2EF6F0, attack refusal). Retired
// for passive replicas: with spec+1F held at 0 the executor 32B880 never runs,
// so these BT nodes are never visited for them.
// They remain only for the host's own load-lease hold (the host stays the
// authority, its byte stays 1) and for [net] npc_passive_replicas=0.
bool NpcReplicaGateIdleOverride(uintptr_t node,uintptr_t body){if(NpcOwnershipHeld(body))return false;
    GateLock lock;BootstrapEnsure(body);auto* r=GateFind(body);if(!gateDecisions||!r||!GateRefresh(*r)||!IsIdleDebugBranch(gateBase,node,body,body,true,GateReadWord))return false;++r->stats.idleHits;return true;}
bool NpcReplicaGateAttackBlocked(uintptr_t body){if(NpcOwnershipHeld(body))return false;
    GateLock lock;BootstrapEnsure(body);auto* r=GateFind(body);if(!gateDecisions||!r||!GateRefresh(*r))return false;++r->stats.attackDenied;return true;}
void NpcReplicaGateForgetRequest(uintptr_t body,uintptr_t request){GateLock lock;if(auto* r=GateFind(body))if(r->ownRequest==request)r->ownRequest=r->ownControl=0;}
NpcReplicaGatePermit::NpcReplicaGatePermit(uintptr_t body,uint32_t id,uint32_t generation,uintptr_t request){previousBody_=gatePermit.body;previousRequest_=gatePermit.request;previousId_=gatePermit.id;previousGeneration_=gatePermit.generation;gatePermit={body,request,id,generation};}
NpcReplicaGatePermit::~NpcReplicaGatePermit(){gatePermit={previousBody_,previousRequest_,previousId_,previousGeneration_};}
bool NpcReplicaBootstrapBegin(const NpcReplicaBootstrapKey& key){
    BootstrapExecution execution;GateLock lock;
    if(!execution.section||!gateInstalled||!gateDecisions||!scriptInstalled||scriptQuarantined||!key.host||!key.hostNonce||!key.clientNonce||!key.sequence||!key.generation)return false;
    if(bootstrap.row.active)return bootstrap.key==key&&!bootstrap.row.failed;
    if(scriptPending)return false;
    // Existing nonprovisional owners require their normal cleanup first.
    for(auto& r:gateRecords)if(r.stats.active&&GateIdentity(r))return false;
    const auto generation=CharacterSpawnGeneration();
    if(key.generation!=generation&&key.generation!=generation+1)return false;
    bootstrap={};bootstrapFailure={};bootstrap.key=key;bootstrap.serial=++bootstrapSerial;bootstrap.beganAt=GetTickCount();
    // The host's own level begins like alone ([net] npc_host_runs): what its scripts tell a character in the first moment (an endless pose, a way to
    // go) was held back until the friend was in, and thrown away when that admission ended early, which every level change whose friend loads an
    // image does: the Joe of mission 7 left his machine.
    bootstrap.live=!key.client&&(key.generation==generation||Config::Get().npcHostRuns);
    bootstrap.row.active=true;bootstrap.row.generation=key.generation;
    bootstrap.row.state="bootstrap_waiting_load_generation";return true;
}
bool NpcReplicaBootstrapWorldReady(const NpcReplicaBootstrapKey& key){
    BootstrapExecution execution;if(!execution.section)return false;uint64_t serial=0;
    {GateLock lock;BootstrapRefresh();
        if(!bootstrap.row.active||bootstrap.row.failed||!(bootstrap.key==key)||CharacterSpawnGeneration()!=key.generation)return false;
        if(bootstrap.phaseStarted)return true;serial=bootstrap.serial;}
    // Native capture may take its own locks; never hold the decision mutex
    // across it. Recheck the immutable lease after the world receipt returns.
    if(!CheckpointWorldReady(key.generation))return false;
    GateLock lock;BootstrapRefresh();
    if(!bootstrap.row.active||bootstrap.row.failed||bootstrap.serial!=serial||!(bootstrap.key==key)||
       CharacterSpawnGeneration()!=key.generation)return false;
    if(!bootstrap.phaseStarted){bootstrap.phaseStarted=true;bootstrap.observedAt=GetTickCount();}
    BootstrapRefresh();return !bootstrap.row.failed;
}
NpcReplicaBootstrapSnapshot NpcReplicaBootstrapRead(){GateLock lock;BootstrapRefresh();auto row=bootstrap.row;
    row.worldReady=bootstrap.phaseStarted;row.beganAt=bootstrap.beganAt;row.firstActorAt=bootstrap.firstActorAt;
    row.worldReadyAt=bootstrap.observedAt;row.firstFailure=bootstrapFailure;
    row.scriptAvailable=scriptInstalled;row.scriptQuarantined=scriptQuarantined;row.scriptPending=scriptPending;
    row.scriptVisits=scriptVisits;row.scriptDeferred=scriptDeferred;row.scriptResumed=scriptResumed;
    row.scriptDiscarded=scriptDiscarded;row.scriptReleased=scriptReleased;row.scriptRefused=scriptRefused;row.scriptActor=scriptActor;return row;}
bool NpcReplicaBootstrapCommit(const NpcReplicaBootstrapKey& key){
    BootstrapExecution execution;if(!execution.section)return false;GateLock lock;BootstrapRefresh();
    if(!bootstrap.row.active||bootstrap.row.failed||!(bootstrap.key==key))return false;
    if(bootstrap.row.committed)return true;
    if(!bootstrap.row.ready)return false;
    if(!key.client){BootstrapReleaseProvisional();bootstrap.row.held=0;}
    bootstrap.row.committed=true;bootstrap.row.state=key.client?"bootstrap_transferred_to_replicas":"bootstrap_host_released";return true;
}
bool NpcReplicaBootstrapMatches(const NpcReplicaBootstrapKey& key){GateLock lock;return bootstrap.row.active&&bootstrap.key==key;}
bool NpcReplicaBootstrapRelease(const entity_path::Path& path){
    GateLock lock;
    if(!bootstrap.row.active||!bootstrap.key.client||bootstrap.row.committed||bootstrap.row.failed||!GatePath(path))return false;
    bool known=false;for(unsigned k=0;k<bootstrap.releasedCount;++k)known=known||GateSamePath(bootstrap.released[k],path);
    if(!known){if(bootstrap.releasedCount==std::size(bootstrap.released))return false;bootstrap.released[bootstrap.releasedCount++]=path;}
    for(auto& r:gateRecords)if(r.bootstrap==bootstrap.serial&&!r.adopted&&GateSamePath(r.actor.path,path)){
        r.stats.active=r.stats.owned=false;r.stats.state="bootstrap_released_not_streamed";r.bootstrap=0;r.ownRequest=r.ownControl=0;}
    BootstrapRefresh();return true;
}
bool NpcReplicaBootstrapClient(){
    // Only the loaded world of this lease: the previous world's NPCs are being
    // destroyed by the coordinated load and stay as they were.
    GateLock lock;return bootstrap.row.active&&bootstrap.key.client&&!bootstrap.row.failed&&
        bootstrap.key.generation==CharacterSpawnGeneration();
}
bool NpcReplicaBootstrapCancel(const NpcReplicaBootstrapKey& key){BootstrapExecution execution;
    if(!execution.section&&scriptPending)return false;
    {GateLock lock;if(bootstrap.row.active&&!(bootstrap.key==key))return false;
        BootstrapReleaseProvisional();
        if(bootstrap.serial)for(auto& r:gateRecords)if(r.bootstrap==bootstrap.serial){r.bootstrap=0;r.adopted=false;}
        bootstrap={};}
    if(execution.section)ScriptDrain(false);return !scriptPending&&!scriptQuarantined;
}
void NpcReplicaBootstrapReset(){BootstrapExecution execution;
    {GateLock lock;BootstrapReleaseProvisional();
        // A character made for a scene has no replica (its own script drives it), and closing the replica is what gives an actor back: without this
        // it was held for good, and the change of clothes that takes a space suit off waited 60 s for it and gave up (suit_off_host).
        for(auto& r:gateRecords)if(r.stats.active&&NpcCutsceneActor(r.actor.body)){
            r.stats.active=r.stats.owned=false;r.stats.state="released";r.ownRequest=r.ownControl=0;r.bootstrap=0;r.adopted=false;}
        if(bootstrap.serial)for(auto& r:gateRecords)if(r.bootstrap==bootstrap.serial){r.bootstrap=0;r.adopted=false;}
        bootstrap={};}
    if(execution.section)ScriptDrain(false);}
bool NpcCutsceneActor(uintptr_t body){return Config::Get().npcCutsceneActors&&GenericNpcBody(body)&&npc_cutscene::Actor(body,GateReadWord);}
void NpcReplicaBootstrapActorPhase(uintptr_t body){{GateLock lock;BootstrapEnsure(body);}GateEndForeign(body);}
void NpcReplicaBootstrapSetScriptHook(uintptr_t base,NpcReplicaScriptStart original){
    if(!base||(gateBase&&base!=gateBase)||!original)return;if(!gateBase)gateBase=base;
    if(GateWord(base+0xE34960+0x398)!=base+0x130280||GateWord(base+0xE34960+0x39C)!=base+0x130340||
       GateWord(base+0xE34960+0x3A0)!=base+0x14B210)return;
    scriptResolve=reinterpret_cast<ScriptResolve>(base+0x130340);scriptBody=reinterpret_cast<ScriptBody>(base+0x4B4810);
    scriptEntityAssign=reinterpret_cast<ScriptAssign>(base+0x673C0);scriptTriggerAssign=reinterpret_cast<ScriptAssign>(base+0xAA130);
    scriptOriginal=original;scriptInstalled=true;
}
bool NpcReplicaBootstrapScriptStart(void* self,void* handle,void* trigger,bool& result){
    if(!scriptInstalled)return false;BootstrapExecution execution;if(!execution.section)return false;
    {GateLock lock;bool owners=bootstrap.row.active&&!bootstrap.live&&bootstrap.key.generation==CharacterSpawnGeneration();
        for(const auto& r:gateRecords)owners=owners||r.stats.active;if(!owners&&!expectedCount)return false;}
    const auto allocation=GateWord(reinterpret_cast<uintptr_t>(handle));
    if(!handle||!trigger||!GateWord(reinterpret_cast<uintptr_t>(trigger))||!ScriptCommandExact(reinterpret_cast<uintptr_t>(self),allocation))return false;
    const auto body=ScriptSelectedBody(self,handle,trigger);if(!body)return false;
    DeferredScript pending;bool receiver=false;
    {GateLock lock;BootstrapEnsure(body);auto* row=GateFind(body);
        const bool ordinary=row&&!row->bootstrap&&GateIdentity(*row)&&GateLiving(*row);
        const bool primed=bootstrap.row.active&&bootstrap.key.generation==CharacterSpawnGeneration()&&ScriptAuthoredTarget(body);
        if(!ordinary&&!primed){
            if(!GateExpected(body))return false;
            result=false;++scriptVisits;++scriptDiscarded;++earlyDenied;return true;}   // the host's NPC, before its record exists
        if((ordinary||bootstrap.key.client)&&NpcCutsceneActor(body)){
            static uint32_t told=0;if(told<16){++told;AIMP_INFO("npc script: %08X/%08X has no steering (executor %08X): its own script runs here",
                GateWord(body+0x54),GateWord(body+0x58),GateWord(body+0x34D8));}
            return false;}
        result=false;++scriptVisits;
        if(ordinary){scriptActor=row->actor;++scriptDiscarded;return true;}
        if(!ScriptTarget(body,pending.pin.actor)){
            ++scriptRefused;BootstrapFail("bootstrap_script_target_not_initialized");return true;}
        scriptActor=pending.pin.actor;
        // Exact authored target recognition precedes full decision ownership.
        // Missing local-player/physics readiness must never grant its start.
        if(bootstrap.row.failed){++scriptRefused;return true;}
        receiver=bootstrap.key.client;
        if(receiver){++scriptDiscarded;return true;}
        if(bootstrap.row.committed)return false;
        pending.key=bootstrap.key;pending.pin.profile=GateWord(body+0x64);pending.pin.pairA=GateWord(body+0x54);
        pending.pin.pairB=GateWord(body+0x58);pending.pin.link=GateWord(body+0x7C8);
    }
    for(const auto& row:deferredScripts)if(row.used&&row.key==pending.key&&row.handle==allocation&&
        row.trigger==GateWord(reinterpret_cast<uintptr_t>(trigger))&&row.pin.actor.body==body){result=true;return true;}
    auto* slot=static_cast<DeferredScript*>(nullptr);for(auto& row:deferredScripts)if(!row.used){slot=&row;break;}
    if(!slot){++scriptRefused;GateLock lock;BootstrapFail("bootstrap_script_queue_overflow");return true;}
    pending.manager=execution.manager;pending.entity=GateWord(allocation+12);pending.queuedAt=GetTickCount();
    scriptEntityAssign(&pending.handle,handle);scriptTriggerAssign(&pending.trigger,trigger);
    pending.used=true;*slot=pending;++scriptPending;
    if(pending.handle!=allocation||pending.trigger!=GateWord(reinterpret_cast<uintptr_t>(trigger))){
        ++scriptRefused;slot->quarantined=true;ScriptFault("bootstrap_script_native_reference_failed");return true;}
    ++scriptDeferred;result=true;return true;
}
void NpcReplicaBootstrapScriptPhase(uintptr_t base,void* manager,unsigned mode){
    if(!scriptInstalled||base!=gateBase||mode==1||mode==2)return;BootstrapExecution execution;
    if(!execution.section||execution.manager!=reinterpret_cast<uintptr_t>(manager))return;ScriptDrain(true);
}
void NpcReplicaScriptsForget(){
    BootstrapExecution execution;if(!execution.section)return;
    {GateLock lock;if(bootstrap.row.active)return;}          // a friend is being admitted
    ScriptDrain(false);unsigned held=0;
    for(auto& row:deferredScripts)if(row.used){++held;row={};}   // its handle and trigger are of another world, or were refused: one reference each, leaked
    scriptPending=0;const bool latched=scriptQuarantined.exchange(false);
    if(held||latched)AIMP_WARN("npc script: %u held starts of the last session are forgotten",held);
}
void NpcReplicaScriptsTwinQuarantine(){scriptQuarantined=true;}
bool NpcReplicaScriptsQuarantined(){return scriptQuarantined;}
bool NpcReplicaBootstrapScriptsIdle(){return !scriptPending&&!scriptQuarantined;}
}
