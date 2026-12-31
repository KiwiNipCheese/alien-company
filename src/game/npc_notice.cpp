#include "game/npc_notice.h"
#include "game/alien_perception.h"
#include "game/npc_voice.h"
#include "game/npc_position_native.h"
#include "game/character_spawn.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <intrin.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
uintptr_t base=0;bool attempted=false,installed=false,lookInstalled=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Put(uintptr_t at,const void* in,size_t n){__try{std::memcpy(reinterpret_cast<void*>(at),in,n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}

// 38BAF0 return sites in 30E700 (call + 5), in the order the pass reaches them.
constexpr uint32_t kSites[]={0x30E7E8,0x30EA8D,0x30EAE4,0x30EB43,0x30ECFF,0x30ED50,0x30ED78,0x30EDA3,0x30F0D2};
constexpr unsigned kSiteCount=sizeof(kSites)/sizeof(kSites[0]);
const char* const kSiteNames[kSiteCount]={"record","playerFaces","joeFaces","begin","track","trackPlayerFaces","trackJoeFaces","trackRecord","follow"};
// The look calls of 30E700 (their return sites) and what they do.
constexpr uint32_t kSlotBegin=0x30EBD4,kSlotEnd=0x30F08E,kLookAdd=0x30EC12,kLookMove=0x30F1B2,kLookEnd=0x30F079;
constexpr uint32_t kLookComponent=0x1358,kLookSlot=4,kLookKind=0;
constexpr uint32_t kMaxLookMs=6000;   // retail ends a notice 5 s after it began at the latest

using PassFn=void(__thiscall*)(void*);PassFn passOriginal=nullptr;
using SlotFn=void(__thiscall*)(void*,uint32_t,uint32_t);SlotFn slotOriginal=nullptr;
using LookAddFn=int(__thiscall*)(void*,uint32_t,uint32_t,uint32_t,const float*,uint32_t,uint32_t,uint32_t,uint32_t);LookAddFn addOriginal=nullptr;
using LookMoveFn=int(__thiscall*)(void*,uint32_t,uint32_t,uint32_t,const float*);LookMoveFn moveOriginal=nullptr;
using LookEndFn=int(__thiscall*)(void*,uint32_t,uint32_t,uint32_t);LookEndFn endOriginal=nullptr;

thread_local bool copyPass=false,applying=false;thread_local uintptr_t copyBody=0;

// The copy's own notice state (the host's +100/+104/+108 while its pass runs).
struct CopyState {uintptr_t current=0,previous=0;uint32_t time=0,generation=0,leaf=0,parent=0;bool timeSet=false;} copyState;
// A look the client started on a replica.
struct Look {uintptr_t body=0;uint32_t leaf=0,parent=0,generation=0,beganMs=0;};
Look looks[4];

struct Census {
    uint32_t passes[2]{},sites[2][kSiteCount]{},begins[2]{},ends[2]{};
    uint32_t copyRefused=0,copyLost=0,copyStale=0,suppressed=0;
    uint32_t dropped[4]{},executed[4]{};   // 30E700's own look calls: slot, add, move, end
    uint32_t addOther=0;                   // 3B9870 calls from elsewhere
    uint32_t applied[2]{},refused=0,follows=0,followFailed=0,expired=0,released=0;
    uint32_t firstCopyBeginMs=0,lastCopyBeginMs=0,lastCopyEndMs=0,lastRetailBeginMs=0;
    uint32_t firstAppliedMs=0,lastAppliedMs=0,lastAddMs=0;
    uint32_t lastJoeId=0;
    const char* lastRefusal="none";
} census;
bool Enabled(){return Config::Get().ownershipNpcNoticeCopy;}

// Retail's camera for the look: [[world+58]+1DC] +3C..+44, else the player.
bool OwnView(float out[3]){
    const auto world=Word(base+0x12F0C88),view=world?Word(world+0x58):0,camera=view?Word(view+0x1DC):0;
    if(camera&&Copy(camera+0x3C,out,12)&&std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]))return true;
    const auto player=npc_position_native::NativePlayer(base,Read);
    if(!player||!Copy(player+0x70,out,12)||!std::isfinite(out[0])||!std::isfinite(out[1])||!std::isfinite(out[2]))return false;
    out[1]+=1.6f;return true;
}
bool Director(uintptr_t d,uintptr_t agent){
    const auto entries=Word(d+0x18),count=Word(d+0x1C);if(!entries||count>64)return false;
    for(uint32_t i=0;i<count;++i)if(Word(entries+i*0x6C+4)==agent)return true;return false;
}
void Relay(uintptr_t joe,uint32_t leaf,uint32_t parent,bool begin){
    NpcVoiceNoticeCapture(leaf,parent,begin);
    const auto now=GetTickCount();Lock l;
    if(begin){++census.begins[1];if(!census.firstCopyBeginMs)census.firstCopyBeginMs=now;census.lastCopyBeginMs=now;census.lastJoeId=joe?Word(joe+0x50):0;}
    else{++census.ends[1];census.lastCopyEndMs=now;}
}
void CopyPass(void* self){
    const auto d=reinterpret_cast<uintptr_t>(self);
    uintptr_t body=0;uint32_t generation=0;
    if(!AlienPerceptionNoticeCopy(body,generation)){
        // The copy went away (revoked, despawned, a load): its notice ends with it.
        if(copyState.current){Relay(0,copyState.leaf,copyState.parent,false);Lock l;++census.copyLost;}
        copyState={};return;
    }
    if(copyState.generation!=generation){copyState={};copyState.generation=generation;}
    // Retail keeps +100 as a raw pointer; ours must still be one of the director's agents.
    if(copyState.current&&(!Director(d,copyState.current)||Word(copyState.current+0x54)!=copyState.leaf||Word(copyState.current+0x58)!=copyState.parent)){
        Relay(0,copyState.leaf,copyState.parent,false);copyState.current=0;Lock l;++census.copyStale;}
    uint32_t host[3]{};if(!Copy(d+0x100,host,12)){Lock l;++census.copyRefused;return;}
    if(!copyState.timeSet){const float never=-1.0e30f;std::memcpy(&copyState.time,&never,4);copyState.timeSet=true;}
    const uint32_t mine[3]={uint32_t(copyState.current),uint32_t(copyState.previous),copyState.time};
    if(!Put(d+0x100,mine,12)){Lock l;++census.copyRefused;return;}
    const auto before=copyState.current;
    {copyPass=true;copyBody=body;struct Clear{~Clear(){copyPass=false;copyBody=0;}} clear;
     {Lock l;++census.passes[1];}
     passOriginal(self);}
    uint32_t after[3]{};Copy(d+0x100,after,12);Put(d+0x100,host,12);
    copyState.current=after[0];copyState.previous=after[1];copyState.time=after[2];
    if(!before&&copyState.current){copyState.leaf=Word(copyState.current+0x54);copyState.parent=Word(copyState.current+0x58);
        Relay(copyState.current,copyState.leaf,copyState.parent,true);}
    else if(before&&!copyState.current)Relay(before,copyState.leaf,copyState.parent,false);
}
void __fastcall Pass(void* self,void*){
    const auto d=reinterpret_cast<uintptr_t>(self);
    const int role=NpcVoiceRole();
    // Client: the host decides who notices the client's player; a running
    // notice (begun before the relay armed) still finishes natively.
    if(role==2&&Enabled()&&!Word(d+0x100)){Lock l;++census.suppressed;return;}
    const auto before=Word(d+0x100);
    {Lock l;++census.passes[0];}
    passOriginal(self);
    const auto after=Word(d+0x100);
    if(!before&&after){Lock l;++census.begins[0];census.lastRetailBeginMs=GetTickCount();}
    else if(before&&!after){Lock l;++census.ends[0];}
    if(role==1&&Enabled())CopyPass(self);
    else if(copyState.current){Relay(0,copyState.leaf,copyState.parent,false);copyState={};}
}
// 30E700's look calls during the copy pass are dropped (they would aim the
// host's Joe at the host's camera); every other call is the original.
bool Drop(unsigned which,uintptr_t ret){
    Lock l;if(copyPass){++census.dropped[which];return true;}
    ++census.executed[which];(void)ret;return false;
}
void __fastcall Slot(void* comp,void*,uint32_t index,uint32_t value){
    const auto ret=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
    if((ret==kSlotBegin||ret==kSlotEnd)&&Drop(0,ret))return;
    slotOriginal(comp,index,value);
}
int __fastcall LookAdd(void* comp,void*,uint32_t kind,uint32_t lo,uint32_t hi,const float* at,uint32_t slot,uint32_t a,uint32_t b,uint32_t c){
    const auto ret=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
    if(ret==kLookAdd){if(Drop(1,ret))return -1;}
    else if(!applying){Lock l;++census.addOther;}
    if(!applying&&ret==kLookAdd){Lock l;census.lastAddMs=GetTickCount();}
    return addOriginal(comp,kind,lo,hi,at,slot,a,b,c);
}
int __fastcall LookMove(void* comp,void*,uint32_t kind,uint32_t lo,uint32_t hi,const float* matrix){
    const auto ret=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
    if(ret==kLookMove&&Drop(2,ret))return -1;
    return moveOriginal(comp,kind,lo,hi,matrix);
}
int __fastcall LookEnd(void* comp,void*,uint32_t kind,uint32_t lo,uint32_t hi){
    const auto ret=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
    if(ret==kLookEnd&&Drop(3,ret))return -1;
    return endOriginal(comp,kind,lo,hi);
}

