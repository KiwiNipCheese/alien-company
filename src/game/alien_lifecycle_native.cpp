#include "game/alien_lifecycle_native.h"
#include "game/alien_lifecycle_policy.h"
#include "game/alien_replica_native.h"
#include "game/authored_alien_policy.h"
#include "game/character_spawn.h"
#include "game/npc_paired_native.h"
#include "game/npc_pose_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/alien_activity_descriptor.h"
#include "game/npc_native_action.h"
#include "core/hooks.h"
#include "net/session_timeouts.h"
#include <windows.h>
#include <cstring>
#include <limits>
#include <cmath>

namespace aimp { namespace {
uintptr_t image=0;bool installed=false,attempted=false;
SRWLOCK stateLock=SRWLOCK_INIT;
// Was 15 s: the host's Alien bootstrap (also the agreed "no Alien" in
// TECH_COMMS) timed out during a slow initial admission.
constexpr uint32_t TransactionMs=session_timeouts::kBootstrapReadyMs,PrimeMs=135000;
struct State {
    AlienLifecycleNativeSnapshot view;
    AlienReplicaOwnerBinding binding;
    uintptr_t manager=0,pool=0;
    uint32_t parent=0,spawnIncarnation=0;
    bool desired=false,spawnIssued=false,despawnIssued=false,reset=false,factoryActive=false;
    AlienReplicaBirth birth;
    NpcPositionActor birthActor,spawnActor;
    // Native3EE330 publishes this body before4008C0 creates its controller.
    // Zero physical here is an incomplete factory receipt, never an owner.
    NpcPositionActor factoryActor;
    uintptr_t factoryProfile=0,factoryExecutor=0,factoryLink=0,factoryManager=0;
    uint64_t factoryRevision=0;
    bool factoryPlacement=false;
    DWORD primedAt=0,startedAt=0;
};
State state;
struct SpawnPermit {uint32_t generation=0,entity=0,allocation=0;};
thread_local SpawnPermit spawnPermit;
using CreateAuthored=uintptr_t(__thiscall*)(void*,const void*);
CreateAuthored originalCreateAuthored=nullptr;
struct BirthFactoryPermit {
    uintptr_t manager=0,descriptor=0;
    uint64_t revision=0;
    uint32_t incarnation=0,generation=0,id=0;
    npc_position::Epoch epoch;
    uintptr_t entity=0,allocation=0,parent=0,cathode=0,pool=0;
    bool returned=false,placement=false;
};
thread_local BirthFactoryPermit birthFactoryPermit;
bool Copy(uintptr_t at,void* out,size_t bytes){
    if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),bytes);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v);return v;}
