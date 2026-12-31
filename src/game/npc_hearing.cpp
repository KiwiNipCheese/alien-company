#include "game/npc_hearing.h"
#include "game/npc_hearing_model.h"
#include "game/npc_position_native.h"
#include "game/full_player_equipment.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/own_acts.h"
#include "net/hearing_wire.h"
#include "net/transport.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp { namespace {
using namespace npc_hearing;
uintptr_t base=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
float Float(uintptr_t at){float v=0;Copy(at,&v,4);return std::isfinite(v)?v:0.f;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool Root(uintptr_t body,float out[3]){if(!Copy(body+0x70,out,12))return false;return std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);}

// Who is who, refreshed once per AI frame (the queue's aging pass).
struct Ids {uintptr_t local=0,copy=0;uint32_t localPair[2]{},copyPair[2]{};uintptr_t npc[18]{};uint32_t npcPair[18][2]{};unsigned npcCount=0;uint32_t generation=0;};
Ids ids;
void Refresh(){
    Ids n;n.generation=CharacterSpawnGeneration();
    n.local=npc_position_native::NativePlayer(base,Read);
    if(n.local&&Word(n.local)==base+0xEF5D80){n.localPair[0]=Word(n.local+0x54);n.localPair[1]=Word(n.local+0x58);}else n.local=0;
    FullPlayerNativeContext c;
    if(FullPlayerCopyContext(c,false)&&c.body&&c.generation==n.generation){n.copy=c.body;n.copyPair[0]=Word(c.body+0x54);n.copyPair[1]=Word(c.body+0x58);}
    for(unsigned i=0;i<18;++i){
        const auto b=Word(base+0x1307A48+i*0xB0);
        if(!b||b==n.local||b==n.copy||Word(b)!=base+0xEF5D80)continue;
        const auto profile=Word(b+0x64);if(!profile||!Word(profile+4))continue;
        n.npc[n.npcCount]=b;n.npcPair[n.npcCount][0]=Word(b+0x54);n.npcPair[n.npcCount][1]=Word(b+0x58);++n.npcCount;
    }
    Lock l;ids=n;
}
bool KnownEvent(uintptr_t event){const auto vt=Word(event);return vt==base+0xDC7190||vt==base+0xDC71B0;}
Role EventRole(uintptr_t event){
    return KnownEvent(event)?PairRole(Word(event+0x28),Word(event+0x2C),ids.localPair,ids.copyPair,ids.npcPair,ids.npcCount):RoleOther;
}

struct EventRow {uint32_t count=0,flag34=0,flag35=0,flag36=0,flag3A=0,lastTick=0,vtable=0;float maxStrength=0,lastStrength=0,last[3]{};uint8_t flags[7]{};};
EventRow events[TypeCount][RoleCount];
struct ProducerRow {uint32_t rva=0,type=0,derived=0,count[RoleCount]{};float maxStrength=0;};
ProducerRow producers[32];unsigned producerCount=0,producerOverflow=0;
uint32_t agentCalls[KindCount][TypeCount][RoleCount]{};
struct HeardRow {uint32_t count=0,viaEvent=0,viaOther=0,raised=0,noRecord=0,lastTick=0,lastObserver=0,lastMode=0;float maxValue=0,lastValue=0,maxSense=0,lastSense=0,last[3]{};};
HeardRow heard[KindCount][2][RoleCount];      // [observer kind][0 combat, 1 movement][source role]
struct AlienHeard {uint32_t tick=0,sense=0,role=0,observer=0,type=0;float value=0,before=0,after=0,pos[3]{},alien[3]{},source[3]{};};
AlienHeard alienRing[24];unsigned alienNext=0,alienTotal=0;
uint32_t ages=0,ageRefused=0,eventsSeen=0;
uint32_t localShots=0,copyShots=0;             // weapon notifier gunshots (178180) by role
thread_local struct Scope {bool active=false;uint32_t type=0;unsigned role=RoleOther;} scope;