// Client looks.
bool LookCurrent(const Look& k){
    if(!k.body||k.generation!=CharacterSpawnGeneration()||Word(k.body)!=base+0xEF5D80||Word(k.body+0x54)!=k.leaf||Word(k.body+0x58)!=k.parent)return false;
    for(unsigned i=0;i<18;++i)if(Word(base+0x1307A48+i*0xB0)==k.body)return true;
    return false;
}
const char* Begin(uintptr_t body){
    float at[3]{};if(!OwnView(at))return "no_local_view";
    const auto comp=reinterpret_cast<void*>(body+kLookComponent);const auto leaf=Word(body+0x54),parent=Word(body+0x58);
    bool ok=true;applying=true;
    __try{slotOriginal(comp,kLookSlot,0);addOriginal(comp,kLookKind,leaf,parent,at,kLookSlot,0,0,0);}__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    applying=false;return ok?nullptr:"look_exception";
}
void End(const Look& k){
    if(!LookCurrent(k))return;
    const auto comp=reinterpret_cast<void*>(k.body+kLookComponent);applying=true;
    __try{endOriginal(comp,kLookKind,k.leaf,k.parent);slotOriginal(comp,kLookSlot,1);}__except(EXCEPTION_EXECUTE_HANDLER){}
    applying=false;
}
bool Follow(const Look& k){
    float at[3]{};if(!LookCurrent(k)||!OwnView(at))return false;
    // 30F0CD..30F1AD: a unit rotation with the camera as its translation (+C, +1C, +2C).
    const float m[12]={1,0,0,at[0],0,1,0,at[1],0,0,1,at[2]};
    int r=-1;applying=true;
    __try{r=moveOriginal(reinterpret_cast<void*>(k.body+kLookComponent),kLookKind,k.leaf,k.parent,m);}__except(EXCEPTION_EXECUTE_HANDLER){r=-1;}
    applying=false;return r>=0;
}
bool Match(uintptr_t rva,const char* bytes,size_t n){uint8_t actual[16]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&!std::memcmp(actual,bytes,n);}
bool Calls(uintptr_t at,uintptr_t target){uint8_t op=0;return Copy(base+at,&op,1)&&op==0xE8&&Word(base+at+1)==uint32_t(target-(at+5));}
}

void NpcNoticeInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 30E700: push ebp; mov ebp,esp; and esp,-10; mov eax,fs:[0]; 30E722 mov esi,[ebx+100]; only caller 335F6A.
    bool ok=Match(0x30E700,"\x55\x8B\xEC\x83\xE4\xF0\x64\xA1\x00\x00\x00\x00",12)&&Match(0x30E722,"\x8B\xB3\x00\x01\x00\x00",6)&&Calls(0x335F6A,0x30E700);
    for(const auto site:kSites)ok=ok&&Calls(site-5,0x38BAF0);
    // The look calls and their callees' prologues.
    const bool look=ok&&Calls(kSlotBegin-5,0x374220)&&Calls(kSlotEnd-5,0x374220)&&Calls(kLookAdd-5,0x3B9870)&&Calls(kLookMove-5,0x3741B0)&&Calls(kLookEnd-5,0x380A90)&&
        Match(0x374220,"\x8A\x44\x24\x08\x8B\x54\x24\x04",8)&&Match(0x3741B0,"\x53\x56\x8B\x74\x24\x0C",6)&&
        Match(0x380A90,"\x64\xA1\x00\x00\x00\x00",6)&&Match(0x3B9870,"\x6A\xFF\x68",3);
    if(look){HookActivationBatch batch;
        lookInstalled=HookFunction(reinterpret_cast<void*>(base+0x374220),reinterpret_cast<void*>(&Slot),reinterpret_cast<void**>(&slotOriginal))&&
            HookFunction(reinterpret_cast<void*>(base+0x3B9870),reinterpret_cast<void*>(&LookAdd),reinterpret_cast<void**>(&addOriginal))&&
            HookFunction(reinterpret_cast<void*>(base+0x3741B0),reinterpret_cast<void*>(&LookMove),reinterpret_cast<void**>(&moveOriginal))&&
            HookFunction(reinterpret_cast<void*>(base+0x380A90),reinterpret_cast<void*>(&LookEnd),reinterpret_cast<void**>(&endOriginal));
        // The pass needs the look hooks: a copy pass must never aim the host's Joe.
        if(lookInstalled)installed=HookFunction(reinterpret_cast<void*>(base+0x30E700),reinterpret_cast<void*>(&Pass),reinterpret_cast<void**>(&passOriginal));
        if(!batch.Commit())lookInstalled=installed=false;
    }
    AIMP_INFO("npc notice: first-notice pass 30E700 hook=%d, look calls hook=%d",installed?1:0,lookInstalled?1:0);
}
bool NpcNoticePlayerForCaller(uintptr_t caller,uintptr_t& body){
    if(caller<kSites[0]||caller>kSites[kSiteCount-1])return false;
    for(unsigned i=0;i<kSiteCount;++i)if(kSites[i]==caller){
        {Lock l;++census.sites[copyPass?1:0][i];}
        if(copyPass&&copyBody){body=copyBody;return true;}
        return false;}
    return false;
}
const char* NpcNoticeApply(uintptr_t body,bool begin){
    if(!installed)return "notice_hooks_unavailable";
    const Look key{body,Word(body+0x54),Word(body+0x58),CharacterSpawnGeneration(),GetTickCount()};
    if(!LookCurrent(key))return "replica_not_current";
    Look* slot=nullptr;for(auto& k:looks)if(k.body==body&&k.leaf==key.leaf&&k.parent==key.parent)slot=&k;
    const char* refusal=nullptr;
    if(begin){
        if(!slot)for(auto& k:looks)if(!k.body||!LookCurrent(k)){slot=&k;break;}
        if(!slot)refusal="look_capacity";
        else if(!(refusal=Begin(body))){*slot=key;}
    }else{
        if(!slot)refusal="no_look_of_replica";
        else{End(*slot);*slot={};}
    }
    const auto now=GetTickCount();Lock l;
    if(refusal){++census.refused;census.lastRefusal=refusal;}
    else{++census.applied[begin?0:1];if(begin){if(!census.firstAppliedMs)census.firstAppliedMs=now;census.lastAppliedMs=now;census.lastJoeId=Word(body+0x50);}}
    return refusal;
}
void NpcNoticeClientFrame(bool armed){
    if(!installed)return;
    const auto now=GetTickCount();
    for(auto& k:looks){if(!k.body)continue;
        if(!armed||now-k.beganMs>kMaxLookMs||!LookCurrent(k)){
            const bool expired=armed&&LookCurrent(k);End(k);k={};
            Lock l;if(expired)++census.expired;else ++census.released;continue;}
        const bool followed=Follow(k);Lock l;if(followed)++census.follows;else ++census.followFailed;
    }
}
std::string NpcNoticeJson(){
    char row[1400];std::string out;
    Lock l;const auto& c=census;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"lookHooks\":%s,\"enabled\":%s,\"role\":%d,"
        "\"retail\":{\"passes\":%u,\"begins\":%u,\"ends\":%u,\"lastBeginMs\":%u},"
        "\"copy\":{\"passes\":%u,\"begins\":%u,\"ends\":%u,\"firstBeginMs\":%u,\"lastBeginMs\":%u,\"lastEndMs\":%u,\"refused\":%u,\"lost\":%u,\"stale\":%u,\"active\":%s},"
        "\"look\":{\"executed\":{\"slot\":%u,\"add\":%u,\"move\":%u,\"end\":%u},\"dropped\":{\"slot\":%u,\"add\":%u,\"move\":%u,\"end\":%u},\"addOther\":%u,\"lastAddMs\":%u},"
        "\"client\":{\"suppressed\":%u,\"appliedBegins\":%u,\"appliedEnds\":%u,\"firstAppliedMs\":%u,\"lastAppliedMs\":%u,\"refused\":%u,\"follows\":%u,\"followFailed\":%u,\"expired\":%u,\"released\":%u,\"lastRefusal\":\"%s\"},"
        "\"lastJoeId\":%u,\"sites\":{",
        installed?"true":"false",lookInstalled?"true":"false",Enabled()?"true":"false",NpcVoiceRole(),
        c.passes[0],c.begins[0],c.ends[0],c.lastRetailBeginMs,
        c.passes[1],c.begins[1],c.ends[1],c.firstCopyBeginMs,c.lastCopyBeginMs,c.lastCopyEndMs,c.copyRefused,c.copyLost,c.copyStale,copyState.current?"true":"false",
        c.executed[0],c.executed[1],c.executed[2],c.executed[3],c.dropped[0],c.dropped[1],c.dropped[2],c.dropped[3],c.addOther,c.lastAddMs,
        c.suppressed,c.applied[0],c.applied[1],c.firstAppliedMs,c.lastAppliedMs,c.refused,c.follows,c.followFailed,c.expired,c.released,c.lastRefusal,
        c.lastJoeId);
    out+=row;
    for(unsigned pass=0;pass<2;++pass){out+=pass?",\"copy\":{":"\"retail\":{";
        for(unsigned i=0;i<kSiteCount;++i){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":%u",i?",":"",kSiteNames[i],c.sites[pass][i]);out+=row;}
        out+="}";}
    out+="}";
    // The director's Android entries (the pass's candidates): target id (+30), distance to it (+50), alertness.
    out+=",\"agents\":[";
    {const auto world=Word(base+0x12F0C88),d=world?Word(world+0x5C):0,entries=d?Word(d+0x18):0,count=d?Word(d+0x1C):0;
     bool first=true;
     if(entries&&count<=64)for(uint32_t i=0;i<count;++i){const auto e=entries+i*0x6C,agent=Word(e+4);if(!agent)continue;
        const auto kind=Word(Word(agent+0x64)+4);if(kind!=2&&kind!=7)continue;
        const auto target=Word(e+0x30),executor=Word(agent+0x34CC);float distance=0,yaw=0;Copy(e+0x50,&distance,4);Copy(agent+0x174,&yaw,4);if(!(yaw>-1e9f&&yaw<1e9f))yaw=0;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"id\":%u,\"target\":%u,\"distance\":%.2f,\"alert\":%u,\"yaw\":%.3f,\"current\":%s,\"copyCurrent\":%s}",first?"":",",
            Word(agent+0x50),target?Word(target+0x50):0u,distance,executor?Word(executor+8):0u,yaw,
            Word(d+0x100)==agent?"true":"false",copyState.current==agent?"true":"false");
        out+=row;first=false;}}
    out+="]}";
    return out;
}
}
