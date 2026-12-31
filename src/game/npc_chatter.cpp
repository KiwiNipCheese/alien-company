#include "game/npc_chatter.h"
#include "game/alien_perception.h"
#include "game/npc_position_native.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
uintptr_t base=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}

constexpr uint32_t kSpeakerSite=0x33B216,kNearSite=0x2DF548;   // 38BAF0 return sites
constexpr uint32_t kNearRange=0xDBBD84;                          // float: the 0x1C range
enum Role : unsigned {Host=0,CopyRole=1};

// One 2DF340 call on the game thread.
struct Scope {uintptr_t self=0;bool decided=false,copy=false,nearby=false;uintptr_t chosen=0;float hostDistance=-1,copyDistance=-1;};
thread_local Scope* scope=nullptr;

struct Census {
    uint32_t passes=0,decided=0,noCopy=0,chosen[2]{},speakerSites=0,nearSites=0,nearby[2]{},spoke[2]{},spokeNear[2]{};
    uint32_t lastCopyMs=0,lastCopyNearMs=0;float hostDistance=-1,copyDistance=-1;
} census;

using PassFn=void(__thiscall*)(void*);PassFn passOriginal=nullptr;

bool Position(uintptr_t body,float out[3]){
    return body&&Copy(body+0x70,out,12)&&std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);
}
float Distance(const float a[3],const float b[3]){const float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return std::sqrt(x*x+y*y+z*z);}
// Distance of `player` to the nearest member of the squad (338790's list, without its filters).
float Nearest(uintptr_t squad,uintptr_t player,uintptr_t other){
    float at[3]{};if(!Position(player,at))return 1e30f;
    const auto members=Word(squad+0x1C),count=Word(squad+0x20);
    float best=1e30f;if(!members||count>64)return best;
    for(uint32_t i=0;i<count;++i){const auto body=Word(members+i*0x44+4);float m[3]{};
        if(!body||body==player||body==other||!Position(body,m))continue;
        best=(std::fmin)(best,Distance(at,m));}
    return best;
}
void Decide(Scope& s,uintptr_t host){
    s.decided=true;s.chosen=host;
    if(!Config::Get().ownershipNpcChatterCopy)return;
    uintptr_t copy=0;uint32_t generation=0;
    if(!AlienPerceptionNoticeCopy(copy,generation)||!copy){Lock l;++census.noCopy;return;}
    const auto squad=Word(s.self);
    s.hostDistance=host?Nearest(squad,host,copy):1e30f;s.copyDistance=Nearest(squad,copy,host);
    s.copy=s.copyDistance<s.hostDistance;if(s.copy)s.chosen=copy;
    Lock l;++census.decided;++census.chosen[s.copy?CopyRole:Host];
    census.hostDistance=s.hostDistance<1e29f?s.hostDistance:-1;census.copyDistance=s.copyDistance<1e29f?s.copyDistance:-1;
    if(s.copy)census.lastCopyMs=GetTickCount();
}
void __fastcall Pass(void* self,void*){
    Scope s;s.self=reinterpret_cast<uintptr_t>(self);
    const auto before=Word(s.self+4);
    auto* saved=scope;scope=&s;
    passOriginal(self);
    scope=saved;
    if(!s.decided)return;                         // the line's time had not come (the usual case)
    const bool spoke=Word(s.self+4)!=before;     // +4 = the time of the last line, set when one is said
    Lock l;++census.passes;
    if(spoke){++census.spoke[s.copy?CopyRole:Host];if(s.nearby){++census.spokeNear[s.copy?CopyRole:Host];if(s.copy)census.lastCopyNearMs=GetTickCount();}}
}
bool Match(uintptr_t rva,const char* bytes,size_t n){uint8_t actual[16]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&!std::memcmp(actual,bytes,n);}
bool Calls(uintptr_t at,uintptr_t target){uint8_t op=0;return Copy(base+at,&op,1)&&op==0xE8&&Word(base+at+1)==uint32_t(target-(at+5));}
}  // namespace

void NpcChatterInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 2DF340: push ebp; mov ebp,esp; and esp,-40h; movsd xmm0,[game time]; a callback 2F24B0 stores (2F260F mov [esi+40],2DF340).
    // 2DF370 call 33B200; 33B200: movss xmm0,[0.0]; push esi; push ecx; mov esi,ecx; ...; 33B211 call 38BAF0;
    // 33B219 call 338790; 2DF543 call 38BAF0 (2DF541 push 0).
    const bool ok=Match(0x2DF340,"\x55\x8B\xEC\x83\xE4\xC0\xF2\x0F\x10\x05",10)&&Word(base+0x2DF34A)==base+0x12410A8&&
        Word(base+0x2F2612)==base+0x2DF340&&Calls(0x2DF370,0x33B200)&&Match(0x33B208,"\x56\x51\x8B\xF1",4)&&
        Calls(kSpeakerSite-5,0x38BAF0)&&Calls(0x33B219,0x338790)&&Match(0x2DF541,"\x6A\x00",2)&&Calls(kNearSite-5,0x38BAF0)&&
        Match(0x2DF553,"\x8B\x7D\x04",3);
    if(ok)installed=HookFunction(reinterpret_cast<void*>(base+0x2DF340),reinterpret_cast<void*>(&Pass),reinterpret_cast<void**>(&passOriginal));
    AIMP_INFO("npc chatter: squad idle chatter 2DF340 hook=%d (signature %d)",installed?1:0,ok?1:0);
}
bool NpcChatterPlayerForCaller(uintptr_t caller,uintptr_t ebp,uintptr_t& body){
    if(caller!=kSpeakerSite&&caller!=kNearSite)return false;
    if(!scope)return false;                       // 33B200/2DF340 outside the hooked pass: retail
    auto& s=*scope;
    if(!s.decided)Decide(s,npc_position_native::NativePlayer(base,Read));
    if(caller==kSpeakerSite){Lock l;++census.speakerSites;}
    else{
        // 2DF553: the speaker is [ebp+4] (the 33B200 record); 2DF594: 0x1C within [DBBD84].
        float range=0,speaker[3]{},player[3]{};
        s.nearby=Copy(base+kNearRange,&range,4)&&Position(Word(ebp+4),speaker)&&Position(s.chosen,player)&&Distance(speaker,player)<range;
        Lock l;++census.nearSites;if(s.nearby)++census.nearby[s.copy?CopyRole:Host];
    }
    if(!s.copy)return false;
    body=s.chosen;return true;
}
std::string NpcChatterJson(){
    char row[700];Lock l;const auto& c=census;const auto now=GetTickCount();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"enabled\":%s,\"passes\":%u,\"decided\":%u,\"noCopy\":%u,"
        "\"chosen\":{\"host\":%u,\"copy\":%u},\"sites\":{\"speaker\":%u,\"near\":%u},\"near\":{\"host\":%u,\"copy\":%u},"
        "\"spoke\":{\"host\":%u,\"copy\":%u},\"spokeNear\":{\"host\":%u,\"copy\":%u},\"lastCopyAgeMs\":%d,\"lastCopyNearAgeMs\":%d,"
        "\"hostDistance\":%.2f,\"copyDistance\":%.2f}",
        installed?"true":"false",Config::Get().ownershipNpcChatterCopy?"true":"false",c.passes,c.decided,c.noCopy,
        c.chosen[Host],c.chosen[CopyRole],c.speakerSites,c.nearSites,c.nearby[Host],c.nearby[CopyRole],
        c.spoke[Host],c.spoke[CopyRole],c.spokeNear[Host],c.spokeNear[CopyRole],
        c.lastCopyMs?int(now-c.lastCopyMs):-1,c.lastCopyNearMs?int(now-c.lastCopyNearMs):-1,c.hostDistance,c.copyDistance);
    return row;
}
}  // namespace aimp
