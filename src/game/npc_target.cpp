#include "game/npc_target.h"
#include "game/second_alien_gate.h"
#include "game/npc_replica_ai.h"
#include "game/npc_paired_native.h"
#include "game/npc_tension.h"
#include "game/character_spawn.h"
#include "game/alien_hiding_probe.h"
#include "game/spectate_gate.h"
#include "game/npc_unseen_gate.h"
#include "core/config.h"
#include "core/log.h"
#include "core/hooks.h"
#include <windows.h>
#include <atomic>
#include <intrin.h>
#include <cmath>
#include <cstring>
namespace aimp { namespace {
uint32_t base=0;bool installed=false;SRWLOCK mutex=SRWLOCK_INIT;
thread_local bool insideLock=false;
struct Lock{bool outer;Lock():outer(!insideLock){if(outer){AcquireSRWLockExclusive(&mutex);insideLock=true;}}~Lock(){if(outer){insideLock=false;ReleaseSRWLockExclusive(&mutex);}}};
using SetFn=void(__thiscall*)(void*,void*);
using ClearFn=void(__thiscall*)(void*);
SetFn setTarget=nullptr;ClearFn clearTarget=nullptr;
using AlertFn=void(__thiscall*)(void*,uint32_t);
AlertFn setAlert=nullptr;
using RelationFn=bool(__thiscall*)(void*,void*);
RelationFn originalCandidate=nullptr,originalEnemy=nullptr;
bool relationInstalled=false,applying=false;
NpcTargetSnapshot state;bool cancel=false;uint64_t deadline=0;
struct Binding{uint32_t body=0,id=0,a=0,b=0,link=0,executor=0,system=0,pool=0,alert=0;};
Binding actor,victim;
uint32_t Word(uint32_t at){__try{return *reinterpret_cast<uint32_t*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){return 0;}}
uint8_t Byte(uint32_t at){__try{return *reinterpret_cast<uint8_t*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){return 0;}}
bool Bind(uint32_t body,uint32_t id,Binding& out){
    if(!body||!id||id==1||Word(body)!=base+0xEF5D80||Word(body+0x50)!=id)return false;
    unsigned matches=0;for(unsigned i=0;i<18;++i)matches+=Word(base+0x1307A48+i*0xB0)==body;
    const auto profile=Word(body+0x64);
    if(matches!=1||!profile||Word(profile+4)!=2)return false;
    Binding b{body,id,Word(body+0x54),Word(body+0x58),Word(body+0x7C8),Word(body+0x34D8),Word(body+0x34A8),Word(body+0x34D4),Word(body+0x34CC)};
    if(!b.a||!b.b||!b.link||!b.system||!b.pool||!b.executor||Word(b.executor)!=base+0xEEDF24||
       Word(b.executor+0xC)!=body||Word(b.executor+0x10)!=id||Word(b.system+4)!=body+0x33E0||
       !b.alert||Word(b.alert+4)!=body+0x33E0)return false;
    out=b;return true;
}
bool Same(const Binding& b){Binding current;return Bind(b.body,b.id,current)&&!memcmp(&b,&current,sizeof(b));}
bool Living(const Binding& b){return (Word(b.body+0x33C)&0xffff)!=0&&!Byte(b.body+0x297);}
bool PairRelation(void* component,void* target,bool candidate){
    Lock lock;
    if(!state.active||!state.hostile||reinterpret_cast<uintptr_t>(component)!=actor.body+0x280||
       reinterpret_cast<uintptr_t>(target)!=victim.body||GetTickCount64()>=deadline||
       CharacterSpawnGeneration()!=state.generation||!Same(actor)||!Same(victim)||!Living(actor)||!Living(victim))return false;
    if(candidate)++state.candidateHits;else ++state.enemyHits;
    return true;
}
int DuelRelation(void*,void*,bool);
// Twin measurement only ([debug] alien_ignore_remote_player / alien_ignore_local_player):
// a locally simulated Alien's relation component (body+280) never takes the copy (or,
// with the second, this process's own player) as candidate or enemy.
std::atomic<bool> bothIgnored{false};std::atomic<int> oneIgnored{0};      // 1 the host, 2 the friend (twin-ignored:host|client)
bool IgnoredRemotePlayer(void* self,void* target){
    const auto& c=Config::Get();const bool both=bothIgnored.load(std::memory_order_relaxed);const int one=oneIgnored.load(std::memory_order_relaxed);if((!both&&!one&&!c.debugAlienIgnoreRemotePlayer&&!c.debugAlienIgnoreLocalPlayer&&!c.debugNpcIgnoreRemotePlayer&&!c.debugNpcIgnoreLocalPlayer)||!self||!target)return false;
    const auto body=uint32_t(reinterpret_cast<uintptr_t>(self))-0x280,profile=Word(body+0x64),t=uint32_t(reinterpret_cast<uintptr_t>(target)),spec=Word(t+0x64);
    const bool alien=profile&&Word(profile+4)==1;
    if(!profile||(!both&&!one&&!alien&&!c.debugNpcIgnoreRemotePlayer&&!c.debugNpcIgnoreLocalPlayer)||!Byte(profile+0x1F)||!spec||!Byte(spec+0x1C))return false;
    if(both)return true;
    const auto world=Word(base+0x12F0C88),manager=world?Word(world+8):0,array=manager&&Word(manager+0x84)?Word(manager+0x80):0;
    if(!array)return false;const bool local=t==Word(array);
    if(one)return one==(local?1:2);
    return local?(alien&&c.debugAlienIgnoreLocalPlayer)||c.debugNpcIgnoreLocalPlayer:(alien&&c.debugAlienIgnoreRemotePlayer)||c.debugNpcIgnoreRemotePlayer;
}
// Human hostility lever (npc_target.h NpcHumanHostileQueue). Caller holds the lock
// where noted; the relation answer takes it itself.
NpcHumanHostileSnapshot human;uint64_t humanDeadline=0,humanNextForce=0,humanNextAlert=0;bool humanRelease=false;
bool HumanSimulated(uint32_t body){
    if(!body||Word(body)!=base+0xEF5D80||!(Word(body+0x33C)&0xffff)||Byte(body+0x297))return false;
    const auto spec=Word(body+0x64),kind=spec?Word(spec+4):0;
    if(kind<3||kind>9||Byte(spec+0x1F)!=1||Byte(spec+0x1C))return false;
    return (!human.pairLeaf&&!human.pairParent)||(Word(body+0x54)==human.pairLeaf&&Word(body+0x58)==human.pairParent);
}
bool HumanRelation(void* component,void* target){
    Lock lock;
    if(!human.active||humanRelease||GetTickCount64()>=humanDeadline||CharacterSpawnGeneration()!=human.generation||
       uint32_t(reinterpret_cast<uintptr_t>(target))!=human.remote)return false;
    if(!HumanSimulated(uint32_t(reinterpret_cast<uintptr_t>(component))-0x280))return false;
    ++human.relationHits;return true;
}
// An NPC the friend's game does not show leaves the friend alone (npc_unseen_gate.h). `self` is the relation component, body+280.
bool Unseen(void* self,void* target){
    const auto t=reinterpret_cast<uintptr_t>(target);
    if(!t||t!=npc_unseen_gate::friendBody.load(std::memory_order_relaxed)||!self)return false;
    const auto body=uint32_t(reinterpret_cast<uintptr_t>(self))-0x280,profile=Word(body+0x64);
    return profile&&!Byte(profile+0x1C)&&npc_unseen_gate::Refuses(body,t);
}
bool __fastcall Candidate(void* self,void*,void* target){if(second_alien_gate::Spares(reinterpret_cast<uintptr_t>(self)-0x280,reinterpret_cast<uintptr_t>(target))||IgnoredRemotePlayer(self,target)||spectate_gate::Shielded(reinterpret_cast<uintptr_t>(target))||Unseen(self,target))return false;
    if(HumanRelation(self,target))return true;
    const int d=DuelRelation(self,target,true);return d>=0?d!=0:PairRelation(self,target,true)||originalCandidate(self,target);}
bool __fastcall Enemy(void* self,void*,void* target){if(second_alien_gate::Spares(reinterpret_cast<uintptr_t>(self)-0x280,reinterpret_cast<uintptr_t>(target))||IgnoredRemotePlayer(self,target)||spectate_gate::Shielded(reinterpret_cast<uintptr_t>(target))||Unseen(self,target))return false;
    if(HumanRelation(self,target))return true;
    const int d=DuelRelation(self,target,false);return d>=0?d!=0:PairRelation(self,target,false)||originalEnemy(self,target);}
bool Record(uint32_t r){return r&&Word(r+0x42C)==victim.body&&Word(r+0x430)==victim.id&&Word(r+0x14)>0&&Word(r+0x14)<10000;}
void End(const char* why){state.active=false;state.state=why;state.remainingMs=0;AIMP_INFO("npc target: %s actor=%u victim=%u starts=%u releases=%u selected=%u",why,state.actorId,state.victimId,state.starts,state.releases,state.selectedId);}
// Called only from the actor's scheduler hook; never from Present/mailbox.
void Release(const char* why){
    if(state.alertCalls&&state.originalAlert!=2&&Word(actor.alert+8)==2){
        setAlert(reinterpret_cast<void*>(actor.alert),state.originalAlert);++state.alertRestores;
        if(CharacterSpawnGeneration()!=state.generation||!Same(actor)){End("changed_during_alert_restore_no_write");return;}
        state.currentAlert=Word(actor.alert+8);
    }
    if(state.starts){
        const auto current=Word(actor.system+0xC);
        if(current!=state.forcedRecord||!Record(current)){End("ownership_lost_no_write");return;}
        clearTarget(reinterpret_cast<void*>(actor.system));++state.releases;
        if(Word(actor.system+0xC)){End("release_not_empty");return;}
    }
    End(why);
}
#include "game/npc_duel.inl"
NpcProvokeSnapshot provoke;uint64_t provokeDeadline=0;
void ProvokeEnd(const char* why){provoke.active=false;provoke.state=why;provoke.remainingMs=0;
    AIMP_INFO("npc provoke: %s remote=%u visits=%u matches=%u calls=%u",why,provoke.remoteId,provoke.visits,provoke.matches,provoke.calls);}
// Actor scheduler visit with argument1, like the target lease. Caller holds the lock.
void ProvokeVisit(uintptr_t executor,uint32_t argument){
    if(!provoke.active||argument!=1)return;
    if(CharacterSpawnGeneration()!=provoke.generation){ProvokeEnd("generation_changed_no_write");return;}
    const auto now=GetTickCount64();
    if(now>=provokeDeadline){ProvokeEnd("lease_expired");return;}
    provoke.remainingMs=uint32_t(provokeDeadline-now);
    const auto remote=provoke.remote;
    if(Word(remote)!=base+0xEF5D80||Word(remote+0x50)!=provoke.remoteId||!(Word(remote+0x33C)&0xffff)){ProvokeEnd("remote_player_gone_no_write");return;}
    ++provoke.visits;
    Binding a;const auto body=Word(uint32_t(executor)+0xC),id=Word(uint32_t(executor)+0x10);
    if(!Bind(body,id,a)||a.executor!=uint32_t(executor)||!Living(a))return;
    const auto record=Word(a.system+0x10);
    if(!record||Word(record+0x42C)!=remote||Word(record+0x430)!=provoke.remoteId)return;   // its own selection only
    ++provoke.matches;
    for(unsigned i=0;i<provoke.count;++i)if(provoke.provoked[i]==id)return;
    if(provoke.count>=18)return;
    provoke.provoked[provoke.count++]=id;
    const auto before=Word(a.alert+8);
    if(before<2){setAlert(reinterpret_cast<void*>(a.alert),2);++provoke.calls;}
    AIMP_INFO("npc provoke: actor=%u selected remote player %u; alertness %u -> %u",id,provoke.remoteId,before,Word(a.alert+8));
}
// The Alien variant (npc_target.h): native logic-flag setter 385B10
// (ECX=body, index, value; RET8), index 10 = SHOULD_ATTACK at body+4246.
using FlagFn=void(__thiscall*)(void*,uint32_t,uint32_t);
FlagFn setFlag=nullptr;
constexpr uint32_t ShouldAttackIndex=10;
NpcAlienProvokeSnapshot alienProvoke;uint64_t alienProvokeDeadline=0,alienProvokeNext=0;
void AlienProvokeEnd(const char* why){alienProvoke.active=false;alienProvoke.state=why;alienProvoke.remainingMs=0;
    AIMP_INFO("alien provoke: %s remote=%u visits=%u matches=%u inRange=%u calls=%u",why,alienProvoke.remoteId,alienProvoke.visits,
        alienProvoke.matches,alienProvoke.inRange,alienProvoke.calls);}
bool Root(uint32_t body,float out[3]){__try{std::memcpy(out,reinterpret_cast<const void*>(uintptr_t(body+0x70)),12);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);}
NpcAlienDecisionSnapshot alienDecision;
NpcSenseCensus senseCensus;
void SenseCensusVisit(uintptr_t executor,uint32_t argument){
    if(argument!=1)return;
    const auto body=Word(uint32_t(executor)+0xC),id=Word(uint32_t(executor)+0x10),profile=body?Word(body+0x64):0;
    if(!body||Word(uint32_t(executor))!=base+0xEEDF24||Word(body)!=base+0xEF5D80||Word(body+0x50)!=id||!profile||!Byte(profile+0x1F))return;
    const auto kind=Word(profile+4);if(kind==0||kind>=10)return;
    auto& r=senseCensus.kinds[kind];++r.visits;
    const auto visual=Word(body+0x3160);
    if(visual){++r.visualPresent;const auto level=Word(visual+0x14);if(level<16&&level>r.visualMax)r.visualMax=level;}
    r.hidden+=Byte(body+0x2DA)!=0;r.backstage+=Byte(body+0x2DB)!=0;r.backstage2+=Byte(body+0x2DC)!=0;
    if(const auto limiter=Word(body+0x34D4)){
        r.visualLimited+=Byte(limiter+0xB4)&&!Byte(limiter+0xB5);r.allLimited+=Byte(limiter+0xC4)!=0;
        r.limiterBits=0;for(uint32_t i=0;i<16;++i)if(Byte(limiter+0xB4+i))r.limiterBits|=1u<<i;
        const auto until=Word(limiter+0x98),frozen=Word(limiter+0xA0);std::memcpy(&r.limiterUntil,&until,4);
        double now=0;const auto lo=Word(base+0x12410A8),hi=Word(base+0x12410AC);const uint64_t bits=(uint64_t(hi)<<32)|lo;std::memcpy(&now,&bits,8);
        float clock=float(now);if(frozen!=0xBF800000u)std::memcpy(&clock,&frozen,4);
        r.clock=clock;r.timeLimited+=clock<r.limiterUntil;
    }
    const auto world=Word(base+0x12F0C88),vm=world?Word(world+0x10):0;
    if(vm){const auto list=Word(vm+0x48),n=Word(vm+0x4C);
        for(uint32_t i=0;list&&i<n&&i<512;++i){const auto ctx=Word(list+i*4);if(ctx&&Word(ctx+8)==body){++r.registered;break;}}}
    r.lifeBlocked+=Byte(body+0x1122)>1;r.stateBlocked+=Word(body+0x32C)==3;
    const auto set=Word(body+0x4274),attributes=Word(body+0x1154);r.sensingSet=set;r.viewcone=0xFFFFFFFF;r.viewcones=0;r.viewRange=-1;
    if(attributes&&set<4){const uint32_t offsets[4]{0x280,0x468,0x610,0x7B8};r.viewcone=Word(attributes+offsets[set]);}
    if(world&&r.viewcone<256)if(const auto table=Word(world+0x14)){const auto entry=table+r.viewcone*20;r.viewcones=Word(entry+8);
        if(r.viewcones&&Word(entry+4)){const auto v=Word(Word(entry+4)+Word(entry+0x10)*80);std::memcpy(&r.viewRange,&v,4);}}
    const auto system=Word(body+0x34A8),record=system?Word(system+0x10):0;
    if(record){float visible=0;const auto v=Word(record+0x474);std::memcpy(&visible,&v,4);r.recordVisible+=visible>0;}
}
// Evidence hook: retail 329120, thiscall(sense, 9 args), RET 24: one sense's update.
using SenseUpdateFn=uint32_t(__thiscall*)(void*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
SenseUpdateFn originalSenseUpdate=nullptr;
uint32_t __fastcall SenseUpdate(void* sensePtr,void*,uint32_t a1,uint32_t a2,uint32_t a3,uint32_t a4,uint32_t a5,uint32_t a6,uint32_t a7,uint32_t a8,uint32_t a9){
    const auto result=originalSenseUpdate(sensePtr,a1,a2,a3,a4,a5,a6,a7,a8,a9);
    const auto sense=uint32_t(reinterpret_cast<uintptr_t>(sensePtr)),owner=Word(sense+0x68),body=owner?Word(owner+8):0;
    const auto profile=body?Word(body+0x64):0,s=Word(sense+0x64);
    if(!profile||!Byte(profile+0x1F)||s>=8||Word(body)!=base+0xEF5D80)return result;
    const auto kind=Word(profile+4);if(kind==0||kind>=10)return result;
    float strength=0,value=0;std::memcpy(&strength,&a2,4);const auto v=Word(sense+0x5C);std::memcpy(&value,&v,4);
    const auto slot=Word(body+0x3160+s*4);const int32_t level=slot?int32_t(Word(slot+0x14)):-2;
    Lock lock;auto& u=senseCensus.kinds[kind].senses[s];++u.calls;u.ok+=(result&0xFF)!=0;++u.modes[a5<5?a5:5];
    if(std::isfinite(strength)&&strength>u.maxStrength)u.maxStrength=strength;
    if(std::isfinite(value)&&value>u.maxValue)u.maxValue=value;
    if(level>u.maxLevel&&level<16)u.maxLevel=level;
    return result;
}
// Host only (the Alien's own spec+1F set); cheap reads at its own tree visit.
void AlienDecisionVisit(uintptr_t executor,uint32_t argument){
    if(argument!=1)return;
    const auto body=Word(uint32_t(executor)+0xC),id=Word(uint32_t(executor)+0x10),profile=body?Word(body+0x64):0;
    if(!body||Word(uint32_t(executor))!=base+0xEEDF24||Word(body)!=base+0xEF5D80||Word(body+0x50)!=id||Word(body+0x34D8)!=uint32_t(executor)||
       !profile||Word(profile+4)!=1||!Byte(profile+0x1F))return;
    auto& d=alienDecision;++d.visits;d.actor=id;
    const auto world=Word(base+0x12F0C88),manager=world?Word(world+8):0,array=manager&&Word(manager+0x84)?Word(manager+0x80):0;
    const auto local=array?Word(array):0;
    const auto system=Word(body+0x34A8),record=system?Word(system+0x10):0,target=record?Word(record+0x42C):0;
    const auto targetSpec=target?Word(target+0x64):0;
    d.targetId=target?Word(target+0x50):0;
    d.targetKind=!target?0:target==local?1:(targetSpec&&Byte(targetSpec+0x1C))?2:3;
    d.route=record?Word(record+0x444):0xFFFFFFFF;d.routeQuery=record?Word(record+0x420):0;
    if(record){const auto v=Word(record+0x45C);std::memcpy(&d.routeDistance,&v,4);}else d.routeDistance=-1;
    if(record&&d.routeQuery){++d.queryVisits;if(Word(d.routeQuery+4)==1){++d.queryDone;d.queryResult=Word(d.routeQuery+0xC);}}
    if(record)for(int i=0;i<3;++i){const auto o=Word(record+0x3F4+i*4),t=Word(record+0x400+i*4);
        std::memcpy(&d.queryTarget[i],&t,4);std::memcpy(&d.queryObserver[i],&o,4);}
    const auto motivation=Word(body+0x31EC),controller=Word(body+0x3498);d.motivations=d.permissions=0;
    for(uint32_t t=1;t<=35;++t){
        if(motivation&&Byte(motivation+0x1B+t))d.motivations|=1ull<<t;
        if(controller&&Byte(controller+0xB+t))d.permissions|=1ull<<t;}
    d.triggered=0;
    for(uint32_t s=0;s<8;++s){const auto l=Word(body+0x3160+s*4),g=Word(body+0x3180+s*4);
        d.level[s]=l?int32_t(Word(l+0x14)):-1;if(g&&Byte(g+0x14))d.triggered|=1u<<s;}
    d.timers=0;for(uint32_t t=0;t<16;++t){const auto x=Word(body+0x3214+t*4);if(x&&Byte(x+0x14))d.timers|=1u<<t;}
    d.flags=d.targetFlags=0;for(uint32_t i=0;i<32;++i){if(Byte(body+0x423C+i))d.flags|=1u<<i;if(target&&Byte(target+0x423C+i))d.targetFlags|=1u<<i;}
    const auto tracker=Word(body+0x3154);d.haveTarget=tracker?Byte(tracker+0x10):0;
    d.selfInVent=Byte(body+0x2B4);d.targetInVent=target?Byte(target+0x2B4):0;d.targetBusy=target?Byte(target+0x2DA):0;
    const auto factions=world?Word(world+0x34):0,faction=target?Word(target+0x2E4):32;
    d.enemy=factions&&faction<32?uint8_t((Word(factions+Word(body+0x2E4)*4)>>faction)&1):0xFF;
    const bool attack=(d.motivations>>2)&1,visual=d.level[0]>=0&&(d.triggered&1),route=record&&!d.route;   // native ATTACK_MOTIVATION = 2
    if(d.targetKind==1){++d.localVisits;d.attackLocal+=attack;d.visualLocal+=visual;d.routeLocal+=route;}
    else if(d.targetKind==2){++d.copyVisits;d.attackCopy+=attack;d.visualCopy+=visual;d.routeCopy+=route;}
}
// Evidence hook: retail 3245A0, thiscall(record, int), the target record update that
// consumes the record's finished navmesh path query (record+420) into record+444.
using RouteUpdateFn=void(__thiscall*)(void*,uint32_t);
RouteUpdateFn originalRouteUpdate=nullptr;
void __fastcall RouteUpdate(void* recordPtr,void*,uint32_t argument){
    const auto record=uint32_t(reinterpret_cast<uintptr_t>(recordPtr)),query=Word(record+0x420);
    if(query&&Word(query+4)==1){
        const auto observer=Word(record+8),target=Word(record+0x42C),profile=observer?Word(observer+0x64):0;
        if(profile&&Byte(profile+0x1F)&&Word(profile+4)<10){
            const auto r=Word(query+0xC);Lock lock;++senseCensus.kinds[Word(profile+4)].route[r<7?r:7];}
        if(profile&&Word(profile+4)==1&&Byte(profile+0x1F)&&target){
            const auto world=Word(base+0x12F0C88),manager=world?Word(world+8):0,array=manager&&Word(manager+0x84)?Word(manager+0x80):0;
            const auto local=array?Word(array):0,spec=Word(target+0x64),result=Word(query+0xC);
            Lock lock;auto& d=alienDecision;
            if(target==local)++d.routeResultLocal[result<7?result:7];
            else if(spec&&Byte(spec+0x1C)){++d.routeResultCopy[result<7?result:7];
                for(int i=0;i<3;++i){const auto v=Word(query+0x14+i*4);std::memcpy(&d.routeEnd[i],&v,4);}}
        }
    }
    originalRouteUpdate(recordPtr,argument);
}
void HumanEnd(const char* why){human.active=false;human.state=why;human.remainingMs=0;humanRelease=false;
    AIMP_INFO("human hostile: %s actor=%u remote=%u visits=%u forces=%u alertCalls=%u relationHits=%u",why,human.actorId,human.remoteId,
        human.visits,human.forces,human.alertCalls,human.relationHits);}
// The human's own behaviour-tree visit (argument 1). Caller holds the lock.
void HumanHostileVisit(uintptr_t executor,uint32_t argument){
    if(!human.active||argument!=1)return;
    if(CharacterSpawnGeneration()!=human.generation){HumanEnd("generation_changed_no_write");return;}
    const auto now=GetTickCount64();
    const auto body=Word(uint32_t(executor)+0xC),id=Word(uint32_t(executor)+0x10);
    if(Word(uint32_t(executor))!=base+0xEEDF24||!body||Word(body+0x34D8)!=uint32_t(executor)||Word(body+0x50)!=id)return;
    if(human.actorBody&&body!=human.actorBody)return;   // one actor per lease
    const auto system=Word(body+0x34A8),alert=Word(body+0x34CC);
    const bool bound=HumanSimulated(body)&&system&&alert&&Word(system+4)==body+0x33E0&&Word(alert+4)==body+0x33E0;
    if(humanRelease||now>=humanDeadline){
        // Release on the forced actor's own visit: only the record this lever installed.
        if(bound&&human.forcedRecord&&Word(system+0xC)==human.forcedRecord){clearTarget(reinterpret_cast<void*>(system));++human.released;}
        HumanEnd(humanRelease?"released":"lease_expired");return;
    }
    const auto remote=human.remote;
    if(Word(remote)!=base+0xEF5D80||Word(remote+0x50)!=human.remoteId||!(Word(remote+0x33C)&0xffff)){HumanEnd("remote_player_gone_no_write");return;}
    if(!bound)return;
    ++human.visits;
    human.actorBody=body;human.actorId=id;human.remainingMs=uint32_t(humanDeadline-now);
    const auto forced=Word(system+0xC);
    const bool ours=forced&&forced==human.forcedRecord&&Word(forced+0x42C)==remote&&Word(forced+0x430)==human.remoteId;
    if(!ours&&now>=humanNextForce){
        humanNextForce=now+1000;
        if(forced&&forced!=human.forcedRecord){human.state="foreign_forced_target";return;}
        setTarget(reinterpret_cast<void*>(system),reinterpret_cast<void*>(remote));++human.forces;
        human.forcedRecord=Word(system+0xC);
        AIMP_INFO("human hostile: forced actor=%u target=copy %u record=%08X",id,human.remoteId,human.forcedRecord);
    }
    const auto selected=Word(system+0x10);human.selectedId=selected?Word(selected+0x430):0;
    if(selected&&Word(selected+0x42C)==remote)++human.matches;
    if(setAlert&&Word(alert+8)<2&&now>=humanNextAlert){
        humanNextAlert=now+1000;setAlert(reinterpret_cast<void*>(alert),2);++human.alertCalls;
        AIMP_INFO("human hostile: actor=%u alertness -> %u",id,Word(alert+8));
    }
    human.currentAlert=Word(alert+8);
    human.state=human.currentAlert==2?"hostile":"forcing";
}
// Alertness lever (npc_target.h NpcAlertQueue). Caller holds the lock.
NpcAlertSnapshot alertLever;uint64_t alertDeadline=0;
void AlertVisit(uintptr_t executor,uint32_t argument){
    if(!alertLever.active||argument!=1||!setAlert)return;
    const auto now=GetTickCount64();
    if(CharacterSpawnGeneration()!=alertLever.generation){alertLever.active=false;alertLever.state="generation_changed_no_write";return;}
    if(now>=alertDeadline){alertLever.active=false;alertLever.state=alertLever.applied==alertLever.count?"applied":"lease_expired";alertLever.remainingMs=0;return;}
    alertLever.remainingMs=uint32_t(alertDeadline-now);
    const auto body=Word(uint32_t(executor)+0xC),id=Word(uint32_t(executor)+0x10);
    if(!body||Word(uint32_t(executor))!=base+0xEEDF24||Word(body)!=base+0xEF5D80||Word(body+0x50)!=id||Word(body+0x34D8)!=uint32_t(executor))return;
    for(uint32_t i=0;i<alertLever.count;++i){auto& r=alertLever.rows[i];
        if(r.id!=id||r.applied)continue;
        const auto spec=Word(body+0x64),kind=spec?Word(spec+4):0,alert=Word(body+0x34CC);
        if(kind<2||kind>9||Byte(spec+0x1F)!=1||Byte(spec+0x1C)||!(Word(body+0x33C)&0xffff)||Byte(body+0x297)||!alert||Word(alert+4)!=body+0x33E0)return;
        r.kind=kind;r.before=Word(alert+8);
        setAlert(reinterpret_cast<void*>(alert),r.level);
        r.after=Word(alert+8);r.applied=true;++alertLever.applied;
        alertLever.state=alertLever.applied==alertLever.count?"applied":"applying";
        AIMP_INFO("npc alert lever: actor=%u kind=%u alertness %u -> %u (requested %u; no target, relation or player write)",id,kind,r.before,r.after,r.level);
        return;
    }
}
struct PendingGrab {uint32_t body=0,id=0,generation=0;float distance=0;};
thread_local PendingGrab pendingGrab;
// Behaviour-tree executor visit of the Alien itself (argument 1), like ProvokeVisit.
void AlienProvokeVisit(uintptr_t executor,uint32_t argument){
    if(!alienProvoke.active||argument!=1||!setFlag)return;
    if(CharacterSpawnGeneration()!=alienProvoke.generation){AlienProvokeEnd("generation_changed_no_write");return;}
    const auto now=GetTickCount64();
    if(now>=alienProvokeDeadline){AlienProvokeEnd("lease_expired");return;}
    alienProvoke.remainingMs=uint32_t(alienProvokeDeadline-now);
    const auto remote=alienProvoke.remote;
    if(Word(remote)!=base+0xEF5D80||Word(remote+0x50)!=alienProvoke.remoteId||!(Word(remote+0x33C)&0xffff)){AlienProvokeEnd("remote_player_gone_no_write");return;}
    const auto body=Word(uint32_t(executor)+0xC),id=Word(uint32_t(executor)+0x10),profile=body?Word(body+0x64):0;
    if(!body||Word(uint32_t(executor))!=base+0xEEDF24||Word(body)!=base+0xEF5D80||Word(body+0x50)!=id||Word(body+0x34D8)!=uint32_t(executor)||
       !profile||Word(profile+4)!=1||!(Word(body+0x33C)&0xffff)||Byte(body+0x297))return;
    ++alienProvoke.visits;
    const auto system=Word(body+0x34A8),record=system?Word(system+0x10):0;
    if(!record||Word(record+0x42C)!=remote||Word(record+0x430)!=alienProvoke.remoteId)return;   // its own selection only
    ++alienProvoke.matches;
    const auto selector=Word(body+0x34B4);uint32_t available=0;
    if(selector){
        for(uint32_t t=0;t<7;++t)if(Byte(selector+8+t))available|=1u<<t;
        const auto table=Word(selector+0x1C0),n=table?Word(table+8):0;uint32_t b4=0,b2=0,both=0;
        for(uint32_t i=0;i<n&&i<26;++i){const auto f=Byte(selector+0x20+i*0x10);b4+=(f&4)?1:0;b2+=(f&2)?1:0;both+=(f&6)==6?1:0;}
        alienProvoke.entries=n;alienProvoke.matchBits=b4;alienProvoke.clearBits=b2;alienProvoke.bothBits=both;
    }
    alienProvoke.available=available;
    alienProvoke.alienBusy=Byte(body+0x2DA);alienProvoke.alienLow=Byte(body+0x2B4);alienProvoke.targetLow=Byte(remote+0x2B4);
    const auto special=Word(remote+0x31C),remoteSpec=Word(remote+0x64);
    alienProvoke.targetSpecial=special?Byte(special+0x48):0;alienProvoke.targetLocal=remoteSpec?Byte(remoteSpec+0x1F):0xFF;
    float a[3]{},b[3]{};if(!Root(body,a)||!Root(remote,b))return;
    const float d=std::sqrt((a[0]-b[0])*(a[0]-b[0])+(a[1]-b[1])*(a[1]-b[1])+(a[2]-b[2])*(a[2]-b[2]));
    alienProvoke.lastDistance=d;alienProvoke.lastActor=id;
    if(d>AlienProvokeRangeM)return;
    ++alienProvoke.inRange;if(available)++alienProvoke.inRangeAvailable;
    if(alienProvoke.grab){
        // The native begin runs after this visit releases the lock (NpcTargetVisit).
        if(d>AlienGrabRangeM||Byte(body+0x2DA)||now<alienProvokeNext)return;
        // Not while the Alien's own action18/backstage sequence runs (npc_target.h AlienGrabLeverDefers).
        const auto action=Word(body+0x36C),vt=action?Word(action):0;
        if(vt&&AlienGrabLeverDefers(vt-base)){++alienProvoke.grabDeferred;alienProvoke.grabDeferredAction=vt-base;return;}
        alienProvokeNext=now+1000;++alienProvoke.grabCalls;pendingGrab={body,id,alienProvoke.generation,d};
        return;
    }
    // Only while its own selector admits a melee attack (byte +D, "any", from
    // 2D5C60): the flagged branch tests exactly that once, then idles 0.5 s and
    // clears the flag (ALIEN_BEHAVE.XML ATTACK_CORE_BRANCH).
    if(!(available&(1u<<5))||Byte(body+0x423C+ShouldAttackIndex)||now<alienProvokeNext)return;
    setFlag(reinterpret_cast<void*>(uintptr_t(body)),ShouldAttackIndex,1);++alienProvoke.calls;alienProvokeNext=now+1000;
    AIMP_INFO("alien provoke: actor=%u selected remote player %u at %.2f m; SHOULD_ATTACK %u",id,alienProvoke.remoteId,d,Byte(body+0x423C+ShouldAttackIndex));
}
}
const char* NpcProvokeRemoteQueue(uintptr_t remote,uint32_t remoteId,uint32_t generation,uint32_t seconds){
    Lock lock;if(!installed||!setAlert)return "alert_api_unavailable";
    if(provoke.active)return "provoke_already_active";
    if(!generation||generation!=CharacterSpawnGeneration()||!remote||!remoteId||!seconds||seconds>120)return "provoke_identity_refused";
    const auto r=uint32_t(remote);
    if(Word(r)!=base+0xEF5D80||Word(r+0x50)!=remoteId||!(Word(r+0x33C)&0xffff))return "provoke_identity_refused";
    provoke={};provoke.active=true;provoke.state="armed";provoke.generation=generation;provoke.remote=r;provoke.remoteId=remoteId;
    provokeDeadline=GetTickCount64()+uint64_t(seconds)*1000;provoke.remainingMs=seconds*1000;
    AIMP_INFO("npc provoke: armed %us for androids selecting remote player %u body=%08X",seconds,remoteId,r);
    return "armed";
}
void NpcProvokeCancel(){Lock lock;if(provoke.active)ProvokeEnd("cancelled");}
NpcProvokeSnapshot NpcProvokeRead(){Lock lock;return provoke;}
const char* NpcAlienProvokeQueue(uintptr_t remote,uint32_t remoteId,uint32_t generation,uint32_t seconds,bool grab){
    Lock lock;if(!installed||!setFlag)return "flag_api_unavailable";
    if(alienProvoke.active)return "provoke_already_active";
    if(!generation||generation!=CharacterSpawnGeneration()||!remote||!remoteId||!seconds||seconds>300)return "provoke_identity_refused";
    const auto r=uint32_t(remote);
    if(Word(r)!=base+0xEF5D80||Word(r+0x50)!=remoteId||!(Word(r+0x33C)&0xffff))return "provoke_identity_refused";
    alienProvoke={};alienProvoke.active=true;alienProvoke.state="armed";alienProvoke.generation=generation;alienProvoke.remote=r;alienProvoke.remoteId=remoteId;
    alienProvoke.grab=grab;
    alienProvokeDeadline=GetTickCount64()+uint64_t(seconds)*1000;alienProvokeNext=0;alienProvoke.remainingMs=seconds*1000;
    AIMP_INFO("alien provoke: armed %us (%s) for an Alien selecting player %u body=%08X within %.1f m",seconds,grab?"grab":"flag",remoteId,r,
        grab?AlienGrabRangeM:AlienProvokeRangeM);
    return "armed";
}
void NpcAlienProvokeCancel(){Lock lock;if(alienProvoke.active)AlienProvokeEnd("cancelled");}
const char* NpcHumanHostileQueue(uintptr_t remote,uint32_t remoteId,uint32_t generation,uint32_t seconds,uint32_t pairLeaf,uint32_t pairParent){
    Lock lock;if(!installed||!setTarget||!clearTarget)return "target_api_unavailable";
    if(!relationInstalled)return "target_relation_hooks_unavailable";
    if(human.active)return "human_hostile_already_active";
    if(!generation||generation!=CharacterSpawnGeneration()||!remote||!remoteId||!seconds||seconds>600)return "human_hostile_identity_refused";
    const auto r=uint32_t(remote);
    if(Word(r)!=base+0xEF5D80||Word(r+0x50)!=remoteId||!(Word(r+0x33C)&0xffff))return "human_hostile_identity_refused";
    human={};human.active=true;human.state="armed";human.generation=generation;human.remote=r;human.remoteId=remoteId;
    human.pairLeaf=pairLeaf;human.pairParent=pairParent;humanRelease=false;
    humanDeadline=GetTickCount64()+uint64_t(seconds)*1000;humanNextForce=humanNextAlert=0;human.remainingMs=seconds*1000;
    AIMP_INFO("human hostile: armed %us for a simulated human (pair %08X:%08X) against player %u body=%08X",seconds,pairLeaf,pairParent,remoteId,r);
    return "armed";
}
void NpcHumanHostileCancel(){Lock lock;if(human.active){if(human.actorBody)humanRelease=true;else HumanEnd("cancelled");}}
NpcHumanHostileSnapshot NpcHumanHostileRead(){Lock lock;return human;}
const char* NpcIgnorePlayers(bool on){oneIgnored=0;bothIgnored=on;return on?"players_ignored":"players_not_ignored";}
const char* NpcIgnoreOne(bool host){oneIgnored=host?1:2;bothIgnored=false;return host?"host_ignored":"client_ignored";}
const char* NpcAlertQueue(uint32_t id,uint32_t level,uint32_t generation,uint32_t seconds){
    Lock lock;if(!installed||!setAlert)return "alert_api_unavailable";
    if(!id||id==1||level>2||!seconds||seconds>120||!generation||generation!=CharacterSpawnGeneration())return "alert_identity_refused";
    if(!alertLever.active||alertLever.generation!=generation){alertLever={};alertLever.generation=generation;}
    for(uint32_t i=0;i<alertLever.count;++i)if(alertLever.rows[i].id==id&&!alertLever.rows[i].applied)return "alert_already_queued";
    if(alertLever.count>=8)return "alert_capacity";
    alertLever.rows[alertLever.count++]={id,0,level,0,0,false};
    alertLever.active=true;alertLever.state="queued";alertDeadline=GetTickCount64()+uint64_t(seconds)*1000;alertLever.remainingMs=seconds*1000;
    AIMP_INFO("npc alert lever: queued actor=%u alertness %u for %us",id,level,seconds);
    return "queued";
}
NpcAlertSnapshot NpcAlertRead(){Lock lock;return alertLever;}
NpcAlienProvokeSnapshot NpcAlienProvokeRead(){Lock lock;return alienProvoke;}
NpcAlienDecisionSnapshot NpcAlienDecisionRead(){Lock lock;return alienDecision;}
NpcSenseCensus NpcSenseCensusRead(){Lock lock;return senseCensus;}
void NpcTargetInstall(){
    Lock lock;if(installed)return;base=uint32_t(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    // RVA 32AFB0 / 2D75D0, including their build-specific SEH handler RVAs.
    const uint8_t start[]={0x6A,0xFF,0x68,0x70,0xAD,0x12};
    const uint8_t stop[]={0x6A,0xFF,0x68,0xE8,0xC2,0x12};
    // Handler pointers are relocated: compare opcodes and the relocated values.
    if(Byte(base+0x32AFB0)!=start[0]||Byte(base+0x32AFB1)!=start[1]||Byte(base+0x32AFB2)!=start[2]||Word(base+0x32AFB3)!=base+0xD2AD70||
       Byte(base+0x2D75D0)!=stop[0]||Byte(base+0x2D75D1)!=stop[1]||Byte(base+0x2D75D2)!=stop[2]||Word(base+0x2D75D3)!=base+0xD2C2E8||
       Word(base+0x32AFCC)!=0x850C478B)return;
    setTarget=reinterpret_cast<SetFn>(base+0x32AFB0);clearTarget=reinterpret_cast<ClearFn>(base+0x2D75D0);installed=true;
    if(Byte(base+0x3202F0)==0xE9&&Word(base+0x3202F1)==uint32_t(0x320090-0x3202F5))setAlert=reinterpret_cast<AlertFn>(base+0x3202F0);
    // 385B10: push esi; push edi; mov edi,[esp+0C]; mov esi,ecx ... mov [edi+esi+423C],bl ... ret 8.
    if(Word(base+0x385B10)==0x7C8B5756&&Word(base+0x385B14)==0xF18B0C24&&Word(base+0x385B4C)==0x3C379C88&&(Word(base+0x385B56)&0xFFFFFF)==0x0008C2)
        setFlag=reinterpret_cast<FlagFn>(base+0x385B10);
    // 3245A0: push -1; push handler(D2FEC8); mov eax,fs:[0] (evidence hook, twin builds read it).
    if(Byte(base+0x3245A0)==0x6A&&Byte(base+0x3245A1)==0xFF&&Byte(base+0x3245A2)==0x68&&Word(base+0x3245A3)==base+0xD2FEC8)
        HookFunction(reinterpret_cast<void*>(base+0x3245A0),reinterpret_cast<void*>(&RouteUpdate),reinterpret_cast<void**>(&originalRouteUpdate));
    // 329120: mov eax,fs:[0]; push -1; push handler(D2AC70) (evidence hook, twin builds read it).
    if(Word(base+0x329120)==0x0000A164&&Byte(base+0x329126)==0x6A&&Byte(base+0x329127)==0xFF&&Byte(base+0x329128)==0x68&&Word(base+0x329129)==base+0xD2AC70)
        HookFunction(reinterpret_cast<void*>(base+0x329120),reinterpret_cast<void*>(&SenseUpdate),reinterpret_cast<void**>(&originalSenseUpdate));
    if(Word(base+0x37A800)==0x0424548B&&Word(base+0x37A790)==0x0424448B){
        const bool candidate=HookFunction(reinterpret_cast<void*>(base+0x37A800),reinterpret_cast<void*>(&Candidate),reinterpret_cast<void**>(&originalCandidate));
        const bool enemy=HookFunction(reinterpret_cast<void*>(base+0x37A790),reinterpret_cast<void*>(&Enemy),reinterpret_cast<void**>(&originalEnemy));
        relationInstalled=candidate&&enemy;
    }
    // Retail32F730: ECX=candidate manager, one bool stack slot, RET4.
    // Reset optional senses limiters=false; no guessed raw memory flag writes.
    if(Byte(base+0x32F730)==0x6A&&Byte(base+0x32F731)==0xFF&&Byte(base+0x32F732)==0x68&&
       Word(base+0x32F733)==base+0xD2FEC8&&Byte(base+0x32F8DA)==0xC2&&Byte(base+0x32F8DB)==4&&Byte(base+0x32F8DC)==0)
        resetSenses=reinterpret_cast<ResetSensesFn>(base+0x32F730);
    // A3D0 is a target-system thiscall getter.2F5770 is the node predicate:
    // ECX=node, stack(actor, argument), RET8; preserve native eligibility.
    if(relationInstalled&&Word(base+0xA3D0)==0xF98B5756&&Word(base+0x2F5770)==0x5308EC83){
        const bool get=HookFunction(reinterpret_cast<void*>(base+0xA3D0),reinterpret_cast<void*>(&DuelGet),reinterpret_cast<void**>(&originalGet));
        const bool allowed=HookFunction(reinterpret_cast<void*>(base+0x2F5770),reinterpret_cast<void*>(&DuelAllowed),reinterpret_cast<void**>(&originalAllowed));
        duelHooks=get&&allowed;
    }
}
const char* NpcTargetQueue(uintptr_t body,uint32_t id,uint32_t victimId,uint32_t generation,bool hostile,bool attack){
    Lock lock;if(!installed)return "target_api_unavailable";if(state.active||duel.active)return "target_trial_active";
    if(attack&&(!hostile||!setAlert))return "attack_requires_hostility_and_alert_api";
    if(hostile&&!relationInstalled)return "target_relation_hooks_unavailable";
    if(!generation||generation!=CharacterSpawnGeneration()||id==victimId)return "target_identity_refused";
    Binding a,v;uint32_t found=0;unsigned matches=0;
    for(unsigned i=0;i<18;++i){auto b=Word(base+0x1307A48+i*0xB0);if(b&&Word(b+0x50)==victimId){found=b;++matches;}}
    if(matches!=1||!Bind(uint32_t(body),id,a)||!Bind(found,victimId,v)||!Living(a)||!Living(v))return "target_identity_refused";
    if(attack&&(!a.alert||a.alert==v.alert||Word(a.alert+4)!=a.body+0x33E0||Word(a.alert+8)>2))return "alert_owner_refused";
    if(Word(a.system+0xC))return "existing_forced_target_refused";
    actor=a;victim=v;state={};state.available=installed;state.active=true;state.state="queued";
    state.actor=a.body;state.victim=v.body;state.actorId=id;state.victimId=victimId;state.generation=generation;state.hostile=hostile;
    state.attack=attack;state.originalAlert=state.currentAlert=a.alert?Word(a.alert+8):0;
    cancel=false;deadline=GetTickCount64()+5000;return "queued";
}
void NpcTargetCancel(){Lock lock;if(state.active)cancel=true;if(duel.active)duelCancel=true;}
static void NpcTargetVisitLocked(uintptr_t executor,uint32_t argument);
// The grab lever's native begin (2DC310 and its callbacks) never runs under
// this module's lock; the result is recorded only for the same lease.
static void AlienGrabAfterVisit(){
    const auto g=pendingGrab;pendingGrab={};
    if(!g.body)return;
    const char* refused=NpcPairedNativeHostAlienGrab(g.body);
    Lock lock;
    if(alienProvoke.active&&alienProvoke.grab&&alienProvoke.generation==g.generation){
        alienProvoke.grabResult=refused?refused:"begun";if(!refused)++alienProvoke.grabBegun;}
    AIMP_INFO("alien grab lever: actor=%u copy %u at %.2f m: %s",g.id,alienProvoke.remoteId,g.distance,refused?refused:"begun");
}
void NpcTargetVisit(uintptr_t executor,uint32_t argument){
    NpcTargetVisitLocked(executor,argument);
    AlienGrabAfterVisit();
    AlienHidingProbeVisit(executor,argument);
}
static void NpcTargetVisitLocked(uintptr_t executor,uint32_t argument){
    Lock lock;DuelVisit(executor,argument);ProvokeVisit(executor,argument);AlienDecisionVisit(executor,argument);SenseCensusVisit(executor,argument);
    AlienProvokeVisit(executor,argument);HumanHostileVisit(executor,argument);AlertVisit(executor,argument);
    if(!state.active||applying)return;
    struct Applying{Applying(){applying=true;}~Applying(){applying=false;}} guard;
    if(CharacterSpawnGeneration()!=state.generation){End("generation_changed_no_write");return;}
    if(executor!=actor.executor||argument!=1)return;
    ++state.visits;
    if(!Same(actor)){End("actor_changed_no_write");return;}
    auto now=GetTickCount64();
    const auto selected=Word(actor.system+0x10);state.selectedId=selected?Word(selected+0x430):0;
    if(cancel||(GetAsyncKeyState(VK_F10)&0x8000)||now>=deadline||!Same(victim)||!Living(actor)||!Living(victim)){
        Release(cancel?"released":now>=deadline?"timeout":"identity_health_or_F10_release");return;
    }
    if(!state.starts){
        if(Word(actor.system+0xC)){End("existing_forced_target_refused");return;}
        setTarget(reinterpret_cast<void*>(actor.system),reinterpret_cast<void*>(victim.body));++state.starts;
        state.forcedRecord=Word(actor.system+0xC);
        if(!Record(state.forcedRecord)){End("native_target_not_verified");return;}
        state.state="forced";deadline=now+10000;
        AIMP_INFO("npc target: forced actor=%u victim=%u record=%08X scopedHostility=%d; no attacker lock or alliance writes",actor.id,victim.id,state.forcedRecord,state.hostile);
    }else if(Word(actor.system+0xC)!=state.forcedRecord||!Record(state.forcedRecord)){Release("ownership_lost_no_write");return;}
    // Never escalate while the ordinary selected target still points at the player.
    if(state.attack&&!state.alertCalls&&selected==state.forcedRecord&&Record(selected)){
        if(Word(actor.alert+8)!=state.originalAlert){Release("alert_changed_before_escalation");return;}
        setAlert(reinterpret_cast<void*>(actor.alert),2);++state.alertCalls;
        if(CharacterSpawnGeneration()!=state.generation||!Same(actor)){End("changed_during_alert_call_no_write");return;}
        state.currentAlert=Word(actor.alert+8);
        if(state.currentAlert!=2){Release("aggression_refused");return;}
        state.state="aggressive";
    }
    state.remainingMs=uint32_t(deadline-now);
}
NpcTargetSnapshot NpcTargetRead(){Lock lock;auto s=state;s.available=installed;return s;}
const char* NpcDuelQueue(uintptr_t body,uint32_t id,uint32_t victimId,uintptr_t player,uint32_t generation){
    Lock lock;
    if(!installed||!relationInstalled||!duelHooks||!setAlert)return "duel_api_unavailable";
    if(state.active||duel.active)return "target_trial_active";
    if(!generation||generation!=CharacterSpawnGeneration()||id==victimId||id==1||victimId==1)return "duel_identity_refused";
    Binding a,v;uint32_t found=0;unsigned matches=0;
    for(unsigned i=0;i<18;++i){auto b=Word(base+0x1307A48+i*0xB0);if(b&&Word(b+0x50)==victimId){found=b;++matches;}}
    if(matches!=1||!Bind(uint32_t(body),id,a)||!Bind(found,victimId,v)||!Living(a)||!Living(v)||a.system==v.system||a.alert==v.alert)return "duel_identity_refused";
    if(Word(a.system+0xC)||Word(v.system+0xC))return "existing_forced_target_refused";
    if(Word(a.alert+8)>2||Word(v.alert+8)>2)return "duel_alert_refused";
    uint32_t playerEntry=0;unsigned playerMatches=0;
    for(unsigned i=0;i<18;++i){const auto entry=base+0x1307A48+i*0xB0;if(Word(entry)==player){playerEntry=entry;++playerMatches;}}
    if(!player||playerMatches!=1||Word(uint32_t(player))!=base+0xEF5D80||!Word(uint32_t(player)+0x50)||player==body||player==found||
       !(Word(uint32_t(player)+0x33C)&0xffff)||Byte(uint32_t(player)+0x297))return "duel_player_refused";
    duelPlayerEntry=playerEntry;duelPlayer=uint32_t(player);duelPlayerId=Word(duelPlayer+0x50);playerA=Word(duelPlayer+0x54);playerB=Word(duelPlayer+0x58);playerLink=Word(duelPlayer+0x7C8);
    if(!playerA||!playerB||!playerLink)return "duel_player_refused";
    combatants[0]=a;combatants[1]=v;duel={};duel.available=true;duel.active=true;duel.state="queued";duel.generation=generation;
    for(int i=0;i<2;++i){auto& row=duel.sides[i];row.id=combatants[i].id;row.body=combatants[i].body;row.originalAlert=row.currentAlert=Word(combatants[i].alert+8);}
    duelCancel=false;mutualSince=0;duelDeadline=GetTickCount64()+30000;return "queued";
}
const char* NpcDuelAttack(){
    Lock lock;
    if(!duel.active||duelCancel||duel.attack)return "duel_not_ready";
    if(!Mutual()||!mutualSince||GetTickCount64()-mutualSince<1000)return "duel_selection_not_stable";
    duel.attack=true;duel.state="attack_armed";return "armed";
}
const char* NpcDuelCalm(){
    Lock lock;
    if(!resetSenses)return "calm_api_unavailable";
    if(!duel.active||duelCancel||duel.calmRequested||!Mutual())return "duel_not_ready";
    duel.calmRequested=true;duelCancel=true;return "cancel_queued";
}
void NpcDuelCancel(){Lock lock;if(duel.active)duelCancel=true;}
NpcDuelSnapshot NpcDuelRead(){Lock lock;auto result=duel;result.calmAvailable=resetSenses!=nullptr;result.available=duelHooks&&relationInstalled&&installed&&setAlert;return result;}

}
