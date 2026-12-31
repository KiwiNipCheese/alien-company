#include "game/alien_hiding_probe.h"
#include "game/npc_position_native.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "core/hooks.h"
#include "core/twin.h"
#include "core/log.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp { namespace {
uintptr_t base=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
float Float(uintptr_t at){float v=0;Copy(at,&v,4);return std::isfinite(v)?v:0.f;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool Point(uintptr_t at,float out[3]){if(!Copy(at,out,12))return false;return std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);}
float Dist(const float a[3],const float b[3]){const float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return std::sqrt(x*x+y*y+z*z);}
float GameNow(){double v=0;Copy(base+0x12410A8,&v,8);return float(v);}
uint32_t Rva(uintptr_t p){return p>=base?uint32_t(p-base):0;}

// A local Alien this process simulates (native ownership).
bool LocalAlien(uintptr_t body){const auto spec=body?Word(body+0x64):0;return body&&Word(body)==base+0xEF5D80&&spec&&Word(spec+4)==1&&Byte(spec+0x1F);}
// 1 the local player, 2 the remote player's copy (spec+1C), 3 other, 0 none.
uint32_t TargetOf(uintptr_t alien,uintptr_t& target){const auto system=Word(alien+0x34A8),record=system?Word(system+0x10):0;target=record?Word(record+0x42C):0;
    if(!target)return 0;const auto local=npc_position_native::NativePlayer(base,Read);if(target==local)return 1;
    const auto spec=Word(target+0x64);return spec&&Byte(spec+0x1C)?2:3;}

enum Kind:uint8_t {JobChange=1,TaskSelect=2,ActionChange=3,FlagChange=4,HiddenChange=5};
struct Event {uint32_t ms=0;uint8_t kind=0;uint32_t alien=0,a=0,b=0,c=0;float pos[3]{},dTarget=-1,dAlien=-1,timer=0,age=0;uint32_t target=0;};
constexpr unsigned kEvents=96;Event events[kEvents];unsigned head=0,count=0;
void Push(const Event& e){events[(head+count)%kEvents]=e;if(count<kEvents)++count;else head=(head+1)%kEvents;}
struct Candidate {uint32_t task=0,kind=0,kindObj=0,index=0;float pos[3]{},weight=0,dTarget=-1;};
struct Seen {uintptr_t body=0;uint32_t job=0,jobType=0,action=0,flags=0,task=0;uint8_t hidden=0;};
Seen seen[4];
uint32_t selectCalls=0,selectChanges=0,selectNull=0,visits=0;
Candidate candidates[24];unsigned candidateCount=0;uint32_t candidateMs=0,candidateTask=0,candidateTotal=0;
Seen& SeenFor(uintptr_t body){for(auto& s:seen)if(s.body==body)return s;for(auto& s:seen)if(!s.body||!LocalAlien(s.body)){s={};s.body=body;return s;}seen[0]={};seen[0].body=body;return seen[0];}

using SelectFn=int*(__thiscall*)(void*,int*,uint32_t*);SelectFn selectOriginal=nullptr;
int* __fastcall Select(void* self,void*,int* out,uint32_t* area){
    auto* result=selectOriginal(self,out,area);
    const auto job=reinterpret_cast<uintptr_t>(self),alien=Word(job+0x10);
    if(!LocalAlien(alien))return result;
    uintptr_t target=0;const auto role=TargetOf(alien,target);
    float t[3]{},a[3]{};const bool haveT=target&&Point(target+0x70,t),haveA=Point(alien+0x70,a);
    const auto task=out?Word(reinterpret_cast<uintptr_t>(out)):0;const float now=GameNow();
    Lock lock;++selectCalls;if(!task)++selectNull;
    // The candidates of this step (the area list 36B9B0 scored).
    candidateCount=0;candidateTotal=0;candidateMs=GetTickCount();candidateTask=task;
    const auto table=Word(Word(job+0x24)+8);
    for(uintptr_t node=area?Word(reinterpret_cast<uintptr_t>(area)+0xA30):0;node&&candidateTotal<512;node=Word(node+0x20)){++candidateTotal;
        if(candidateCount>=24)continue;auto& c=candidates[candidateCount++];c={};c.task=Word(node+4);c.kindObj=Word(Word(node));c.kind=Word(Word(node)+0x10);
        c.index=Word(node+0x10);c.weight=table?Float(table+0xC+c.index*0x14):0;
        if(c.task&&Point(c.task+0x28,c.pos)&&haveT)c.dTarget=Dist(c.pos,t);}
    auto& s=SeenFor(alien);if(task==s.task)return result;s.task=task;++selectChanges;
    Event e;e.ms=GetTickCount();e.kind=TaskSelect;e.alien=Word(alien+0x50);e.a=task;e.b=task?Word(task+0x10):0;e.c=Word(job+0xC0);
    e.target=role;if(task&&Point(task+0x28,e.pos)){if(haveT)e.dTarget=Dist(e.pos,t);if(haveA)e.dAlien=Dist(e.pos,a);}
    e.timer=Float(job+0x98)-now;e.age=now-Float(job+0xB8);Push(e);
    return result;
}
}

void AlienHidingProbeInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(!twin::Active())return;
    // 36E2A0: push -1; push 112CFD9; mov eax,fs:[0]; the HIDING_PLAYER vtable ED7458 +3C.
    const uint8_t prologue[]={0x6A,0xFF,0x68};uint8_t actual[3]{};
    if(!Copy(base+0x36E2A0,actual,3)||std::memcmp(actual,prologue,3)||Word(base+0x36E2A3)!=base+0xD2CFD9||Word(base+0xED7458+0x3C)!=base+0x36E2A0)return;
    installed=HookFunction(reinterpret_cast<void*>(base+0x36E2A0),reinterpret_cast<void*>(&Select),reinterpret_cast<void**>(&selectOriginal));
    AIMP_INFO("alien hiding probe: HIDING_PLAYER selection step 36E2A0 installed=%d",installed?1:0);
}

// The Alien's own tree visit (argument 1), host or client alike: only Aliens this process runs.
void AlienHidingProbeVisit(uintptr_t executor,uint32_t argument){
    if(!installed||argument!=1)return;
    const auto body=Word(executor+0xC),id=Word(executor+0x10);
    if(Word(executor)!=base+0xEEDF24||Word(body+0x50)!=id||Word(body+0x34D8)!=executor||!LocalAlien(body))return;
    const auto mgr=Word(body+0x34DC),roleObj=mgr?Word(mgr+0x424):0,job=roleObj?Word(roleObj+4):0,jobType=job?Word(job+0xC):0;
    const auto actionObj=Word(body+0x36C),action=actionObj?Rva(Word(actionObj)):0;
    uint32_t flags=0;for(uint32_t i=0;i<32;++i)if(Byte(body+0x423C+i))flags|=1u<<i;
    const uint8_t hidden=Byte(body+0x2DA);
    uintptr_t target=0;const auto role=TargetOf(body,target);float t[3]{},a[3]{};const bool haveT=target&&Point(target+0x70,t);Point(body+0x70,a);
    const float now=GameNow();
    Lock lock;++visits;auto& s=SeenFor(body);
    auto push=[&](uint8_t kind,uint32_t x,uint32_t y,uint32_t z){Event e;e.ms=GetTickCount();e.kind=kind;e.alien=id;e.a=x;e.b=y;e.c=z;e.target=role;
        std::memcpy(e.pos,a,12);if(haveT)e.dTarget=Dist(a,t);if(job){e.timer=Float(job+0x98)-now;e.age=now-Float(job+0xB8);}Push(e);};
    if(job!=s.job||jobType!=s.jobType){push(JobChange,Rva(job?Word(job):0),jobType,job?Word(job+0xC0):0);s.job=job;s.jobType=jobType;s.task=0;}
    if(action!=s.action){push(ActionChange,action,s.action,0);s.action=action;}
    if(flags!=s.flags){push(FlagChange,flags,s.flags,0);s.flags=flags;}
    if(hidden!=s.hidden){push(HiddenChange,hidden,s.hidden,0);s.hidden=hidden;}
}

std::string AlienHidingProbeJson(){
    Lock lock;const auto now=GetTickCount();std::string o;char b[512];
    _snprintf_s(b,sizeof(b),_TRUNCATE,"{\"installed\":%s,\"visits\":%u,\"selectCalls\":%u,\"selectChanges\":%u,\"selectNull\":%u,\"candidates\":{\"ageMs\":%u,\"task\":\"%08X\",\"total\":%u,\"rows\":[",
        installed?"true":"false",visits,selectCalls,selectChanges,selectNull,candidateMs?now-candidateMs:0u,candidateTask,candidateTotal);o+=b;
    for(unsigned i=0;i<candidateCount;++i){const auto& c=candidates[i];
        _snprintf_s(b,sizeof(b),_TRUNCATE,"%s{\"task\":\"%08X\",\"kind\":%u,\"kindObjKind\":%u,\"index\":%u,\"weight\":%.2f,\"pos\":[%.2f,%.2f,%.2f],\"dTarget\":%.2f}",
            i?",":"",c.task,c.kind,c.kindObj,c.index,c.weight,c.pos[0],c.pos[1],c.pos[2],c.dTarget);o+=b;}
    o+="]},\"events\":[";
    static const char* names[]={"?","job","task","action","flags","hidden"};
    for(unsigned i=0;i<count;++i){const auto& e=events[(head+i)%kEvents];
        _snprintf_s(b,sizeof(b),_TRUNCATE,"%s{\"ms\":%u,\"ageMs\":%u,\"kind\":\"%s\",\"alien\":%u,\"a\":\"%X\",\"b\":\"%X\",\"c\":%u,\"target\":%u,\"pos\":[%.2f,%.2f,%.2f],\"dTarget\":%.2f,\"dAlien\":%.2f,\"timer\":%.2f,\"age\":%.2f}",
            i?",":"",e.ms,now-e.ms,names[e.kind<6?e.kind:0],e.alien,e.a,e.b,e.c,e.target,e.pos[0],e.pos[1],e.pos[2],e.dTarget,e.dAlien,e.timer,e.age);o+=b;}
    o+="]}";return o;
}
}