struct Execution {
    CRITICAL_SECTION* section=nullptr;
    Execution(){
        if(!image)return;const auto manager=Word(image+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(candidate);
        if(Word(image+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}section=candidate;
    }
    ~Execution(){if(section)LeaveCriticalSection(section);}
};
State ReadState(){AcquireSRWLockShared(&stateLock);auto value=state;ReleaseSRWLockShared(&stateLock);return value;}
void Publish(const State& value){AcquireSRWLockExclusive(&stateLock);state=value;ReleaseSRWLockExclusive(&stateLock);}
void Fail(State& s,const char* reason){s.view.failed=true;s.view.pending=false;s.view.reason=reason;Publish(s);}
bool Bind(npc_position_native::LogicalBinding& out){
    entity_path::Path path;const auto& c=authored_alien::Candidate();
    return npc_position_native::Bind(image,c.leaf,c.parent,&c,1,Read,path,&out);
}
enum class Retirement { Gone,Present,Replaced,Unreadable };
Retirement Retired(const NpcPositionActor& actor);
// The native action serial is only a byte. Observe construction, including
// unobserved intermediate actions, so 256 transitions cannot alias a sample.
// No journal lock crosses a native original or descriptor resolution.
SRWLOCK actionLock=SRWLOCK_INIT;
struct ActionToken {uintptr_t action=0;uint32_t revision=0;uint8_t type=0,serial=0;};
struct ActionJournal {
    NpcPositionActor actor;
    ActionToken tokens[16]{};
    uint32_t revision=0;
    uintptr_t current=0;
    unsigned active=0;
    bool failed=false;
    uint32_t rejected=0,lastType=0;
    const char* reason="not_enrolled";
} actionJournal;
unsigned constructorsActive=0;
using ActionConstructor=uintptr_t(__thiscall*)(void*,uint32_t,void*,void*);
using AnimationConstructor=uintptr_t(__thiscall*)(void*,const void*,uint32_t);
ActionConstructor originalActionConstructor=nullptr;
AnimationConstructor originalAnimationConstructor=nullptr;
using Action0=uintptr_t(__thiscall*)(void*);
using Action1=uintptr_t(__thiscall*)(void*,uint32_t);
using Action2=uintptr_t(__thiscall*)(void*,uint32_t,uint32_t);
using Action3=uintptr_t(__thiscall*)(void*,uint32_t,uint32_t,uint32_t);
Action0 originalIdleConstructor=nullptr,originalMove55Transition=nullptr,originalMove56Transition=nullptr;
Action0 originalWait3Transition=nullptr,originalSpecial16Transition=nullptr;
Action1 originalMove59Constructor=nullptr;
Action2 originalMove57Transition=nullptr;
Action3 originalPaired78Constructor=nullptr;
bool CoveredAction(uint8_t type){
    // Inlined constructors do not all call24F6A0. These families have complete
    // entry/return observers in this batch; unknown families cannot be enrolled
    // from a wrapping byte counter, even when their packet shape is valid.
    return type==1||type==3||type==16||type==18||type==55||type==56||type==57||type==59||
        type==75||type==76||type==77||type==78;
}
uintptr_t ActionVtable(uint8_t type){switch(type){
    case 1:return image+0xEAD858;case 3:return image+0xEABA40;case 16:return image+0xEADC18;
    case 18:return image+0xEADB58;case 55:return image+0xEABE00;case 56:return image+0xEABF80;
    case 57:return image+0xEAC040;case 59:return image+0xEABEC0;case 75:return image+0xDBB2A0;
    case 76:return image+0xDBB360;case 77:return image+0xDBB1B8;case 78:return image+0xEAE5D0;
    default:return 0;}}
uintptr_t ConstructorEnter(uintptr_t action){
    AcquireSRWLockExclusive(&actionLock);++constructorsActive;
    const auto owner=Word(action+4);if(owner&&actionJournal.actor.body==owner)++actionJournal.active;
    ReleaseSRWLockExclusive(&actionLock);return owner;
}
void ConstructorLeave(uintptr_t action,uintptr_t owner,uint32_t type){
    AcquireSRWLockExclusive(&actionLock);
    auto& j=actionJournal;
    if(j.actor.body&&owner==j.actor.body){
        if(j.active)--j.active;else j.failed=true;
        uint8_t nativeType=0,serial=0;
        if(j.failed||j.actor.generation!=CharacterSpawnGeneration()||j.revision==UINT32_MAX||Word(owner+0x50)!=j.actor.id||Word(action+4)!=owner||
           !Copy(action+0x1A,&nativeType,1)||(type!=UINT32_MAX&&nativeType!=type)||!Copy(action+0x19,&serial,1))j.failed=true;
        else{
            ActionToken* slot=nullptr;
            for(auto& row:j.tokens)if(row.action==action){slot=&row;break;}
            if(!slot)for(auto& row:j.tokens)if(!row.action){slot=&row;break;}
            if(!slot)for(auto& row:j.tokens)if(row.action!=j.current&&(!slot||row.revision<slot->revision))slot=&row;
            if(!slot)j.failed=true;else *slot={action,++j.revision,nativeType,serial};
        }
    }
    --constructorsActive;ReleaseSRWLockExclusive(&actionLock);
}
uintptr_t __fastcall ObserveActionConstructor(void* self,void*,uint32_t type,void* data,void* auxiliary){
    const auto action=reinterpret_cast<uintptr_t>(self),owner=ConstructorEnter(action);
    const auto result=originalActionConstructor(self,type,data,auxiliary);
    ConstructorLeave(action,owner,type);return result;
}
uintptr_t __fastcall ObserveAnimationConstructor(void* self,void*,const void* descriptor,uint32_t extra){
    const auto action=reinterpret_cast<uintptr_t>(self),owner=ConstructorEnter(action);
    const auto result=originalAnimationConstructor(self,descriptor,extra);
    AlienActivityDescriptorObserved(image,action,descriptor,extra);
    NpcNativeActionObserved(image,action,descriptor,extra);   // generic path: host vent 18 capture (NAC1)
    ConstructorLeave(action,owner,18);return result;
}
uintptr_t ObserveTransition0(void* self,Action0 original){
    const auto action=reinterpret_cast<uintptr_t>(self),owner=ConstructorEnter(action);
    const auto result=original(self);ConstructorLeave(action,owner,UINT32_MAX);return result;
}
uintptr_t __fastcall ObserveIdleConstructor(void* self,void*){return ObserveTransition0(self,originalIdleConstructor);}
uintptr_t __fastcall ObserveMove55Transition(void* self,void*){return ObserveTransition0(self,originalMove55Transition);}
uintptr_t __fastcall ObserveMove56Transition(void* self,void*){return ObserveTransition0(self,originalMove56Transition);}
uintptr_t __fastcall ObserveWait3Transition(void* self,void*){return ObserveTransition0(self,originalWait3Transition);}
uintptr_t __fastcall ObserveSpecial16Transition(void* self,void*){return ObserveTransition0(self,originalSpecial16Transition);}
uintptr_t __fastcall ObserveMove59Constructor(void* self,void*,uint32_t argument){
    const auto action=reinterpret_cast<uintptr_t>(self),owner=ConstructorEnter(action);
    const auto result=originalMove59Constructor(self,argument);ConstructorLeave(action,owner,59);return result;
}
uintptr_t __fastcall ObserveMove57Transition(void* self,void*,uint32_t argument,uint32_t other){
    const auto action=reinterpret_cast<uintptr_t>(self),owner=ConstructorEnter(action);
    const auto result=originalMove57Transition(self,argument,other);ConstructorLeave(action,owner,UINT32_MAX);return result;
}
uintptr_t __fastcall ObservePaired78Constructor(void* self,void*,uint32_t a,uint32_t b,uint32_t c){
    const auto action=reinterpret_cast<uintptr_t>(self),owner=ConstructorEnter(action);
    const auto result=originalPaired78Constructor(self,a,b,c);ConstructorLeave(action,owner,78);return result;
}
bool CaptureActivity(const NpcPositionActor& actor,uint32_t sampled,alien_activity::Sample& out){
    out={};AcquireSRWLockExclusive(&actionLock);
    auto& j=actionJournal;bool okay=false;
    const auto action=Word(actor.body+0x36C);uint8_t type=0,serial=0,hidden[2]{};
    j.reason="native_activity_constructor_or_identity_pending";
    if(!constructorsActive&&action&&Word(action+4)==actor.body&&Copy(action+0x1A,&type,1)&&
       CoveredAction(type)&&Word(action)==ActionVtable(type)&&Copy(action+0x19,&serial,1)&&
       Copy(actor.body+0x2D9,hidden,2)&&hidden[0]<=1&&hidden[1]<=1){
        const bool same=j.actor.body==actor.body&&j.actor.id==actor.id&&j.actor.entry==actor.entry&&
            j.actor.physical==actor.physical&&j.actor.generation==actor.generation&&
            npc_position_native::SamePath(j.actor.path,actor.path);
        if(!same){j={};j.actor=actor;j.revision=1;j.tokens[0]={action,1,type,serial};}
        if(!j.failed){
            const ActionToken* token=nullptr;for(const auto& row:j.tokens)if(row.action==action){token=&row;break;}
            if(token&&token->type==type&&token->serial==serial){
                out={sampled,type,hidden[0]!=0,hidden[1]!=0,type==77&&Word(action)==image+0xDBB1B8,token->revision};
                okay=true;
                if(type==75||type==76)okay=Word(action)==image+(type==75?0xDBB2A0:0xDBB360)&&Copy(action+0x44,out.target,12);
                if(okay&&type==76)okay=Read(action+0x50,&out.speedIndex);
                j.current=action;
            }
        }
    }
    j.lastType=type;if(!okay){++j.rejected;if(!constructorsActive&&!CoveredAction(type))j.reason="native_action_constructor_family_unsupported";
        else if(j.failed)j.reason="native_action_constructor_journal_failed";}
    ReleaseSRWLockExclusive(&actionLock);
    if(okay&&type==18)okay=AlienActivityDescriptorCapture(actor,out.descriptor);
    if(okay){AcquireSRWLockShared(&actionLock);
        okay=!constructorsActive&&!j.failed&&j.actor.body==actor.body&&j.actor.id==actor.id&&
            j.actor.generation==actor.generation&&Word(actor.body+0x36C)==action;
        const ActionToken* token=nullptr;for(const auto& row:j.tokens)if(row.action==action){token=&row;break;}
        okay=okay&&token&&token->revision==out.actionRevision&&token->type==type&&token->serial==serial;
        ReleaseSRWLockShared(&actionLock);}
    okay=okay&&alien_activity::Valid(out);AcquireSRWLockExclusive(&actionLock);
    if(okay)j.reason="native_action_construction_captured";
    else if(type==18)j.reason="native_animation_descriptor_or_incarnation_unproven";
    ReleaseSRWLockExclusive(&actionLock);return okay;
}
bool SourceBackstageRequest(uintptr_t body,const alien_activity::Sample& activity){
    if(!alien_activity::Targeted(activity)||!activity.hiddenBody||!activity.hiddenMode)return false;
    const auto manager=body+0x2CD0,sentinel=Word(manager+4),head=Word(sentinel);
    if(!Word(manager+8)||!sentinel||!head||head==sentinel)return false;
    const auto request=Word(head+8),control=Word(head+12);uint8_t active=0,flag20=0,interrupt=0,backstage=0;
    return request&&request==control+12&&Word(control)==image+0xEC23C0&&Word(control+4)>0&&
        Word(request)==image+0xEB198C&&Word(request+0x10)==5&&Word(request+0x14)==manager&&
        Word(request+0xC)==2&&Word(request+0x1C)==activity.actionType&&
        Copy(request+0x18,&active,1)&&active==1&&Copy(request+0x20,&flag20,1)&&!flag20&&
        Copy(request+0x21,&interrupt,1)&&interrupt==(activity.actionType==76?1:0)&&
        Copy(request+0x22,&backstage,1)&&backstage==1;
}
bool Raw(AlienLifecycleCapture& out,bool motion=true){
    out={};out.generation=CharacterSpawnGeneration();npc_position_native::LogicalBinding logical;
    if(!out.generation||!Bind(logical))return false;
    out.logical=true;out.entity=logical.entity;out.allocation=logical.allocation;
    uint32_t cached=0,body=0;
    if(!Read(out.entity+4,&out.flags)||!Read(out.entity+0xF0,&out.lifecycle)||!Read(out.entity+0xD4,&out.request)||
       !Read(out.entity+0xE4,&cached)||!Read(out.entity+0xE8,&out.tag))return false;
    NpcPositionActor cachedIdentity;cachedIdentity.body=cached;cachedIdentity.id=out.tag;
    const bool gone=cached&&out.tag&&!out.request&&!(out.flags&2)&&out.lifecycle==5&&Retired(cachedIdentity)==Retirement::Gone;
    // After native teardown the cache may retain a freed allocation. An exact
    // registry-absence + logical teardown receipt avoids dereferencing it.
    if(!gone&&!authored_alien::ResolveBodyCache(cached,out.tag,Read,body))return false;
    if(body){
        // A cache pointer is not a native actor receipt. OwnerCapture proves
        // the full authored path, registry uniqueness, executor and physics.
        uint32_t modeBefore=0;
        if(!Read(body+0x2CF0,&modeBefore))return false;
        if(!AlienReplicaOwnerCapture(out.actor)){out.pending=true;return true;}
        if(out.actor.body!=body||out.actor.id!=out.tag||out.actor.id!=out.request)return false;
        // Mode and root/physics share this exact CATHODE capture. A later
        // cached pose must not supply the mode for a fresh raw motion sample.
        if(!Read(body+0x2CF0,&out.sourceMode)||out.sourceMode!=modeBefore)return false;
        // Lifecycle retirement still owns this exact authored/registered body
        // while its type5 request is draining. Source packet capture remains
        // strict; absence of a motion request is not loss of actor identity.
        if(!motion){out.present=true;return true;}
        out.sampledMs=GetTickCount();
        if(!CaptureActivity(out.actor,out.sampledMs,out.activity))return false;
        if(out.sourceMode==5&&!SourceBackstageRequest(body,out.activity))return false;
        if(Word(body+0x2CF0)!=out.sourceMode)return false;
        // The root and completed native command cursor are captured under the
        // same CATHODE section. The wire preserves this exact sequence/segment;
        // a later command cannot be substituted by the publishing thread.
        out.driveAvailable=AlienReplicaNativeCaptureDriveAtRoot(out.actor,out.drive,&out.driveFailed);
        out.present=true;
    }else out.pending=out.request||(out.flags&2)||(out.lifecycle!=5&&out.lifecycle!=6);
    return true;
}
bool PinLogical(State& s,const AlienLifecycleCapture& c){
    const auto manager=Word(image+0x134EF40),pool=Word(image+0x134EF3C);
    if(c.generation!=s.view.generation||!manager||!pool||!Word(pool+4))return false;
    if(s.view.entity)return s.view.entity==c.entity&&s.view.allocation==c.allocation&&s.manager==manager&&s.pool==pool&&s.parent==Word(c.entity+8);
    s.view.entity=c.entity;s.view.allocation=c.allocation;s.manager=manager;s.pool=pool;s.parent=Word(c.entity+8);
    return s.parent!=0;
}
bool SameActor(const NpcPositionActor& a,const NpcPositionActor& b){
    return a.body==b.body&&a.id==b.id&&a.entry==b.entry&&a.physical==b.physical&&a.generation==b.generation&&
        npc_position_native::SamePath(a.path,b.path);
}
bool FactoryIdentity(const State& s){
    const auto& a=s.factoryActor;
    if(!a.body||!a.id||!a.entry||a.generation!=s.view.generation||a.generation!=CharacterSpawnGeneration()||
       !s.spawnIssued||!s.spawnIncarnation||Word(image+0x134EF40)!=s.manager||Word(image+0x134EF3C)!=s.pool||
       Word(Word(image+0x12F0C88)+8)!=s.factoryManager||Word(a.entry)!=a.body)return false;
    npc_position_native::LogicalBinding logical;
    if(!Bind(logical)||logical.entity!=s.view.entity||logical.allocation!=s.view.allocation||
       Word(logical.entity+8)!=s.parent||Word(logical.entity+0xD4)!=a.id||
       Word(a.body)!=image+0xEF5D80||Word(a.body+0x50)!=a.id||
       Word(a.body+0x54)!=authored_alien::Candidate().leaf||Word(a.body+0x58)!=authored_alien::Candidate().parent||
       Word(a.body+0x64)!=s.factoryProfile||Word(s.factoryProfile+4)!=1||
       Word(a.body+0x34D8)!=s.factoryExecutor||Word(s.factoryExecutor)!=image+0xEEDF24||
       Word(s.factoryExecutor+12)!=a.body||Word(s.factoryExecutor+16)!=a.id||
       Word(a.body+0x7C8)!=s.factoryLink||!s.factoryLink||Word(a.body+0x2CD0)!=a.body)return false;
    unsigned bodies=0,ids=0;
    for(unsigned i=0;i<18;++i){const auto body=Word(image+0x1307A48+i*0xB0);
        bodies+=body==a.body;if(body)ids+=Word(body+0x50)==a.id;}
    return bodies==1&&ids==1;
}
void BirthRefused(State& s,const char* reason){
    // Keep the normal lifecycle drain usable: an unaccepted birth is a
    // channel failure, not proof that the original native body disappeared.
    if(!s.view.birthFailed){s.view.birthFailed=true;s.view.birthReason=reason;}Publish(s);
}
bool FinalizeFactoryActor(State& s){
    if(!s.view.creationReturned||!s.factoryActor.body)return false;
    if(s.spawnActor.body)return true;
    if(!FactoryIdentity(s)){BirthRefused(s,"native_birth_factory_identity_changed_before_physics");return false;}
    NpcPositionActor actor;
    // Native4008C0 ->3FEEE0 creates entry+C / wrapper+10 after3D0470.
    // A first scheduler may precede that phase. No retry renews the factory
    // source lease or lifecycle deadline, and no absent physics is an ACK.
    uint8_t initialized=0;
    if(!Copy(s.factoryActor.entry+0xA8,&initialized,1)||initialized!=1||
       !AlienReplicaOwnerCaptureBody(s.factoryActor.body,actor)){
        s.view.reason="awaiting_native_factory_physics";Publish(s);return false;
    }
    if(actor.body!=s.factoryActor.body||actor.id!=s.factoryActor.id||actor.entry!=s.factoryActor.entry||
       actor.generation!=s.factoryActor.generation||!npc_position_native::SamePath(actor.path,s.factoryActor.path)){
        BirthRefused(s,"native_birth_factory_actor_replaced_before_physics");return false;
    }
    s.spawnActor=actor;s.view.creationPhysicalReady=true;
    if(s.factoryPlacement&&!s.reset&&s.view.admitted&&s.desired&&s.view.revision==s.factoryRevision&&
       s.view.incarnation==s.spawnIncarnation&&s.view.birthClaimed&&s.view.birthId==actor.id&&!s.view.birthFailed){
        s.birthActor=actor;s.birth.factoryBody=actor.body;
        std::memcpy(s.birth.factoryRoot,s.factoryActor.root,12);std::memcpy(s.birth.factoryPhysics,actor.physics,12);
        s.view.birthReturned=true;s.view.birthBody=uint32_t(actor.body);
        std::memcpy(s.view.birthRoot,s.factoryActor.root,12);std::memcpy(s.view.birthPhysics,actor.physics,12);
        s.view.birthReason="native_factory_physics_ready";
    }
    Publish(s);return true;
}
uintptr_t __fastcall ObserveAuthoredCreate(void* manager,void*,const void* request){
    auto s=ReadState();alignas(16) uint8_t copy[0xF0]{};
    const auto address=reinterpret_cast<uintptr_t>(request);
    if(!s.view.primed||s.view.authority==s.view.self||!s.spawnIssued||s.factoryActor.body||s.factoryActive||
       !Copy(address,copy,sizeof(copy))||Word(address+0x28)!=authored_alien::Candidate().leaf||
       Word(address+0x2C)!=authored_alien::Candidate().parent)
        return originalCreateAuthored(manager,request);
    const auto expectedEpoch=s.view.epoch;
    const auto expectedGeneration=s.view.generation,expectedIncarnation=s.spawnIncarnation;
    Execution execution;
    s=ReadState();npc_position_native::LogicalBinding logical;
    if(s.view.epoch!=expectedEpoch||s.view.generation!=expectedGeneration||
       s.spawnIncarnation!=expectedIncarnation)return originalCreateAuthored(manager,request);
    const auto characterManager=Word(Word(image+0x12F0C88)+8);
    const bool copied=Copy(address,copy,sizeof(copy));uint32_t id=0,handle=0,key[2]{};
    if(copied){std::memcpy(&id,copy,4);std::memcpy(&handle,copy+0xC,4);std::memcpy(key,copy+0x28,8);}
    const auto now=GetTickCount();
    const char* identityRefusal=!execution.section?"native_birth_factory_execution_unavailable":
        !copied?"native_birth_factory_request_unreadable":
        !s.spawnIssued||s.spawnActor.body||s.factoryActive?"native_birth_factory_operation_changed":
        key[0]!=authored_alien::Candidate().leaf||key[1]!=authored_alien::Candidate().parent?"native_birth_factory_pair_changed":
        s.view.generation!=CharacterSpawnGeneration()||!s.spawnIncarnation?"native_birth_factory_generation_changed":
        s.manager!=Word(image+0x134EF40)||s.pool!=Word(image+0x134EF3C)||!Word(s.pool+4)?"native_birth_factory_world_changed":
        !characterManager||reinterpret_cast<uintptr_t>(manager)!=characterManager+4?"native_birth_factory_manager_changed":
        !Bind(logical)||logical.entity!=s.view.entity||logical.allocation!=s.view.allocation||Word(logical.entity+8)!=s.parent?"native_birth_factory_authored_identity_changed":
        !id||Word(logical.entity+0xD4)!=id?"native_birth_factory_request_id_changed":nullptr;
    if(identityRefusal){BirthRefused(s,identityRefusal);return originalCreateAuthored(manager,request);}
    // Native3B7A10 treats+C/+10 as an optional external graph selector.
    // The authored Alien uses zero and lets the factory create its private
    // TemporaryEntity. Species is the DWORD at+30, copied to profile+4.
    uint32_t kind=0;std::memcpy(&kind,copy+0x30,4);
    const bool current=s.view.admitted&&!s.reset&&!s.view.failed&&!s.view.birthFailed&&s.desired&&
        s.spawnIncarnation==s.view.incarnation;
    const char* refusal=!current?"native_birth_intent_revoked":
        handle||copy[0x10]||kind!=1||copy[0x4C]||std::memcmp(copy+0xA4,"ALIEN\0",6)?"native_birth_factory_descriptor_unsupported":
        !s.view.birthQueued||s.view.birthClaimed||!s.birth.source.yawValid?"native_birth_source_not_admitted":
        uint32_t(now-s.birth.receivedAt)>250?"native_birth_source_lease_expired":nullptr;
    const bool placement=refusal==nullptr;
    if(refusal&&current)BirthRefused(s,refusal);
    // 371DE0 reads+50 with MOVAPS and copies it into the persistent native
    // profile before3D0470. Preserve W/padding, assets, flags and identity.
    if(placement){
        std::memcpy(copy+0x50,s.birth.source.root,12);std::memcpy(copy+0x60,&s.birth.source.yaw,4);
        s.birth.factoryAt=now;s.birth.factoryId=id;s.birth.factoryGeneration=s.view.generation;
        s.view.birthClaimed=true;s.view.birthFactoryAt=now;s.view.birthId=id;s.view.birthReason="native_factory_initial_pose_claimed";
    }
    // An accepted native spawn operation owns its exact original return even
    // if placement is refused or the desired lifetime is revoked mid-call.
    // Reentrant native trigger visits must wait until that return is pinned.
    s.factoryActive=true;
    Publish(s);
    const auto prior=birthFactoryPermit;
    const void* nativeRequest=placement?copy:request;
    birthFactoryPermit={};birthFactoryPermit.manager=characterManager;birthFactoryPermit.descriptor=reinterpret_cast<uintptr_t>(nativeRequest);
    birthFactoryPermit.revision=s.view.revision;birthFactoryPermit.incarnation=s.spawnIncarnation;
    birthFactoryPermit.generation=s.view.generation;birthFactoryPermit.id=id;birthFactoryPermit.epoch=s.view.epoch;
    birthFactoryPermit.entity=s.view.entity;birthFactoryPermit.allocation=s.view.allocation;birthFactoryPermit.parent=s.parent;
    birthFactoryPermit.cathode=s.manager;birthFactoryPermit.pool=s.pool;birthFactoryPermit.placement=placement;
    const auto claim=birthFactoryPermit;
    const auto result=originalCreateAuthored(manager,nativeRequest);
    const bool returned=birthFactoryPermit.returned;birthFactoryPermit=prior;
    s=ReadState();
    if(s.view.epoch==claim.epoch&&s.spawnIncarnation==claim.incarnation&&s.view.generation==claim.generation&&
       s.view.generation==CharacterSpawnGeneration()&&s.view.entity==claim.entity&&s.view.allocation==claim.allocation){
        s.factoryActive=false;Publish(s);
        if(!returned)BirthRefused(s,"native_birth_factory_original_return_missing");
        else if(s.factoryActor.body)AlienLifecycleNativeBirthActorPhase(s.factoryActor.body);
    }
    return result;
}
// No dereference of the retired pointer. Only current native registry entries
// are inspected; recycling either the address or native id is a hard failure.
Retirement Retired(const NpcPositionActor& actor){
    bool present=false;
    for(unsigned i=0;i<18;++i){uint32_t body=0,id=0;
        if(!Read(image+0x1307A48+i*0xB0,&body))return Retirement::Unreadable;
        if(!body)continue;if(!Read(body+0x50,&id))return Retirement::Unreadable;
        if(body==actor.body||id==actor.id){if(body!=actor.body||id!=actor.id)return Retirement::Replaced;present=true;}
    }
    return present?Retirement::Present:Retirement::Gone;
}
bool Available(){return installed&&AlienReplicaOwnerRead().available;}
void DrainMotion(const State& s){
    NpcPoseResetAlien();
    PlayerHidingKillNativeClear();
    if(s.binding.actor.body)NpcPairedNativeRemove(s.binding.actor.path);
    AlienReplicaNativeReset();
}
bool MotionQuiet(const State& s){
    return PlayerHidingKillNativeRetireReady()&&!AlienReplicaNativeBusy()&&
        (!s.binding.actor.body||!NpcPairedNativeOwned(s.binding.actor));
}
bool Adopt(State& s,const AlienLifecycleCapture& c,uint32_t incarnation){
    if(!c.present||!AlienReplicaOwnerPrime(s.view.authority,s.view.self,s.view.epoch,s.view.generation,incarnation))return false;
    AlienReplicaOwnerActorPhase(c.actor.body);
    AlienReplicaOwnerBinding binding;binding.authority=s.view.authority;binding.self=s.view.self;binding.epoch=s.view.epoch;
    binding.incarnation=incarnation;binding.actor=c.actor;
    if(!AlienReplicaOwnerMatches(binding))return false;
    s.binding=binding;s.view.body=static_cast<uint32_t>(c.actor.body);s.view.id=c.actor.id;s.view.tag=c.tag;
    s.view.present=true;s.view.registered=true;return true;
}
bool QueueDespawn(State& s){
    if(!s.binding.actor.body||!AlienReplicaOwnerIdentity(s.binding,true))return false;
    const auto queued=AlienReplicaOwnerRead().lifecycleQueuedRevision;
    if(queued==std::numeric_limits<uint64_t>::max())return false;
    const uint64_t revision=s.view.revision>queued?s.view.revision:queued+1;
    AlienReplicaLifecyclePermit permit(s.binding,revision);if(!permit.Active())return false;
    // Native ActionDespawn2C7480 supplies the actor's exact logical pair twice.
    // Character91E90 dispatches61 to the pinned graph's self-despawn link;
    // 92710/BE020 own flag, population and native body destruction.
    uint32_t pair[]{authored_alien::Candidate().leaf,authored_alien::Candidate().parent};
    using Event=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,double);
    s.despawnIssued=true;++s.view.despawnCalls;s.view.reason="native_despawn_queued";Publish(s);
    reinterpret_cast<Event>(image+0x530640)(reinterpret_cast<void*>(s.manager),pair,pair,0x100061,0,0,0.0);
    return AlienReplicaOwnerRead().lifecycleQueuedRevision==revision;
}
bool Spawn(State& s,AuthoredAssignFn assignHandle,AuthoredAssignFn assignTrigger,AuthoredCallbackFn callback,const AlienLifecycleCapture& c){
    const auto expectedEpoch=s.view.epoch;const auto expectedRevision=s.view.revision;
    const auto expectedGeneration=s.view.generation,expectedIncarnation=s.view.incarnation;
    uint32_t required=0,forbidden=0;
    if(!Read(image+0x134F7C4,&required)||!Read(image+0x134F7C8,&forbidden)||
       authored_alien::Refusal(c.flags,c.lifecycle,c.request,0,required,forbidden)||
       Word(c.entity+0x14)!=image+0xDD0540||!s.view.incarnation||
       !AlienReplicaOwnerPrime(s.view.authority,s.view.self,s.view.epoch,s.view.generation,s.view.incarnation))return false;
    unsigned handle=0,trigger=0,empty=0,allocation=c.allocation;
    assignHandle(&handle,&allocation);callback(reinterpret_cast<void*>(s.manager),&trigger,&handle,0x4000000,0,nullptr);
    s=ReadState();
    if(s.view.epoch!=expectedEpoch||s.view.revision!=expectedRevision||s.view.generation!=expectedGeneration||
       s.view.incarnation!=expectedIncarnation||s.reset||s.view.failed||!s.desired||s.spawnIssued){
        if(trigger)assignTrigger(&trigger,&empty);assignHandle(&handle,&empty);s=ReadState();return true;
    }
    bool accepted=false;
    if(trigger){
        const auto prior=spawnPermit;spawnPermit={s.view.generation,c.entity,c.allocation};
        s.view.creationReturned=s.view.creationPhysicalReady=false;s.view.creationBody=s.view.creationId=s.view.creationGraph=0;
        s.factoryActor={};s.factoryProfile=s.factoryExecutor=s.factoryLink=s.factoryManager=0;s.factoryRevision=0;s.factoryPlacement=false;
        s.spawnIssued=true;s.spawnIncarnation=s.view.incarnation;++s.view.spawnCalls;s.view.reason="native_spawn_requested";Publish(s);
        using Native=unsigned(__thiscall*)(void*,void*,void*);
        accepted=(reinterpret_cast<Native>(image+0x5389C0)(reinterpret_cast<void*>(c.entity+4),&handle,&trigger)&255)!=0;
        spawnPermit=prior;assignTrigger(&trigger,&empty);
    }
    assignHandle(&handle,&empty);
    // Every native call above can reenter lifecycle callbacks. Keep their
    // original-return receipts/revocations, never the pre-dispatch snapshot.
    s=ReadState();return accepted;
}
}