// Relay (hearing_wire.h): the client's own tracker noise, republished by the host for the copy.
struct Captured {hearing_wire::Stimulus s;uint32_t at=0;};
struct Queued {hearing_wire::Stimulus s;uint32_t at=0;uint64_t peer=0,epoch=0;uint32_t generation=0;};
struct Relay {
    const char* role="off";bool clientArmed=false,hostArmed=false;
    uint64_t stream=0,authority=0;uint32_t sequence=0;
    Captured out[16];unsigned outCount=0;
    Queued in[8];unsigned inCount=0;
    hearing_wire::Receiver receiver;
    uint32_t captured=0,sent=0,sendFailed=0,overflow=0,expired=0,received=0,rejected=0,duplicate=0,rateLimited=0,queueFull=0,
             accepted=0,applied=0,applyRefused=0,readback=0,lastAgeMs=0,lastApplyMs=0;
    const char* lastRefusal="none";float lastStrength=0,lastRoot[3]{};
} relay;
bool executing=false;

using AgeFn=void(__thiscall*)(void*);AgeFn ageOriginal=nullptr;
using PublishFn=void(__thiscall*)(void*,uintptr_t,uint32_t);PublishFn baseOriginal=nullptr,derivedOriginal=nullptr;
using AgentFn=void(__thiscall*)(void*,uintptr_t);AgentFn agentOriginal=nullptr;
using HeardFn=void(__thiscall*)(void*,uintptr_t,uintptr_t,uint32_t,uint32_t,float,float);HeardFn movementOriginal=nullptr,combatOriginal=nullptr;
// 468B0: the derived event's constructor, thiscall(event, type, position*, time, pair*, strength, flags6*, byte) RET 1C.
using DerivedCtorFn=void*(__thiscall*)(void*,uint32_t,const float*,float,const uint32_t*,float,const uint8_t*,uint32_t);
DerivedCtorFn derivedCtor=nullptr;
// 46850: the base event's, thiscall(event, type, position*, time, pair*, strength) RET 14 (178118/178160: the gunshot).
using BaseCtorFn=void*(__thiscall*)(void*,uint32_t,const float*,float,const uint32_t*,float);BaseCtorFn baseCtor=nullptr;

