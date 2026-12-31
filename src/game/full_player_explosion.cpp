#include "game/full_player_explosion.h"
#include "game/full_player_thrown.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/character_spawn.h"
#include "game/native_event_relay.h"
#include "game/own_acts.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace aimp {namespace {
// AI.exe SHA256 dde66521798aae8c39ed4e7a3400f561fcecfff83619d1426b9e0cedf5819a90.
// Native eight-slot manager is global12F0C84; each slot has stride34.
uintptr_t base=0;bool installed=false,attempted=false,polling=false;
FullPlayerExplosionSnapshot stats;
using Begin=void(__thiscall*)(void*,uint32_t,uint32_t,float,float,float,uint32_t);
using Collect=void(__thiscall*)(void*,void*,float,float,float,float);
using Append=uintptr_t(__thiscall*)(void*,const uintptr_t*);
using Origin=const float*(__thiscall*)(void*,float*);
using Damage=void(__thiscall*)(void*,uintptr_t,float);
using Packet=void(__thiscall*)(void*,const void*,unsigned);
using Poll=void(__thiscall*)(void*);
Begin originalBegin=nullptr;Collect originalCollect=nullptr;Damage originalDamage=nullptr;
Packet originalPacket=nullptr;Poll originalPoll=nullptr;Append append=nullptr;
bool Copy(uintptr_t at,void* out,size_t size){__try{std::memcpy(out,reinterpret_cast<void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* value){return at&&Copy(at,value,4);}
uint32_t Word(uintptr_t at){uint32_t value=0;Read(at,&value);return value;}
struct Execution {CRITICAL_SECTION* lock=nullptr;bool valid=false;
    Execution(){if(!base)return;const auto manager=Word(base+0x134EF40);if(!manager)return;
        lock=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(lock);valid=Word(base+0x134EF40)==manager;}
    ~Execution(){if(lock)LeaveCriticalSection(lock);}};
struct Lease {
    bool used=false,busy=false,closing=false,known=false;
    uintptr_t slot=0,world=0,manager=0,pool=0,explosions=0,source=0;
    FullPlayerNativeContext owner{};uint64_t peer=0,epoch=0;
    uint32_t first=0,second=0,ammo=0,started=0,sourceId=0,sourceFirst=0,sourceSecond=0;
    float origin[3]{};
};
Lease leases[8]{};thread_local Lease* collecting=nullptr;
struct Blast {unsigned n=0;uint32_t tick=0,ammo=0,npc=0,struck=0,level=0;uintptr_t slot=0;const char* by="";float at[3]{},npcAt[3]{};float apart=-1,reached=-1,gauge=0;bool owned=false;};
std::atomic<bool> copyMisses{false};   // twin only
Blast blasts[8]{};unsigned blastCount=0;   // under Execution
float Real(uintptr_t at){float v=0;return Copy(at,&v,4)&&std::isfinite(v)?v:0.f;}
void Observe(uintptr_t slot,const char* by,float x,float y,float z,uint32_t ammo){
    auto& b=blasts[blastCount%8];b=Blast{};b.n=++blastCount;b.tick=GetTickCount();b.ammo=ammo;b.slot=slot;b.by=by;b.at[0]=x;b.at[1]=y;b.at[2]=z;
    bool alien=false;
    for(unsigned i=0;i<18;++i){const auto body=Word(base+0x1307A48+i*0xB0);
        if(!body||Word(body)!=base+0xEF5D80)continue;
        const auto spec=Word(body+0x64),kind=Word(spec+4);float at[3]{};
        if(!spec||!kind||!Copy(body+0x70,at,sizeof(at)))continue;
        const float dx=at[0]-x,dy=at[1]-y,dz=at[2]-z,d=std::sqrt(dx*dx+dy*dy+dz*dz);
        if(!std::isfinite(d)||(b.npc&&(alien?kind!=1||d>=b.apart:kind!=1&&d>=b.apart)))continue;
        uint8_t owned=0;Copy(spec+0x1F,&owned,1);const auto gauge=Word(body+0x4234);
        alien=kind==1;b.npc=Word(body+0x50);std::memcpy(b.npcAt,at,sizeof(at));b.apart=d;b.owned=owned!=0;b.gauge=gauge?Real(gauge+0x68):0;b.level=gauge?Word(gauge+0x74):0;}
    if(b.n<=200||b.n%50==0)AIMP_INFO("blast %u: ammo %u by %s at %.2f,%.2f,%.2f; %s id %u at %.2f,%.2f,%.2f, %.2f m off, %s here, retreat gauge %.0f (level %u)",b.n,ammo,by,x,y,z,
        alien?"the Alien":"nearest NPC",b.npc,b.npcAt[0],b.npcAt[1],b.npcAt[2],b.apart,b.owned?"owned":"a replica",b.gauge,b.level);
}
const char* ThrownBy(uint32_t first,uint32_t second){FullPlayerNativeContext owner;uintptr_t source=0;
    if(!FullPlayerThrownSourcePair(first,second,owner,source))return "nobody known";return !source?"a player gone":source==owner.body?"the partner's copy":"this player";}
void Reached(uintptr_t slot,uintptr_t victim,float distance){
    const auto spec=victim?Word(victim+0x64):0;if(!spec||!Word(spec+4))return;
    for(unsigned i=0;i<8;++i){auto& b=blasts[(blastCount+7-i)%8];if(!b.n||b.slot!=slot)continue;
        const auto id=Word(victim+0x50);if(id==b.npc){b.struck=id;b.reached=distance;}
        if(b.n<=200||b.n%50==0)AIMP_INFO("blast %u: strikes id %u at %.2f m, %u ms after it went off",b.n,id,distance,unsigned(GetTickCount()-b.tick));
        return;}
}
struct Dispatch {Lease* lease=nullptr;uintptr_t victim=0;uint32_t victimId=0,first=0,second=0;};
thread_local Dispatch* dispatch=nullptr;
thread_local bool packetDispatch=false;
bool Same(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){return a.base==b.base&&a.body==b.body&&a.id==b.id&&
    a.inventory==b.inventory&&a.local==b.local&&a.localId==b.localId&&a.generation==b.generation;}
bool World(const Lease& l){return l.world&&l.manager&&l.pool&&l.explosions&&l.owner.generation==CharacterSpawnGeneration()&&l.world==Word(base+0x12F0C88)&&
    l.manager==Word(base+0x134EF40)&&l.pool==Word(base+0x134EF3C)&&l.explosions==Word(base+0x12F0C84);}
bool Bodies(const Lease& l){FullPlayerNativeContext now;
    return World(l)&&FullPlayerCopyContext(now,false)&&Same(l.owner,now)&&
        Word(now.body)==base+0xEF5D80&&Word(now.body+0x50)==now.id&&Word(now.local)==base+0xEF5D80&&Word(now.local+0x50)==now.localId;}
bool Active(const Lease& l){if(stats.failed||l.closing||!Bodies(l))return false;const auto s=FullPlayerRemoteGetSnapshot();
    return s.active&&s.bound&&s.verified&&!s.restartRequired&&s.peerId==l.peer&&s.epoch==l.epoch&&s.generation==l.owner.generation;}
bool Slot(const Lease& l){uint32_t first=0,second=0,ammo=0;float origin[3]{};
    return l.used&&World(l)&&Read(l.slot+0x18,&first)&&first==l.first&&Read(l.slot+0x1C,&second)&&second==l.second&&
        Read(l.slot+0x2C,&ammo)&&ammo==l.ammo&&Copy(l.slot+0x20,origin,sizeof(origin))&&!std::memcmp(origin,l.origin,sizeof(origin));}
void Fault(const char* reason){if(!stats.failed){stats.failed=true;stats.reason=reason;AIMP_WARN("full-player explosion: %s",reason);}}
void Sweep(){for(auto& l:leases){if(!l.used||l.busy||polling)continue;
    if(!Slot(l)){Fault("native_explosion_slot_lifetime_changed");continue;}
    uint32_t active=0,pending=0;
    if(!Read(l.slot,&active)||!Read(l.slot+0x10,&pending)){Fault("native_explosion_retirement_unreadable");continue;}
    if(!(active&255)&&!pending){l={};++stats.retired;continue;}
    // The lease holds plain values for attribution only. A query slow to
    // retire (load hitch) stops attributing and keeps waiting for the slot;
    // a changed or reused slot still faults above / in Start.
    if(uint32_t(GetTickCount()-l.started)>5000&&!l.closing)l.closing=true;
}}
Lease* Find(uintptr_t slot){for(auto& l:leases)if(l.used&&l.slot==slot)return &l;return nullptr;}
bool Pin(Lease& l,uintptr_t slot,uint32_t first,uint32_t second,uint32_t ammo){
    FullPlayerNativeContext owner;uintptr_t source=0;const bool known=FullPlayerThrownSourcePair(first,second,owner,source);
    if(known&&!source)return false;
    if(!known&&!FullPlayerCopyContext(owner,false))return false;
    if(!known)source=0;
    const auto s=FullPlayerRemoteGetSnapshot();
    l={};l.used=l.busy=true;l.slot=slot;l.owner=owner;l.peer=s.peerId;l.epoch=s.epoch;l.known=known;l.source=source;
    l.world=Word(base+0x12F0C88);l.manager=Word(base+0x134EF40);l.pool=Word(base+0x134EF3C);l.explosions=Word(base+0x12F0C84);
    l.first=first;l.second=second;l.ammo=ammo;l.started=GetTickCount();
    if(source){l.sourceId=Word(source+0x50);l.sourceFirst=Word(source+0x54);l.sourceSecond=Word(source+0x58);}
    if(!Active(l)||(known&&((source!=owner.local&&source!=owner.body)||!l.sourceId||!l.sourceFirst||!l.sourceSecond))){l={};return false;}
    return true;
}
void __fastcall Start(void* self,void*,uint32_t first,uint32_t second,float x,float y,float z,uint32_t ammo){
    Execution execution;const auto slot=reinterpret_cast<uintptr_t>(self),manager=Word(base+0x12F0C84);
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    // Where its owner's own game showed it (own_acts.h).
    if(execution.valid&&caller==base+0x3AEC27){bool remote=false;if(const auto serial=FullPlayerThrownSerial(first,second,remote)){
        float at[3]={x,y,z};if(!remote)OwnActsWentOff(serial,ammo,at);else if(OwnActsBlastPlace(serial,ammo,at)){x=at[0];y=at[1];z=at[2];}}}
    if(execution.valid&&caller==base+0x3AEC27)Observe(slot,ThrownBy(first,second),x,y,z,ammo);
    if(!execution.valid||caller!=base+0x3AEC27||!manager||slot<manager||slot>=manager+8*0x34||(slot-manager)%0x34){originalBegin(self,first,second,x,y,z,ammo);return;}
    auto& l=leases[(slot-manager)/0x34];
    if(l.used){Sweep();if(l.used){Fault("native_explosion_slot_reused_before_retirement");return;}}
    if(!Pin(l,slot,first,second,ammo)){
        FullPlayerNativeContext ignored;uintptr_t source=0;
        // A revoked known player cause is never reclassified as environment.
        if(FullPlayerThrownSourcePair(first,second,ignored,source))return;
        originalBegin(self,first,second,x,y,z,ammo);return;
    }
    auto* prior=collecting;collecting=&l;originalBegin(self,first,second,x,y,z,ammo);collecting=prior;
    // Original initialization owns the native raised blast origin. It is
    // captured in Collect before any immediate damage, and again after return.
    if(!Copy(slot+0x20,l.origin,sizeof(l.origin)))l.closing=true;
    l.busy=false;Sweep();
}
void AppendCandidate(void* output,float x,float y,float z,float radius){
    auto* l=collecting;
    if(!l)return;
    if(!Copy(l->slot+0x20,l->origin,sizeof(l->origin))||!Active(*l)){l->closing=true;return;}
    const auto vector=reinterpret_cast<uintptr_t>(output),count=Word(vector+12),data=Word(vector+8);
    if(count>4096||(count&&!data)||!std::isfinite(radius)||radius<=0||radius>10000){Fault("native_explosion_candidate_vector_invalid");l->closing=true;return;}
    const auto body=l->owner.body;
    if(!(Word(body+0x33C)&65535))return;
    for(unsigned i=0;i<count;++i)if(Word(data+12*i+4)==body)return;
    alignas(16) float scratch[4]{};float point[3]{};
    const auto position=reinterpret_cast<Origin>(Word(Word(body)+0x48))(reinterpret_cast<void*>(body),scratch);
    if(!position||!Copy(reinterpret_cast<uintptr_t>(position),point,sizeof(point)))return;
    float squared=0;const float blast[]={x,y,z};
    for(unsigned i=0;i<3;++i){if(!std::isfinite(point[i])||!std::isfinite(blast[i]))return;const float delta=point[i]-blast[i];squared+=delta*delta;}
    if(!std::isfinite(squared)||squared>=radius*radius||!Active(*l))return;
    const auto result=append(output,&body);
    const auto after=Word(vector+12),rows=Word(vector+8);
    if(!result||after!=count+1||!rows||Word(rows+count*12+4)!=body||Word(rows+count*12+8)!=l->owner.id){Fault("native_explosion_candidate_append_failed");l->closing=true;return;}
    ++stats.collected;
}
void __fastcall Candidates(void* self,void*,void* output,float x,float y,float z,float radius){
    originalCollect(self,output,x,y,z,radius);
    if(reinterpret_cast<uintptr_t>(_ReturnAddress())==base+0x3AE7E5)AppendCandidate(output,x,y,z,radius);
}
void __fastcall Outcome(void* self,void*,uintptr_t victim,float distance){
    Execution execution;auto* l=Find(reinterpret_cast<uintptr_t>(self));
    if(execution.valid)Reached(reinterpret_cast<uintptr_t>(self),victim,distance);
    if(!l){originalDamage(self,victim,distance);return;}
    if(!Slot(*l)){Fault("native_explosion_outcome_slot_changed");return;}
    if(!execution.valid||!Active(*l)||!victim||!std::isfinite(distance)||distance<0)return;
    if(l->known&&((l->source==l->owner.local&&victim==l->owner.body)||(l->source==l->owner.body&&victim==l->owner.local))){++stats.excluded;return;}
    if(l->known&&(Word(l->source+0x50)!=l->sourceId||Word(l->source+0x54)!=l->sourceFirst||Word(l->source+0x58)!=l->sourceSecond))return;
    Dispatch current{l,victim,Word(victim+0x50),Word(victim+0x54),Word(victim+0x58)};
    if(!current.victimId||!current.first||!current.second)return;
    // The friend's own screen may have told already that this blast struck this NPC (native_event_policy.h BlastHit): once is enough.
    if(copyMisses.load()&&l->known&&l->source==l->owner.body&&victim!=l->owner.local)return;
    if(l->known&&l->source==l->owner.body&&victim!=l->owner.local&&!NativeEventRelayCopyBlastStrikes(current.first,current.second,l->ammo))return;
    auto* prior=dispatch;dispatch=&current;originalDamage(self,victim,distance);dispatch=prior;
}
void DispatchPacket(void* self,const void* packet,unsigned flags,uintptr_t caller){
    auto* d=dispatch;
    if(!d||caller!=base+0x3A13EC){originalPacket(self,packet,flags);return;}
    if(!Active(*d->lease)||Word(d->victim+0x50)!=d->victimId)return;
    uint32_t words[15]{};
    if(!Copy(reinterpret_cast<uintptr_t>(packet),words,sizeof(words))||words[2]!=d->first||words[3]!=d->second||
       words[4]!=d->lease->first||words[5]!=d->lease->second){Fault("native_explosion_damage_packet_identity_changed");return;}
    if(d->lease->known){words[0]=d->lease->sourceFirst;words[1]=d->lease->sourceSecond;++stats.attributed;}
    // 3A1230 names players[0] as the source of a blast without a known thrower: for the one player of the game that is the victim itself.
    // The packet is applied a frame later, outside this dispatch, where the copy struck by "the host's player" was friendly fire and lost.
    else if(d->victim==d->lease->owner.body){words[0]=d->first;words[1]=d->second;}
    const bool prior=packetDispatch;packetDispatch=true;originalPacket(self,words,flags);packetDispatch=prior;
}
void __fastcall DamagePacket(void* self,void*,const void* packet,unsigned flags){
    DispatchPacket(self,packet,flags,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
void __fastcall PollNative(void* self,void*){Execution execution;const bool prior=polling;polling=true;
    originalPoll(self);polling=prior;if(execution.valid)Sweep();}
bool Signature(uintptr_t rva,const uint8_t* bytes,unsigned count){uint8_t actual[24]{};return count<=sizeof(actual)&&Copy(base+rva,actual,count)&&!std::memcmp(actual,bytes,count);}
}
bool FullPlayerExplosionInstall(uintptr_t image){if(installed)return base==image;if(attempted)return false;base=image;
    const uint8_t begin[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0};
    const uint8_t collect[]={0x51,0x55,0x57,0x33,0xED,0x8B,0xF9};
    const uint8_t damage[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x74};
    const uint8_t packet[]={0x55,0x8B,0xEC,0x56,0x57,0x8B,0xF9};
    const uint8_t poll[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x6A,0xFF};
    const uint8_t add[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    if(!Signature(0x3AE680,begin,sizeof(begin))||!Signature(0x2E0690,collect,sizeof(collect))||
       !Signature(0x3A1230,damage,sizeof(damage))||!Signature(0x94BD0,packet,sizeof(packet))||
       !Signature(0x3AEC30,poll,sizeof(poll))||!Signature(0x2D9260,add,sizeof(add)))return false;
    attempted=true;append=reinterpret_cast<Append>(base+0x2D9260);
    installed=HookFunction(reinterpret_cast<void*>(base+0x3AE680),reinterpret_cast<void*>(&Start),reinterpret_cast<void**>(&originalBegin))&&
        HookFunction(reinterpret_cast<void*>(base+0x2E0690),reinterpret_cast<void*>(&Candidates),reinterpret_cast<void**>(&originalCollect))&&
        HookFunction(reinterpret_cast<void*>(base+0x3A1230),reinterpret_cast<void*>(&Outcome),reinterpret_cast<void**>(&originalDamage))&&
        HookFunction(reinterpret_cast<void*>(base+0x94BD0),reinterpret_cast<void*>(&DamagePacket),reinterpret_cast<void**>(&originalPacket))&&
        HookFunction(reinterpret_cast<void*>(base+0x3AEC30),reinterpret_cast<void*>(&PollNative),reinterpret_cast<void**>(&originalPoll));
    stats.installed=installed;stats.reason=installed?"native_explosion_adapter_ready":"native_explosion_hook_failed";return installed;
}
bool FullPlayerExplosionAvailable(){return installed;}
void FullPlayerExplosionClear(){Execution e;if(!e.valid)return;for(auto& l:leases)if(l.used)l.closing=true;Sweep();}
bool FullPlayerExplosionRetireReady(){Execution e;if(!e.valid){for(const auto& l:leases)if(l.used)return false;return true;}
    Sweep();for(const auto& l:leases)if(l.used)return false;return true;}
bool FullPlayerExplosionRecover(){Execution e;if(!e.valid)return false;for(auto& l:leases)if(l.used&&!l.busy&&!Slot(l))l={};
    if(stats.failed){stats.failed=false;stats.reason="native_explosion_adapter_ready";}return true;}
FullPlayerExplosionSnapshot FullPlayerExplosionRead(){Execution e;auto out=stats;out.active=0;for(const auto& l:leases)out.active+=l.used;return out;}
void FullPlayerExplosionTwinMiss(bool on){copyMisses=on;}
std::string FullPlayerBlastJson(){Execution e;std::string out="[";const unsigned kept=blastCount<8?blastCount:8;const auto now=GetTickCount();
    for(unsigned i=0;i<kept;++i){const auto& b=blasts[(blastCount-kept+i)%8];char row[420];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"n\":%u,\"tick\":%u,\"ageMs\":%u,\"ammo\":%u,\"by\":\"%s\",\"at\":[%.3f,%.3f,%.3f],\"npc\":%u,\"npcAt\":[%.3f,%.3f,%.3f],\"apart\":%.3f,\"owned\":%s,"
            "\"struck\":%u,\"reached\":%.3f,\"gauge\":%.1f}",i?",":"",b.n,b.tick,unsigned(now-b.tick),b.ammo,b.by,b.at[0],b.at[1],b.at[2],b.npc,b.npcAt[0],b.npcAt[1],b.npcAt[2],b.apart,
            b.owned?"true":"false",b.struck,b.reached,b.gauge);out+=row;}
    return out+"]";}
bool FullPlayerExplosionUnattributedDamage(uintptr_t component,uintptr_t cause){const auto* d=dispatch;
    return packetDispatch&&d&&!d->lease->known&&Active(*d->lease)&&d->victim==d->lease->owner.body&&
        component==d->victim+0x320&&cause==d->lease->owner.local&&Word(d->victim+0x50)==d->victimId;
}
}