void AlienLifecycleNativeInstall(){
    if(attempted)return;attempted=true;image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // Retail executable hash is additionally checked by ScopeMatches at
    // admission. These ABI/vtable checks refuse a different dispatch family.
    const unsigned char spawn[]={0x55,0x8B,0xEC,0x8B,0x4D,0x08,0x8B,0x01,0x85,0xC0,0x74,0x05,0x8B,0x40,0x0C};
    unsigned char actual[sizeof(spawn)]{};
    installed=Copy(image+0x5389C0,actual,sizeof(actual))&&!std::memcmp(actual,spawn,sizeof(actual))&&
        Word(image+0xDD0540+0x2CC)==image+0x905C0&&Word(image+0xDD0540+0x264)==image+0x92710&&
        Word(image+0xDD0540+0x2D0)==image+0xBE020&&Word(image+0xDD0540+0x280)==image+0x91E90;
    const unsigned char constructor[]={0x8B,0x54,0x24,0x08,0x8B,0xC1,0x8A,0x48,0x08,0xFE,0x40,0x19};
    const unsigned char animation[]={0x8B,0xC1,0x8A,0x48,0x08,0xFE,0x40,0x19,0x80,0x60,0x18,0xAF};
    unsigned char constructorActual[sizeof(constructor)]{},animationActual[sizeof(animation)]{};
    installed=installed&&Copy(image+0x24F6A0,constructorActual,sizeof(constructorActual))&&
        !std::memcmp(constructorActual,constructor,sizeof(constructor))&&
        Copy(image+0x2568B0,animationActual,sizeof(animationActual))&&!std::memcmp(animationActual,animation,sizeof(animation))&&
        HookFunction(reinterpret_cast<void*>(image+0x24F6A0),reinterpret_cast<void*>(ObserveActionConstructor),reinterpret_cast<void**>(&originalActionConstructor))&&
        HookFunction(reinterpret_cast<void*>(image+0x2568B0),reinterpret_cast<void*>(ObserveAnimationConstructor),reinterpret_cast<void**>(&originalAnimationConstructor));
    // Exact standalone/inlined action constructors from the same pinned retail
    // image. Transition entries tail-call virtual init; these wrappers observe
    // its original return as well and preserve the native EAX result.
    const unsigned char idle[]={0x8B,0xC1,0x8A,0x48,0x08,0x80,0x60,0x18,0xAF};
    const unsigned char transition[]={0x56,0x8B,0xF1,0x8A,0x46,0x1A,0x8B,0x4E,0x04,0x88,0x46,0x1B};
    const auto signature=[&](uint32_t rva,const unsigned char* bytes,size_t count){unsigned char found[16]{};
        return count<=sizeof(found)&&Copy(image+rva,found,count)&&!std::memcmp(found,bytes,count);};
    const auto seh=[&](uint32_t rva,uint32_t handler){const unsigned char begin[]={0x6A,0xFF,0x68};
        return signature(rva,begin,sizeof(begin))&&Word(image+rva+3)==image+handler;};
    installed=installed&&signature(0x256430,idle,sizeof(idle))&&
        signature(0x2577F0,transition,sizeof(transition))&&signature(0x257900,transition,sizeof(transition))&&
        signature(0x257860,transition,sizeof(transition))&&signature(0x257980,transition,sizeof(transition))&&
        signature(0x258080,transition,sizeof(transition))&&seh(0x261270,0xD267D8)&&seh(0x25B030,0xD26519)&&
        HookFunction(reinterpret_cast<void*>(image+0x256430),reinterpret_cast<void*>(ObserveIdleConstructor),reinterpret_cast<void**>(&originalIdleConstructor))&&
        HookFunction(reinterpret_cast<void*>(image+0x2577F0),reinterpret_cast<void*>(ObserveMove55Transition),reinterpret_cast<void**>(&originalMove55Transition))&&
        HookFunction(reinterpret_cast<void*>(image+0x257900),reinterpret_cast<void*>(ObserveMove56Transition),reinterpret_cast<void**>(&originalMove56Transition))&&
        HookFunction(reinterpret_cast<void*>(image+0x257860),reinterpret_cast<void*>(ObserveMove57Transition),reinterpret_cast<void**>(&originalMove57Transition))&&
        HookFunction(reinterpret_cast<void*>(image+0x257980),reinterpret_cast<void*>(ObserveWait3Transition),reinterpret_cast<void**>(&originalWait3Transition))&&
        HookFunction(reinterpret_cast<void*>(image+0x258080),reinterpret_cast<void*>(ObserveSpecial16Transition),reinterpret_cast<void**>(&originalSpecial16Transition))&&
        HookFunction(reinterpret_cast<void*>(image+0x261270),reinterpret_cast<void*>(ObserveMove59Constructor),reinterpret_cast<void**>(&originalMove59Constructor))&&
        HookFunction(reinterpret_cast<void*>(image+0x25B030),reinterpret_cast<void*>(ObservePaired78Constructor),reinterpret_cast<void**>(&originalPaired78Constructor));
    const unsigned char createEntry[]={0x51,0x53,0x55,0x56,0x57,0x8B,0x7C,0x24,0x18};
    const unsigned char createReturn[]={0xC2,0x04,0x00};
    installed=installed&&signature(0x3D3B50,createEntry,sizeof(createEntry))&&
        signature(0x3D3CDC,createReturn,sizeof(createReturn))&&Word(image+0xEF68E4)==image+0x3D3B50&&
        HookFunction(reinterpret_cast<void*>(image+0x3D3B50),reinterpret_cast<void*>(ObserveAuthoredCreate),reinterpret_cast<void**>(&originalCreateAuthored));
}
bool AlienLifecycleNativePrime(uint64_t authority,uint64_t self,uint32_t generation){
    if(!Available()||!authority||!self||!generation||!NpcPositionScopeMatches())return false;
    const auto current=CharacterSpawnGeneration();
    if(generation!=current&&(current==UINT32_MAX||generation!=current+1))return false;
    Execution execution;if(!execution.section)return false;auto s=ReadState();
    if(s.view.primed)return !s.view.failed&&s.view.authority==authority&&s.view.self==self&&s.view.generation==generation;
    if(s.view.pending||s.view.registered||s.view.cleaning||AlienReplicaOwnerRead().registered||AlienReplicaNativeBusy()||AuthoredAlienBusy()||!PlayerHidingKillNativeRetireReady())return false;
    s={};s.view.available=true;s.view.primed=true;s.view.authority=authority;s.view.self=self;s.view.generation=generation;
    if(authority==self){if(!AlienReplicaOwnerBootstrapPrime(authority,generation))return false;s.view.bootstrap=true;}
    s.primedAt=GetTickCount();s.view.reason="primed_before_native_load";Publish(s);return true;
}
bool AlienLifecycleNativeBegin(uint64_t authority,uint64_t self,const npc_position::Epoch& epoch,uint32_t generation){
    if(!Available()||!authority||!self||!epoch.Valid()||generation!=CharacterSpawnGeneration()||
       generation!=(authority==self?epoch.hostGeneration:epoch.clientGeneration)||!NpcPositionScopeMatches())return false;
    Execution execution;if(!execution.section)return false;auto s=ReadState();
    if(s.view.admitted)return !s.view.failed&&s.view.authority==authority&&s.view.self==self&&s.view.epoch==epoch&&s.view.generation==generation;
    const auto priorOwner=AlienReplicaOwnerRead();
    if(s.view.failed||s.view.cleaning||s.view.registered||(priorOwner.registered&&!(s.view.bootstrap&&authority==self&&priorOwner.bootstrap))||AlienReplicaNativeBusy()||AuthoredAlienBusy()||!PlayerHidingKillNativeRetireReady())return false;
    if(s.view.primed&&(s.view.authority!=authority||s.view.self!=self||s.view.generation!=generation))return false;
    s.view.available=true;s.view.primed=s.view.admitted=true;s.view.authority=authority;s.view.self=self;s.view.epoch=epoch;s.view.generation=generation;
    AlienLifecycleCapture captured;if(!Raw(captured)||captured.pending||!PinLogical(s,captured))return false;
    if(s.view.bootstrap&&!AlienReplicaOwnerBootstrapBind(authority,epoch,generation))return false;
    if(!s.primedAt)s.primedAt=GetTickCount();s.startedAt=GetTickCount();s.view.reason="admitted_awaiting_lifecycle";
    // Explicit local replay can begin in an already loaded world. Its exact
    // authored body is held provisionally (incarnation0), then promoted by the
    // first authority snapshot without a native ownership gap.
    if(authority!=self&&captured.present&&!Adopt(s,captured,0))return false;
    Publish(s);return true;
}
bool AlienLifecycleNativeSubmit(uint64_t authority,const npc_position::Epoch& epoch,uint32_t incarnation,uint64_t revision,bool present){
    Execution execution;if(!execution.section)return false;auto s=ReadState();
    if(!s.view.admitted||s.view.failed||s.reset||s.view.authority==s.view.self||authority!=s.view.authority||!(epoch==s.view.epoch)||
       s.view.generation!=CharacterSpawnGeneration()||!alien_lifecycle_policy::AdmitRevision(s.view.revision,s.view.incarnation,s.desired,revision,incarnation,present))return false;
    if(revision==s.view.revision)return true;
    // Reliable lifecycle is a transaction, not an unbounded queue. A newer
    // desired state can supersede it, but never renew its fixed native lease.
    if(!s.view.pending)s.startedAt=GetTickCount();
    if(present&&s.birth.source.incarnation!=incarnation){
        s.birth={};s.birthActor={};s.view.birthQueued=s.view.birthClaimed=s.view.birthReturned=s.view.birthSubmitted=s.view.birthFailed=false;
        s.view.birthSequence=s.view.birthSourceMs=s.view.birthReceivedAt=s.view.birthFactoryAt=s.view.birthBody=s.view.birthId=0;
        std::memset(s.view.birthRoot,0,12);std::memset(s.view.birthPhysics,0,12);s.view.birthReason="awaiting_authoritative_initial_pose";
    }
    s.view.revision=revision;s.view.incarnation=incarnation;s.desired=present;s.view.pending=true;s.view.reason="authority_lifecycle_pending";
    Publish(s);return true;
}
bool AlienLifecycleNativeSupplyBirth(uint64_t authority,uint64_t revision,const npc_position::State& source,
    const alien_activity::Sample& activity,uint32_t sourceMode,const alien_drive::Sample& drive,uint32_t receivedAt){
    if(!installed||!npc_position::Valid(source)||!source.health||source.paired||!source.yawValid||
       !alien_activity::Valid(activity)||activity.sourceMs!=source.sampleTimeMs||
       !npc_position::SamePath(source.path,authored_alien::Candidate().path)||
       npc_position::Distance(source.root,source.physics)>.10f||uint32_t(GetTickCount()-receivedAt)>250)return false;
    Execution execution;if(!execution.section)return false;auto s=ReadState();
    if(!s.view.admitted||s.view.authority!=authority||authority==s.view.self||s.view.revision!=revision||
       s.view.epoch!=source.epoch||s.view.incarnation!=source.incarnation||!s.desired||s.reset||s.despawnIssued||
       s.view.failed||s.view.birthFailed||s.view.generation!=CharacterSpawnGeneration())return false;
    if(s.view.birthClaimed||s.binding.actor.body)return true;
    if(drive.sequence&&(!alien_drive::Valid(drive)||!drive.ordinary||int32_t(source.sampleTimeMs-drive.sourceMs)<0||
       uint32_t(source.sampleTimeMs-drive.sourceMs)>250))return false;
    if(!drive.sequence)return false; // creation's command origin must be an actual native receipt
    if(s.view.birthQueued&&!npc_position::Newer(source.sequence,s.birth.source.sequence)){
        const auto& old=s.birth.source;
        if(source.sequence!=old.sequence||source.sampleTimeMs!=old.sampleTimeMs||sourceMode!=s.birth.sourceMode||
           source.health!=old.health||source.paired!=old.paired||source.yawValid!=old.yawValid||source.yaw!=old.yaw||
           std::memcmp(source.root,old.root,12)||std::memcmp(source.physics,old.physics,12)||
           !alien_activity::Same(activity,s.birth.activity)||!alien_drive::Same(drive,s.birth.drive))return false;
        // Admission already required the Motion's exact Drive dependency.
        // Repetition cannot replace that cursor or renew its original lease.
        if(uint32_t(GetTickCount()-receivedAt)>uint32_t(GetTickCount()-s.birth.receivedAt)){
            s.birth.receivedAt=receivedAt;
            s.view.birthReceivedAt=s.birth.receivedAt;Publish(s);
        }
        return true;
    }
    s.birth={};s.birthActor={};s.birth.source=source;s.birth.activity=activity;s.birth.sourceMode=sourceMode;
    s.birth.drive=drive;s.birth.receivedAt=receivedAt;
    s.view.birthQueued=true;s.view.birthSequence=source.sequence;s.view.birthSourceMs=source.sampleTimeMs;
    s.view.birthReceivedAt=receivedAt;s.view.birthReason="authoritative_initial_pose_queued";Publish(s);return true;
}
void AlienLifecycleNativeFactoryReturned(uintptr_t manager,uintptr_t record,uintptr_t descriptor,uintptr_t body){
    auto& permit=birthFactoryPermit;
    if(!permit.descriptor||permit.returned||manager!=permit.manager||descriptor!=permit.descriptor)return;
    // The matched outer native factory already owns CATHODE. This callback is
    // after3D0470 returned, including its Character critical-section release.
    auto s=ReadState();
    if(!s.factoryActive||!s.spawnIssued||s.spawnIncarnation!=permit.incarnation||s.view.epoch!=permit.epoch||
       s.view.generation!=permit.generation||s.view.generation!=CharacterSpawnGeneration()||
       s.view.entity!=permit.entity||s.view.allocation!=permit.allocation||s.parent!=permit.parent||
       s.manager!=permit.cathode||s.pool!=permit.pool||Word(image+0x134EF40)!=permit.cathode||
       Word(image+0x134EF3C)!=permit.pool||Word(permit.allocation+12)!=permit.entity||
       Word(permit.entity+8)!=permit.parent||Word(permit.entity+0xD4)!=permit.id)return;
    permit.returned=true;
    NpcPositionActor actor;actor.body=body;actor.id=permit.id;actor.generation=permit.generation;
    actor.path=authored_alien::Candidate().path;
    for(unsigned i=0;i<18;++i){const auto entry=image+0x1307A48+i*0xB0;if(Word(entry)==body){
        if(actor.entry){BirthRefused(s,"native_birth_factory_registry_duplicate");return;}actor.entry=entry;}}
    s.factoryActor=actor;s.factoryProfile=record+0x30;s.factoryExecutor=Word(body+0x34D8);
    s.factoryLink=Word(body+0x7C8);s.factoryManager=manager;s.factoryRevision=permit.revision;s.factoryPlacement=permit.placement;
    if(!FactoryIdentity(s)||!Copy(body+0x70,s.factoryActor.root,12)||!npc_position::ValidVector(s.factoryActor.root)){
        s.factoryActor={};BirthRefused(s,"native_birth_factory_actor_identity_unavailable");return;
    }
    // record+16C is the factory's private graph, not the authored Character
    // allocation. Its lifetime stays native-owned; cleanup uses the exact
    // body/registry/full authored path proved above, never the graph's address.
    s.view.creationReturned=true;s.view.creationBody=uint32_t(body);
    s.view.creationId=actor.id;s.view.creationGraph=Word(record+0x16C);
    if(permit.placement&&!s.view.birthFailed)s.view.birthReason="native_factory_returned_awaiting_physics";
    Publish(s);
}
static void BirthPhase(uintptr_t body,uintptr_t controllerEntry){
    if(!installed||!body)return;auto s=ReadState();
    if(!s.view.creationReturned||s.factoryActor.body!=body||s.factoryActive)return;
    Execution execution;if(!execution.section)return;s=ReadState();
    if(s.factoryActor.body!=body||s.factoryActive||!FinalizeFactoryActor(s))return;
    if(!s.view.admitted||s.view.authority==s.view.self||s.view.failed||s.reset||s.despawnIssued||
       !s.view.birthReturned||s.view.birthSubmitted||s.view.birthFailed||s.birth.factoryBody!=body||
       s.birth.factoryGeneration!=CharacterSpawnGeneration()||s.spawnIncarnation!=s.view.incarnation)return;
    NpcPositionActor actor;
    if(!AlienReplicaOwnerCaptureBody(body,actor)||!SameActor(actor,s.birthActor)||actor.id!=s.birth.factoryId||actor.generation!=s.birth.factoryGeneration){
        BirthRefused(s,"native_birth_actor_identity_changed");return;
    }
    if(controllerEntry&&controllerEntry!=actor.entry)return;
    AlienReplicaOwnerActorPhase(body);
    AlienReplicaOwnerBinding binding{s.view.authority,s.view.self,s.view.epoch,s.view.incarnation,actor};
    alien_activity::Sample actual;
    if(!AlienReplicaOwnerMatches(binding)){BirthRefused(s,"native_birth_owner_admission_refused");return;}
    const auto now=GetTickCount();
    if(uint32_t(now-s.birth.receivedAt)>250||uint32_t(now-s.birth.factoryAt)>250){
        BirthRefused(s,"native_birth_initialization_lease_expired");return;
    }
    // The scheduler can finish ordinary idle1 and then hidden idle77 before
    //3F6890. Pin only at that exact controller entry, never repin a submitted
    // token. The original factory/source receipts and deadlines stay fixed.
    if(!controllerEntry){s.view.birthReason="awaiting_native_birth_controller_entry";Publish(s);return;}
    if(!CaptureActivity(actor,now,actual)){
        AcquireSRWLockShared(&actionLock);const bool constructing=constructorsActive!=0;ReleaseSRWLockShared(&actionLock);
        if(constructing){s.view.birthReason="awaiting_native_birth_constructor_return";Publish(s);return;}
        BirthRefused(s,"native_birth_constructor_receipt_unavailable");return;
    }
    // Native3CC400 finishes257980 (type3/EABA40), whose update/init are RET.
    // Its ordinary forced-idle transition can replace it before controller
    // return. Wait for the journal-proven idle token; never accept a changed
    // token after submission or renew the immutable creation/source lease.
    if(actual.actionType==3){s.view.birthReason="awaiting_native_birth_idle_transition";Publish(s);return;}
    if(actual.actionType!=1&&actual.actionType!=77){BirthRefused(s,"native_birth_initial_action_not_quiescent");return;}
    if(!AlienReplicaNativeSubmitBirth(binding,s.birth)){BirthRefused(s,"native_birth_controller_admission_refused");return;}
    s.view.birthSubmitted=true;s.view.birthReason="native_birth_controller_receipt_pending";Publish(s);
}
void AlienLifecycleNativeBirthActorPhase(uintptr_t body){BirthPhase(body,0);}
bool AlienLifecycleNativeBirthControllerPending(uintptr_t entry){
    if(!installed||!entry)return false;const auto s=ReadState();
    return s.view.creationReturned&&s.factoryActor.entry==entry&&!s.factoryActive&&
        s.view.admitted&&!s.view.failed&&!s.reset&&!s.despawnIssued&&
        !s.view.birthSubmitted&&!s.view.birthFailed&&s.factoryActor.body;
}
void AlienLifecycleNativeBirthControllerPhase(uintptr_t entry){
    if(!AlienLifecycleNativeBirthControllerPending(entry))return;
    BirthPhase(Word(entry),entry);
}
bool AlienLifecycleNativeCapture(AlienLifecycleCapture& captured){
    captured={};if(!installed||!NpcPositionScopeMatches())return false;Execution execution;return execution.section&&Raw(captured);
}
static bool ActionRevisionRead(const NpcPositionActor& actor,uintptr_t action,uint32_t& revision,bool retiring){
    revision=0;AcquireSRWLockShared(&actionLock);const auto& j=actionJournal;bool valid=false;
    if((retiring||!j.active)&&!j.failed&&j.actor.body==actor.body&&j.actor.id==actor.id&&j.actor.entry==actor.entry&&
       j.actor.physical==actor.physical&&j.actor.generation==actor.generation&&actor.generation==CharacterSpawnGeneration()&&
       npc_position_native::SamePath(j.actor.path,actor.path)&&Word(actor.body+0x36C)==action&&Word(action+4)==actor.body){
        uint8_t type=0,serial=0;if(Copy(action+0x1A,&type,1)&&Copy(action+0x19,&serial,1))
            for(const auto& token:j.tokens)if(token.action==action&&token.type==type&&token.serial==serial){revision=token.revision;valid=revision!=0;break;}
    }
    ReleaseSRWLockShared(&actionLock);return valid;
}
bool AlienLifecycleNativeActionRevision(const NpcPositionActor& actor,uintptr_t action,uint32_t& revision){
    return ActionRevisionRead(actor,action,revision,false);
}
bool AlienLifecycleNativeActionRetirementRevision(const NpcPositionActor& actor,uintptr_t action,uint32_t& revision){
    return ActionRevisionRead(actor,action,revision,true);
}
bool AlienLifecycleNativeBinding(AlienReplicaOwnerBinding& binding){
    binding={};const auto s=ReadState();if(!s.view.admitted||s.view.failed||s.view.pending||!s.view.present||!s.view.registered||s.reset||
       s.binding.incarnation!=s.view.incarnation||!AlienReplicaOwnerIdentity(s.binding))return false;binding=s.binding;return true;
}
AlienLifecycleNativeSnapshot AlienLifecycleNativeRead(){
    auto out=ReadState().view;const auto owner=AlienReplicaOwnerRead();out.available=installed&&owner.available;
    AcquireSRWLockShared(&actionLock);out.actionJournalFailed=actionJournal.failed;out.actionConstructedRevision=actionJournal.revision;
    out.actionCaptureRejected=actionJournal.rejected;out.actionCaptureType=actionJournal.lastType;out.actionCaptureReason=actionJournal.reason;
    ReleaseSRWLockShared(&actionLock);
    if((out.registered||out.bootstrap)&&owner.failed){out.failed=true;out.reason=owner.state;}return out;
}
bool AlienLifecycleNativeBootstrapReady(){
    Execution execution;if(!execution.section)return false;const auto s=ReadState();
    if(!s.view.admitted||s.view.failed||s.reset||s.view.generation!=CharacterSpawnGeneration())return false;
    if(s.view.authority!=s.view.self||!s.view.bootstrap)return true;
    AlienLifecycleCapture c;if(!Raw(c)||c.pending)return false;
    const auto o=AlienReplicaOwnerRead();
    if(!o.bootstrap||o.failed)return false;
    if(!c.present)return !o.registered;
    return o.registered&&o.identityValid&&o.requestsQuiet&&o.id==c.actor.id&&o.generation==c.actor.generation;
}
bool AlienLifecycleNativeCommitBootstrap(uint64_t authority,const npc_position::Epoch& epoch,uint32_t generation){
    Execution execution;if(!execution.section)return false;auto s=ReadState();
    if(!s.view.admitted||s.view.failed||s.reset||s.view.authority!=authority||!(s.view.epoch==epoch)||s.view.generation!=generation||generation!=CharacterSpawnGeneration())return false;
    if(s.view.authority!=s.view.self||!s.view.bootstrap)return true;
    if(!AlienLifecycleNativeBootstrapReady()||!AlienReplicaOwnerBootstrapRelease(authority,epoch,generation))return false;
    s.view.bootstrap=false;s.view.reason="host_native_gameplay_committed";Publish(s);return true;
}
bool AlienLifecycleNativeCancelBootstrap(uint64_t authority,uint32_t generation){
    Execution execution;if(!execution.section)return false;auto s=ReadState();
    if(!s.view.primed||(!s.view.bootstrap&&!s.view.failed)||s.view.authority!=authority||s.view.self!=authority||s.view.generation!=generation||
       s.view.registered||s.view.cleaning||s.view.pending||s.reset||s.spawnIssued||s.despawnIssued||s.binding.actor.body)return false;
    if(!AlienReplicaOwnerBootstrapCancel(authority,generation))return false;
    s={};Publish(s);return true;
}
void AlienLifecycleNativeReset(){
    Execution execution;auto s=ReadState();
    PlayerHidingKillNativeClear();
    if(!s.view.primed&&!s.view.admitted&&!s.view.registered)return;
    if(s.view.authority==s.view.self&&!PlayerHidingKillNativeRetireReady()){
        // Keep the host's exact request permit/body until both authored kill
        // commands and callbacks have retired in their original native phase.
        s.view.admitted=false;s.reset=true;s.view.cleaning=s.view.pending=true;
        s.view.reason="draining_native_hiding_kill";Publish(s);return;
    }
    if(s.view.authority==s.view.self||(!s.view.admitted&&!s.view.registered&&!s.spawnIssued&&!s.view.entity)){
        // No native client transaction exists yet; cancelling a pre-load prime
        // must not wait for a generation that will never be loaded.
        if(execution.section)AlienReplicaOwnerClear();s={};Publish(s);return;
    }
    s.view.admitted=false;s.reset=true;s.desired=false;s.view.cleaning=true;
    if(!s.view.pending&&!s.view.failed)s.startedAt=GetTickCount();s.view.pending=true;
    if(!s.view.failed)s.view.reason="draining_native_lifecycle";Publish(s);
    if(execution.section)DrainMotion(s);
}
bool AlienLifecycleNativeQuiescent(){
    const auto s=ReadState();return !s.view.pending&&!s.view.registered&&!s.view.cleaning&&!s.view.failed&&!AlienReplicaNativeBusy()&&PlayerHidingKillNativeRetireReady();
}
bool AlienLifecycleNativeAllowFlags(uintptr_t subject,uintptr_t handle,uintptr_t,uint32_t mask,uint32_t set){
    if(!mask||!installed)return true;auto s=ReadState();
    if(!s.view.primed||s.view.authority==s.view.self)return true;
    const auto generation=CharacterSpawnGeneration();
    if(generation<s.view.generation)return true; // old world before committed load
    const auto allocation=Word(handle),entity=Word(allocation+12);
    if(!entity||subject!=entity+4||Word(entity)!=image+0xDD08D8||Word(entity+12)!=authored_alien::Candidate().leaf)return true;
    entity_path::Path actualPath;
    if(!entity_path::Capture(entity,Read,actualPath)||!npc_position_native::SamePath(actualPath,authored_alien::Candidate().path))return true;
    // Direct ancestry also covers the first authored callback before the
    // global child lookup is ready. Native application later requires Bind's
    // unique registry journal in addition to this path proof.
    if(generation!=s.view.generation)return false;
    if(s.view.entity&&(s.view.entity!=entity||s.view.allocation!=allocation||s.pool!=Word(image+0x134EF3C)))return false;
    const auto before=Word(entity+4),required=Word(image+0x134F7C4),forbidden=Word(image+0x134F7C8);
    const auto mutation=alien_lifecycle_policy::Classify(before,mask,set!=0,required,forbidden);
    if(mutation==alien_lifecycle_policy::Mutation::Other)return true;
    if(mutation==alien_lifecycle_policy::Mutation::Spawn)return !s.view.failed&&spawnPermit.generation==generation&&spawnPermit.entity==entity&&spawnPermit.allocation==allocation;
    // Clearing an already-clear bit is native initialization. Authority
    // teardown is asynchronous through the authored self-link; its lease is
    // retained until exact disappearance. Native death remains engine-owned.
    if(s.despawnIssued&&s.binding.actor.body)return true;
    return s.binding.actor.body&&AlienReplicaOwnerIdentity(s.binding,true)&&!(Word(s.binding.actor.body+0x33C)&65535);
}
void AlienLifecycleNativeTriggerPhase(void* manager,unsigned mode,uintptr_t base,AuthoredAssignFn assignHandle,AuthoredAssignFn assignTrigger,AuthoredCallbackFn callback){
    if(!installed||image!=base||mode==1||mode==2||!assignHandle||!assignTrigger||!callback)return;
    Execution execution;if(!execution.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    auto s=ReadState();if(!s.view.primed)return;
    if(s.view.authority==s.view.self){
        if(s.reset){
            if(PlayerHidingKillNativeRetireReady()){AlienReplicaOwnerClear();s={};Publish(s);}
            return;
        }
        if(!s.view.bootstrap||s.view.failed)return;
        const uint32_t now=GetTickCount(),generation=CharacterSpawnGeneration();
        const bool timedOut=s.view.admitted?now-s.startedAt>=TransactionMs:now-s.primedAt>=PrimeMs;
        if(timedOut||generation>s.view.generation){
            AlienReplicaOwnerClear();s.view.bootstrap=false;Fail(s,timedOut?"host_alien_bootstrap_timeout":"host_alien_bootstrap_generation_changed");return;
        }
        if(generation<s.view.generation)return;
        const auto owner=AlienReplicaOwnerRead();
        if(owner.failed||(owner.registered&&!owner.identityValid)){AlienReplicaOwnerClear();s.view.bootstrap=false;Fail(s,"host_alien_bootstrap_lifetime_changed");}
        return;
    }
    if(s.view.failed)return;
    // Creation can reenter the CATHODE trigger dispatcher before its inner
    // factory has returned. That publication is not a foreign actor; wait for
    // the original-return identity receipt before adoption or cleanup.
    if(s.factoryActive)return;
    if(s.view.registered&&AlienReplicaOwnerRead().failed){DrainMotion(s);Fail(s,"alien_native_request_refusal_failed");return;}
    const uint32_t now=GetTickCount(),generation=CharacterSpawnGeneration();
    if(generation<s.view.generation){if(now-s.primedAt>=PrimeMs)Fail(s,"alien_native_load_timeout");return;}
    if(generation!=s.view.generation){Fail(s,"alien_generation_changed_restart_required");return;}
    if(!s.view.pending){
        if((!s.view.admitted&&now-s.primedAt>=PrimeMs)||(s.view.admitted&&!s.view.revision&&now-s.startedAt>=TransactionMs))
            Fail(s,"alien_lifecycle_admission_timeout");return;}
    if(now-s.startedAt>=TransactionMs){Fail(s,"alien_native_lifecycle_timeout_restart_required");return;}
    if(s.view.creationReturned&&!s.spawnActor.body){
        if(!FinalizeFactoryActor(s))return;
        AlienLifecycleNativeBirthActorPhase(s.factoryActor.body);s=ReadState();
    }
    AlienLifecycleCapture c;if(!Raw(c,false)){Fail(s,"alien_native_logical_read_failed");return;}
    if(!PinLogical(s,c)){Fail(s,"alien_native_logical_lifetime_changed");return;}
    if(s.binding.actor.body){
        if(c.present&&!SameActor(s.binding.actor,c.actor)){Fail(s,"alien_native_body_replaced_restart_required");return;}
        // Promote an existing exact replay candidate only before its first
        // authority incarnation. A later incarnation always tears down first.
        if(!s.binding.incarnation&&s.desired&&c.present&&!s.despawnIssued){if(!Adopt(s,c,s.view.incarnation)){Fail(s,"alien_owner_promotion_failed");return;}}
        const bool remove=s.reset||!s.desired||s.binding.incarnation!=s.view.incarnation;
        if(remove||s.despawnIssued){
            DrainMotion(s);if(!MotionQuiet(s)){s.view.reason="awaiting_alien_motion_pair_cleanup";Publish(s);return;}
            if(c.present){
                if(c.actor.paired){s.view.reason="awaiting_native_pair_release";Publish(s);return;}
                if(!s.despawnIssued){
                    const auto expected=s.binding;
                    const bool queued=QueueDespawn(s);s=ReadState();
                    if(!queued&&s.view.epoch==expected.epoch&&SameActor(s.binding.actor,expected.actor)&&!s.view.failed)
                        Fail(s,"alien_native_despawn_enqueue_failed");
                }
                return;
            }
            const auto retired=Retired(s.binding.actor);
            if(retired==Retirement::Replaced||retired==Retirement::Unreadable){Fail(s,"alien_retirement_identity_changed");return;}
            if(!alien_lifecycle_policy::RetiredReadback(retired==Retirement::Gone,c.present,c.request,c.flags,c.lifecycle)){
                s.view.reason="awaiting_native_despawn_readback";Publish(s);return;}
            AlienReplicaOwnerClear();s.binding={};s.view.registered=s.view.present=false;s.view.body=s.view.id=s.view.tag=0;
            s.spawnIssued=s.despawnIssued=false;s.spawnIncarnation=0;s.spawnActor={};s.factoryActor={};
            s.factoryProfile=s.factoryExecutor=s.factoryLink=s.factoryManager=0;s.factoryRevision=0;s.factoryPlacement=false;
        }else {
            if(!c.present||!AlienReplicaOwnerMatches(s.binding)){Fail(s,"alien_owner_lifetime_changed");return;}
            if(s.spawnIssued&&(!s.view.birthSubmitted||s.view.birthFailed)){
                s.view.reason=s.view.birthFailed?s.view.birthReason:"awaiting_native_birth_submission";Publish(s);return;
            }
            s.view.present=s.view.registered=true;s.view.pending=false;s.view.appliedRevision=s.view.revision;s.view.reason="native_present_readback";Publish(s);return;
        }
    }
    if(c.present){
        // Only a body produced by our native spawn can appear after Begin.
        if(!s.spawnIssued||!s.spawnActor.body||!SameActor(s.spawnActor,c.actor)||
           !Adopt(s,c,s.spawnIncarnation)){Fail(s,"alien_unadmitted_native_body");return;}
        if(!s.reset&&s.desired&&s.binding.incarnation==s.view.incarnation&&s.view.birthSubmitted&&!s.view.birthFailed){
            s.view.pending=false;s.view.appliedRevision=s.view.revision;s.view.reason="native_present_readback";
        }else{
            // A revoked or superseded birth still needs the existing exact
            // binding's drain/despawn phase. Adoption is not its completion.
            s.view.pending=true;s.view.reason="awaiting_revoked_birth_cleanup";
        }
        Publish(s);return;
    }
    if(c.pending){s.view.reason="awaiting_native_body_publication";Publish(s);return;}
    if(s.reset){AlienReplicaOwnerClear();s={};Publish(s);return;}
    if(!s.desired){s.view.pending=false;s.view.present=false;s.view.appliedRevision=s.view.revision;s.view.reason="native_absent_readback";Publish(s);return;}
    if(!s.spawnIssued&&(!s.view.birthQueued||uint32_t(now-s.birth.receivedAt)>250)){
        s.view.reason="awaiting_fresh_authoritative_initial_pose";Publish(s);return;
    }
    if(!s.spawnIssued){
        const auto expectedEpoch=s.view.epoch;const auto expectedGeneration=s.view.generation,expectedIncarnation=s.view.incarnation;
        if(!Spawn(s,assignHandle,assignTrigger,callback,c)&&s.view.epoch==expectedEpoch&&s.view.generation==expectedGeneration&&
           s.view.incarnation==expectedIncarnation&&!s.reset&&!s.view.failed)Fail(s,"alien_native_spawn_rejected");
        return;
    }
    Publish(s);
}
}