// Fresh events of this frame: frame stamp +10 equals the queue counter +20,
// read before the original ages (3A5310 increments the counter first).
void Census(uintptr_t queue){
    struct Seen {uint32_t type,role,vt;float strength,pos[3];uint8_t flags[7];bool derived;};
    Seen seen[64];unsigned n=0,total=0;const auto frame=Word(queue+0x20);
    {Lock l;
        for(unsigned t=0;t<TypeCount;++t){
            uintptr_t e=Word(queue+4+t*4);
            for(unsigned k=0;e&&k<256;++k,e=Word(e+0x14)){
                if(Word(e+0x10)!=frame)continue;
                ++total;if(n>=64)continue;
                auto& s=seen[n++];s={};s.type=t;const auto vt=Word(e);s.vt=vt>base?vt-uint32_t(base):0;
                s.role=EventRole(e);s.strength=KnownEvent(e)?Float(e+0x30):0.f;
                for(int i=0;i<3;++i)s.pos[i]=Float(e+0x18+i*4);
                s.derived=vt==base+0xDC71B0;if(s.derived)Copy(e+0x34,s.flags,7);
            }
        }
        ++ages;eventsSeen+=total;const auto now=GetTickCount();
        for(unsigned i=0;i<n;++i){const auto& s=seen[i];auto& r=events[s.type][s.role];
            ++r.count;r.vtable=s.vt;r.lastTick=now;r.lastStrength=s.strength;if(s.strength>r.maxStrength)r.maxStrength=s.strength;
            std::memcpy(r.last,s.pos,12);
            if(s.derived){std::memcpy(r.flags,s.flags,7);r.flag34+=s.flags[0]!=0;r.flag35+=s.flags[1]!=0;r.flag36+=s.flags[2]!=0;r.flag3A+=s.flags[6]!=0;}
        }
    }
}
void __fastcall Age(void* queue,void*){
    const auto q=reinterpret_cast<uintptr_t>(queue),world=Word(base+0x12F0C88);
    if(world&&Word(world+0x18)==q){Refresh();Census(q);}
    else{Lock l;++ageRefused;}
    ageOriginal(queue);
}
void NoteProducer(uint32_t rva,uintptr_t event,bool derived){
    if(!event)return;
    const auto type=Word(event+0xC);const float strength=Float(event+0x30);
    Lock l;const auto role=EventRole(event);
    if(rva==0x178180){if(role==RoleLocal)++localShots;else if(role==RoleCopy)++copyShots;}
    ProducerRow* row=nullptr;
    for(unsigned i=0;i<producerCount;++i)if(producers[i].rva==rva&&producers[i].type==type){row=&producers[i];break;}
    if(!row){if(producerCount>=std::size(producers)){++producerOverflow;return;}row=&producers[producerCount++];row->rva=rva;row->type=type;row->derived=derived;}
    ++row->count[role];if(strength>row->maxStrength)row->maxStrength=strength;
}
// A player's gunshot: the own one is told to the partner, the copy's is counted against its owner's word. False: stay silent.
bool Gunshot(uintptr_t event){
    unsigned role=RoleOther;uintptr_t body=0;{Lock l;role=EventRole(event);body=role==RoleLocal?ids.local:role==RoleCopy?ids.copy:0;}
    if(!body)return true;
    float at[3]{};Copy(event+0x18,at,12);const auto controller=Word(body+0x1100);
    return OwnActsShotHeard(role==RoleCopy,controller?Word(controller+0x150C):10,Float(event+0x30),at);
}
void __fastcall PublishBase(void* queue,void*,uintptr_t event,uint32_t replace){
    const auto rva=uint32_t(reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
    if(rva==0x178180&&!Gunshot(event))return;     // heard already (own_acts.h Shots); the event is the caller's own
    NoteProducer(rva,event,false);
    baseOriginal(queue,event,replace);
}
// The client's own tracker noise: both producers publish for player array [0] only.
void Capture(uint32_t rva,uintptr_t event){
    const auto producer=rva==0x4468D7?hearing_wire::Producer::TrackerBlip:rva==0x282F91?hearing_wire::Producer::NoiseTracking:hearing_wire::Producer::Count;
    if(producer==hearing_wire::Producer::Count||!event)return;
    hearing_wire::Stimulus s;s.producer=producer;s.type=uint8_t(Word(event+0xC));s.strength=Float(event+0x30);
    Copy(event+0x34,s.flags,7);
    Lock l;if(!relay.clientArmed||EventRole(event)!=RoleLocal)return;
    ++relay.captured;
    if(relay.outCount>=std::size(relay.out)){std::memmove(relay.out,relay.out+1,sizeof(Captured)*(std::size(relay.out)-1));--relay.outCount;++relay.overflow;}
    relay.out[relay.outCount++]={s,GetTickCount()};
}
void __fastcall PublishDerived(void* queue,void*,uintptr_t event,uint32_t replace){
    const auto rva=uint32_t(reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
    NoteProducer(rva,event,true);
    Capture(rva,event);
    derivedOriginal(queue,event,replace);
}
// The agent listener: [listener+10] is the agent, agent+8C its body.
void __fastcall AgentEvent(void* listener,void*,uintptr_t event){
    const auto agent=Word(reinterpret_cast<uintptr_t>(listener)+0x10),body=agent?Word(agent+0x8C):0,profile=body?Word(body+0x64):0;
    const auto kind=KindIndex(profile?Word(profile+4):99u);const auto type=Word(event+0xC);
    unsigned role=RoleOther;
    {Lock l;role=EventRole(event);if(type<TypeCount)++agentCalls[kind][type][role];}
    const auto previous=scope;scope={true,type,role};
    agentOriginal(listener,event);
    scope=previous;
}
// The target record of `source` in the agent's list (2D57F0): node record +0, next +8.
float RecordSense(uintptr_t agent,uintptr_t source,unsigned sense,bool& found){
    found=false;uintptr_t node=Word(agent+0xC);
    for(unsigned k=0;node&&k<64;++k,node=Word(node+8)){
        const auto record=Word(node);
        if(record&&Word(record+0x42C)==source){found=true;return Float(record+0x18+sense*0x74+0x5C);}
    }
    return 0.f;
}
void NoteHeard(unsigned sense,uintptr_t agent,uintptr_t source,uintptr_t pos,uint32_t mode,float value,float before,float after,bool found){
    const auto body=Word(agent+0x8C),profile=body?Word(body+0x64):0;
    const auto kind=KindIndex(profile?Word(profile+4):99u);
    float p[3]{};Copy(pos,p,12);float self[3]{},src[3]{};Root(body,self);Root(source,src);
    Lock l;const auto role=BodyRole(source,ids.local,ids.copy,ids.npc,ids.npcCount);
    auto& r=heard[kind][sense==SenseCombat?0:1][role];
    ++r.count;if(scope.active)++r.viaEvent;else ++r.viaOther;
    if(!found)++r.noRecord;else if(after>before)++r.raised;
    r.lastTick=GetTickCount();r.lastObserver=Word(body+0x50);r.lastMode=mode;r.lastValue=value;r.lastSense=after;
    if(value>r.maxValue)r.maxValue=value;if(after>r.maxSense)r.maxSense=after;std::memcpy(r.last,p,12);
    if(kind==0){
        auto& a=alienRing[alienNext];alienNext=(alienNext+1)%std::size(alienRing);++alienTotal;
        a={};a.tick=r.lastTick;a.sense=sense;a.role=role;a.observer=r.lastObserver;a.type=scope.active?scope.type:99u;
        a.value=value;a.before=before;a.after=after;std::memcpy(a.pos,p,12);std::memcpy(a.alien,self,12);std::memcpy(a.source,src,12);
    }
}
void __fastcall HeardMovement(void* agent,void*,uintptr_t source,uintptr_t pos,uint32_t a3,uint32_t a4,float time,float value){
    const auto a=reinterpret_cast<uintptr_t>(agent);bool before=false,after=false;
    const float b=RecordSense(a,source,SenseMovement,before);
    movementOriginal(agent,source,pos,a3,a4,time,value);
    const float c=RecordSense(a,source,SenseMovement,after);
    NoteHeard(SenseMovement,a,source,pos,a3|(a4<<8),value,b,c,after);
}
void __fastcall HeardCombat(void* agent,void*,uintptr_t source,uintptr_t pos,uint32_t a3,uint32_t a4,float time,float value){
    const auto a=reinterpret_cast<uintptr_t>(agent);bool before=false,after=false;
    const float b=RecordSense(a,source,SenseCombat,before);
    combatOriginal(agent,source,pos,a3,a4,time,value);
    const float c=RecordSense(a,source,SenseCombat,after);
    NoteHeard(SenseCombat,a,source,pos,a3|(a4<<8),value,b,c,after);
}
bool Match(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t actual[16]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&!std::memcmp(actual,bytes,n);}
}

void NpcHearingInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    static const uint8_t age[]={0x83,0xEC,0x0C,0xFF,0x41,0x20,0x53,0x55};                 // sub esp,0C; inc [ecx+20]; push ebx; push ebp
    static const uint8_t publish[]={0x8B,0x44,0x24,0x04,0x56,0x8B,0xF1,0x50,0x8D,0x4E,0x3C}; // mov eax,[esp+4]; push esi; mov esi,ecx; push eax; lea ecx,[esi+3C]
    static const uint8_t agent[]={0x83,0xEC,0x08,0x53,0x8B,0x5C,0x24,0x10,0x8B,0x43,0x0C};   // sub esp,8; push ebx; mov ebx,[esp+10]; mov eax,[ebx+C]
    static const uint8_t seh[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68};                          // mov eax,fs:[0]; push -1; push handler
    static const uint8_t frame[]={0x6A,0xFF,0x68};                                           // push -1; push handler
    // 574D0: push -1; push D2A828; mov eax,fs:[0] ... call 4A110 (the typed append) at 57550.
    const bool derivedOk=Match(0x574D0,frame,sizeof(frame))&&Word(base+0x574D3)==base+0xD2A828&&
        Word(base+0x57551)==uint32_t(0x4A110-0x57555);
    const bool ok=Match(0x3A5310,age,sizeof(age))&&Match(0x1772F0,publish,sizeof(publish))&&derivedOk&&Match(0x330C30,agent,sizeof(agent))&&
        Match(0x32F080,seh,sizeof(seh))&&Word(base+0x32F089)==base+0xD261C8&&Match(0x32F120,seh,sizeof(seh))&&Word(base+0x32F129)==base+0xD261C8&&
        Word(base+0xEEDF38)==base+0x330C30;
    if(!ok){AIMP_WARN("npc hearing: retail prologues differ; census not installed");return;}
    // 468B0: mov eax,ecx; mov ecx,[esp+4]; pxor xmm0,xmm0 ... mov [eax],DC71B0 at 46912 ... ret 1C at 46943.
    static const uint8_t ctor[]={0x8B,0xC1,0x8B,0x4C,0x24,0x04,0x66,0x0F,0xEF,0xC0};
    if(Match(0x468B0,ctor,sizeof(ctor))&&Word(base+0x46914)==base+0xDC71B0&&(Word(base+0x46943)&0xFFFFFF)==0x001CC2u)
        derivedCtor=reinterpret_cast<DerivedCtorFn>(base+0x468B0);
    // 46850: mov eax,ecx; mov ecx,[esp+4]; pxor xmm0,xmm0 ... mov [eax],DC7190 at 46868 ... ret 14 at 468AA.
    if(Match(0x46850,ctor,sizeof(ctor))&&Word(base+0x4686A)==base+0xDC7190&&(Word(base+0x468AA)&0xFFFFFF)==0x0014C2u)
        baseCtor=reinterpret_cast<BaseCtorFn>(base+0x46850);
    const FunctionHook hooks[]={
        {reinterpret_cast<void*>(base+0x3A5310),reinterpret_cast<void*>(&Age),reinterpret_cast<void**>(&ageOriginal)},
        {reinterpret_cast<void*>(base+0x1772F0),reinterpret_cast<void*>(&PublishBase),reinterpret_cast<void**>(&baseOriginal)},
        {reinterpret_cast<void*>(base+0x574D0),reinterpret_cast<void*>(&PublishDerived),reinterpret_cast<void**>(&derivedOriginal)},
        {reinterpret_cast<void*>(base+0x330C30),reinterpret_cast<void*>(&AgentEvent),reinterpret_cast<void**>(&agentOriginal)},
        {reinterpret_cast<void*>(base+0x32F080),reinterpret_cast<void*>(&HeardMovement),reinterpret_cast<void**>(&movementOriginal)},
        {reinterpret_cast<void*>(base+0x32F120),reinterpret_cast<void*>(&HeardCombat),reinterpret_cast<void**>(&combatOriginal)},
    };
    installed=HookFunctionBatch(hooks,std::size(hooks));
    AIMP_INFO("npc hearing: census installed=%d (queue age 3A5310, publishers 1772F0/574D0, agent listener 330C30, HEARD_MOVEMENT 32F080, HEARD_COMBAT 32F120)",installed);
}
void NpcHearingReset(){
    Lock l;relay.clientArmed=relay.hostArmed=false;relay.role="off";relay.outCount=relay.inCount=0;relay.receiver={};relay.authority=0;
}
void NpcHearingTick(uint64_t authority,const uint64_t* admitted,unsigned count){
    if(!installed)return;
    const auto self=SteamTransport::Get().SelfSteamId();const auto r=FullPlayerRemoteGetSnapshot();
    bool peerAdmitted=false;for(unsigned i=0;i<count;++i)peerAdmitted|=admitted&&admitted[i]&&admitted[i]==r.peerId;
    const bool bound=r.active&&r.bound&&!r.restartRequired&&!r.inputRevoked&&peerAdmitted&&r.generation==CharacterSpawnGeneration();
    Captured send[std::size(relay.out)];unsigned sending=0;
    {Lock l;
        if(!authority||!self){relay.clientArmed=relay.hostArmed=false;relay.role="off";relay.outCount=0;return;}
        if(relay.authority!=authority){relay.authority=authority;relay.receiver={};relay.inCount=relay.outCount=0;}
        if(authority==self){relay.role="host";relay.clientArmed=false;relay.hostArmed=bound;if(!bound)relay.inCount=0;return;}
        relay.role="client";relay.hostArmed=false;relay.clientArmed=bound&&r.peerId==authority;
        if(!relay.clientArmed){relay.outCount=0;return;}
        if(!relay.stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);relay.stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        const auto now=GetTickCount();
        for(unsigned i=0;i<relay.outCount;++i){auto c=relay.out[i];const auto age=now-c.at;
            if(age>hearing_wire::MaxAgeMs){++relay.expired;continue;}
            c.s.stream=relay.stream;c.s.sequence=++relay.sequence;if(!c.s.sequence)c.s.sequence=++relay.sequence;c.s.ageMs=uint16_t(age);
            send[sending++]=c;}
        relay.outCount=0;
    }
    for(unsigned i=0;i<sending;++i){uint8_t bytes[hearing_wire::Bytes];const auto n=hearing_wire::Encode(send[i].s,bytes,sizeof(bytes));
        const bool ok=n&&SteamTransport::Get().Send(authority,bytes,n,P2PSend::Reliable);
        Lock l;if(ok){++relay.sent;relay.lastAgeMs=send[i].s.ageMs;}else ++relay.sendFailed;}
}
bool NpcHearingReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||hearing_wire::Get(data,4)!=hearing_wire::Magic)return false;
    hearing_wire::Stimulus s;const bool decoded=hearing_wire::Decode(data,size,s);
    const auto r=FullPlayerRemoteGetSnapshot();const auto now=GetTickCount();
    Lock l;++relay.received;
    if(!relay.hostArmed||!decoded){++relay.rejected;relay.lastRefusal=decoded?"not_host_with_bound_copy":"malformed";return true;}
    if(!r.active||!r.bound||r.peerId!=sender||r.restartRequired||r.inputRevoked){++relay.rejected;relay.lastRefusal="sender_is_not_the_copy";return true;}
    const auto verdict=relay.receiver.Admit(s,now);
    if(verdict==hearing_wire::Receiver::Verdict::Duplicate){++relay.duplicate;return true;}
    if(verdict==hearing_wire::Receiver::Verdict::RateLimited){++relay.rateLimited;return true;}
    if(relay.inCount>=std::size(relay.in)){++relay.queueFull;return true;}
    relay.in[relay.inCount++]={s,now,sender,r.epoch,r.generation};++relay.accepted;
    return true;
}
// Host: the copy's tracker noise through the engine's own derived-event path, in the
// 52CE20 frame pass (trigger_phase.h), under the CATHODE execution section. The event is
// the copy's: its script pair, its own root, the host clock; type, strength and flags as
// the client's engine made them.
void NpcHearingTriggerPhase(uintptr_t module,void* manager,unsigned mode){
    if(!installed||base!=module||mode==1||mode==2||!derivedCtor||!derivedOriginal)return;
    Queued q;
    {Lock l;if(executing||!relay.inCount)return;executing=true;q=relay.in[0];
        std::memmove(relay.in,relay.in+1,sizeof(Queued)*(std::size(relay.in)-1));--relay.inCount;}
    const char* refusal=nullptr;bool readback=false;float root[3]{};
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    {
        const auto world=Word(base+0x12F0C88),queue=world?Word(world+0x18):0;const auto r=FullPlayerRemoteGetSnapshot();
        FullPlayerNativeContext c;double now=0;
        if(!queue||Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))refusal="no_stimulus_queue";
        else if(GetTickCount()-q.at>500)refusal="stale";
        else if(!r.active||!r.bound||r.peerId!=q.peer||r.epoch!=q.epoch||r.generation!=q.generation||r.restartRequired||r.inputRevoked)refusal="copy_changed";
        else if(!FullPlayerCopyContext(c,true)||c.generation!=CharacterSpawnGeneration()||!Root(c.body,root))refusal="copy_not_alive";
        else if(!Copy(base+0x12410A8,&now,sizeof(now))||!std::isfinite(now))refusal="no_clock";
        else{
            const uint32_t pair[2]={Word(c.body+0x54),Word(c.body+0x58)};
            alignas(16) uint8_t event[0x40]{};
            derivedCtor(event,q.s.type,root,static_cast<float>(now),pair,q.s.strength,q.s.flags,q.s.flags[6]);
            NoteProducer(0xFFFF0000u|uint32_t(q.s.producer),reinterpret_cast<uintptr_t>(event),true);
            uint32_t before[256];unsigned n=0;uintptr_t e=Word(queue+4+q.s.type*4);
            for(;e&&n<256;e=Word(e+0x14))before[n++]=uint32_t(e);
            derivedOriginal(reinterpret_cast<void*>(queue),reinterpret_cast<uintptr_t>(event),0);
            // The publisher stores an engine-allocated copy at the tail of its type's list.
            e=Word(queue+4+q.s.type*4);
            for(unsigned k=0;e&&k<257;++k,e=Word(e+0x14)){bool old=false;for(unsigned j=0;j<n;++j)old|=before[j]==e;
                if(!old&&Word(e)==base+0xDC71B0&&Word(e+0x28)==pair[0]&&Word(e+0x2C)==pair[1]&&Float(e+0x30)==q.s.strength){readback=true;break;}}
        }
    }
    LeaveCriticalSection(section);
    Lock l;executing=false;
    if(refusal){++relay.applyRefused;relay.lastRefusal=refusal;}
    else{++relay.applied;relay.readback+=readback;relay.lastApplyMs=GetTickCount()-q.at;relay.lastStrength=q.s.strength;std::memcpy(relay.lastRoot,root,12);}
}
// Host: the gunshot of the friend that its copy did not fire, as 178010 publishes one (type 1), named by the copy's own pair.
const char* NpcHearingPublishShot(const float at[3],float strength){
    if(!installed||!baseCtor||!baseOriginal)return "no_publisher";
    const char* why=nullptr;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    {
        const auto world=Word(base+0x12F0C88),queue=world?Word(world+0x18):0;FullPlayerNativeContext c;double now=0;
        if(!queue||!Word(base+0x134EF40))why="no_stimulus_queue";
        else if(!FullPlayerCopyContext(c,true)||c.generation!=CharacterSpawnGeneration())why="copy_not_alive";
        else if(!Copy(base+0x12410A8,&now,sizeof(now))||!std::isfinite(now))why="no_clock";
        else{
            const uint32_t pair[2]={Word(c.body+0x54),Word(c.body+0x58)};alignas(16) uint8_t event[0x40]{};
            baseCtor(event,1,at,static_cast<float>(now),pair,strength);
            NoteProducer(0xFFFF0002u,reinterpret_cast<uintptr_t>(event),false);
            baseOriginal(reinterpret_cast<void*>(queue),reinterpret_cast<uintptr_t>(event),0);
        }
    }
    LeaveCriticalSection(section);return why;
}
std::string NpcHearingJson(){
    std::string out;char row[512];
    Lock l;const auto now=GetTickCount();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"now\":%u,\"ages\":%u,\"ageRefused\":%u,\"eventsSeen\":%u,\"localShots\":%u,\"copyShots\":%u,"
        "\"ids\":{\"local\":%u,\"copy\":%u,\"npcs\":%u},\"events\":[",
        installed?"true":"false",now,ages,ageRefused,eventsSeen,localShots,copyShots,ids.local?Word(ids.local+0x50):0u,ids.copy?Word(ids.copy+0x50):0u,ids.npcCount);
    out+=row;bool first=true;
    for(unsigned t=0;t<TypeCount;++t)for(unsigned r=0;r<RoleCount;++r){const auto& e=events[t][r];if(!e.count)continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"type\":%u,\"name\":\"%s\",\"role\":\"%s\",\"count\":%u,\"maxStrength\":%.3f,\"lastStrength\":%.3f,\"last\":[%.2f,%.2f,%.2f],"
            "\"ageMs\":%u,\"vt\":\"%06X\",\"flags\":[%u,%u,%u,%u],\"lastFlags\":\"%02X%02X%02X%02X%02X%02X:%02X\"}",
            first?"":",",t,TypeName(t),RoleName(r),e.count,e.maxStrength,e.lastStrength,e.last[0],e.last[1],e.last[2],now-e.lastTick,e.vtable,
            e.flag34,e.flag35,e.flag36,e.flag3A,e.flags[0],e.flags[1],e.flags[2],e.flags[3],e.flags[4],e.flags[5],e.flags[6]);
        out+=row;first=false;}
    out+="],\"producers\":[";first=true;
    for(unsigned i=0;i<producerCount;++i){const auto& p=producers[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"rva\":\"%06X\",\"name\":\"%s\",\"type\":%u,\"derived\":%u,\"local\":%u,\"copy\":%u,\"npc\":%u,\"other\":%u,\"maxStrength\":%.3f}",
            first?"":",",p.rva,ProducerName(p.rva),p.type,p.derived,p.count[RoleLocal],p.count[RoleCopy],p.count[RoleNpc],p.count[RoleOther],p.maxStrength);
        out+=row;first=false;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"producerOverflow\":%u,\"agents\":[",producerOverflow);out+=row;first=true;
    for(unsigned k=0;k<KindCount;++k)for(unsigned t=0;t<TypeCount;++t){const auto* c=agentCalls[k][t];if(!c[0]&&!c[1]&&!c[2]&&!c[3])continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"kind\":\"%s\",\"type\":%u,\"local\":%u,\"copy\":%u,\"npc\":%u,\"other\":%u}",
            first?"":",",KindName(k),t,c[RoleLocal],c[RoleCopy],c[RoleNpc],c[RoleOther]);
        out+=row;first=false;}
    out+="],\"heard\":[";first=true;
    for(unsigned k=0;k<KindCount;++k)for(unsigned s=0;s<2;++s)for(unsigned r=0;r<RoleCount;++r){const auto& h=heard[k][s][r];if(!h.count)continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"kind\":\"%s\",\"sense\":\"%s\",\"role\":\"%s\",\"count\":%u,\"viaEvent\":%u,\"viaOther\":%u,\"raised\":%u,\"noRecord\":%u,"
            "\"maxValue\":%.3f,\"lastValue\":%.3f,\"maxSense\":%.3f,\"lastSense\":%.3f,\"last\":[%.2f,%.2f,%.2f],\"lastObserver\":%u,\"lastMode\":%u,\"ageMs\":%u}",
            first?"":",",KindName(k),s?"movement":"combat",RoleName(r),h.count,h.viaEvent,h.viaOther,h.raised,h.noRecord,h.maxValue,h.lastValue,h.maxSense,h.lastSense,
            h.last[0],h.last[1],h.last[2],h.lastObserver,h.lastMode,now-h.lastTick);
        out+=row;first=false;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"alienTotal\":%u,\"alienRecent\":[",alienTotal);out+=row;first=true;
    const unsigned count=alienTotal<std::size(alienRing)?alienTotal:unsigned(std::size(alienRing));
    for(unsigned i=0;i<count;++i){const auto& a=alienRing[(alienNext+std::size(alienRing)-count+i)%std::size(alienRing)];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"ageMs\":%u,\"sense\":\"%s\",\"role\":\"%s\",\"type\":%u,\"observer\":%u,\"value\":%.3f,\"before\":%.3f,\"after\":%.3f,"
            "\"pos\":[%.2f,%.2f,%.2f],\"alien\":[%.2f,%.2f,%.2f],\"source\":[%.2f,%.2f,%.2f]}",
            first?"":",",now-a.tick,a.sense==SenseCombat?"combat":"movement",RoleName(a.role),a.type,a.observer,a.value,a.before,a.after,
            a.pos[0],a.pos[1],a.pos[2],a.alien[0],a.alien[1],a.alien[2],a.source[0],a.source[1],a.source[2]);
        out+=row;first=false;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"relay\":{\"role\":\"%s\",\"clientArmed\":%s,\"hostArmed\":%s,\"publisher\":%s,\"captured\":%u,\"sent\":%u,\"sendFailed\":%u,"
        "\"overflow\":%u,\"expired\":%u,\"received\":%u,\"rejected\":%u,\"duplicate\":%u,\"rateLimited\":%u,\"queueFull\":%u,\"accepted\":%u,\"applied\":%u,"
        "\"applyRefused\":%u,\"readback\":%u,\"lastAgeMs\":%u,\"lastApplyMs\":%u,\"lastStrength\":%.3f,\"lastRoot\":[%.2f,%.2f,%.2f],\"lastRefusal\":\"%s\"}}",
        relay.role,relay.clientArmed?"true":"false",relay.hostArmed?"true":"false",derivedCtor?"true":"false",relay.captured,relay.sent,relay.sendFailed,
        relay.overflow,relay.expired,relay.received,relay.rejected,relay.duplicate,relay.rateLimited,relay.queueFull,relay.accepted,relay.applied,
        relay.applyRefused,relay.readback,relay.lastAgeMs,relay.lastApplyMs,relay.lastStrength,relay.lastRoot[0],relay.lastRoot[1],relay.lastRoot[2],relay.lastRefusal);
    out+=row;
    return out;
}
}
