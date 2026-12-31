#include "game/npc_death_fall.h"
#include "game/character_spawn.h"
#include "game/evaluated_pose_rig.h"
#include "game/npc_kind.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
constexpr uintptr_t kCharacter=0xEF5D80,kPostMessage=0x3760C0,kDeathAction=0xEAC280,kRegistry=0x1307A48;
constexpr uint32_t kDie=0x1A,kDeathType=13,kMessageBytes=0x50,kMessageType=0x40;
constexpr uint32_t kHips=0x9000B1D7,kHead=0x305A7FC3;
constexpr uint32_t kAskForMs=900;      // after that the engine's own fallback (39140, 1.0 s) has it
uintptr_t Image(){static const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));return base;}
bool Copy(uintptr_t at,void* out,size_t n){
    if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool Put(uintptr_t at,uint32_t v){__try{*reinterpret_cast<volatile uint32_t*>(at)=v;return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
std::atomic<int> paceAsked{-1};
bool IsBody(uintptr_t body,uint32_t id){return body&&id&&Word(body)==Image()+kCharacter&&Word(body+0x50)==id;}
bool Registered(uintptr_t body){for(unsigned i=0;i<18;++i)if(body&&Word(Image()+kRegistry+i*0xB0)==body)return true;return false;}

struct Pending {uintptr_t body=0;uint32_t id=0,generation=0,at=0;};
constexpr unsigned kPending=18;
SRWLOCK pendingLock=SRWLOCK_INIT;Pending pending[kPending];
constexpr uint32_t kShowHostMs=1500;std::atomic<uintptr_t> shown[4];std::atomic<uint32_t> shownAt[4],shownNext{0};      // bodies let go by the Alien
std::atomic<uint32_t> waiting{0},asked{0},refused{0},permitted{0};

using Post=void(__thiscall*)(void*,const void*);
bool PostCall(uintptr_t body,const void* message){
    __try{reinterpret_cast<Post>(Image()+kPostMessage)(reinterpret_cast<void*>(body),message);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool PostReady(){
    static const bool ok=[]{const uint8_t want[]={0x8B,0x44,0x24,0x04,0x56,0x8D,0xB1,0xE0,0x33,0x00,0x00,0x50,0x8B,0xCE,0xE8};uint8_t is[sizeof(want)]{};
        const bool same=Copy(Image()+kPostMessage,is,sizeof(is))&&!std::memcmp(is,want,sizeof(want));
        if(!same)AIMP_WARN("npc death: the engine's message call is not where it should be; the dead fall by its fallback");return same;}();
    return ok;
}

// What a death looked like.
struct Death {
    uintptr_t body=0;uint32_t id=0,generation=0,kind=0,leaf=0,parent=0,at=0,actionMs=0,ragdollMs=0,lowMs=0,steeringMs=0,actions=0,lastSeen=0,measuredAt=0,lastHealth=0,diedIn=0,upAt=0,upFrames=0;
    float floor=0,hips[3]{},height=0,highest=0,apart=-1;uint8_t serial=0;
    bool dead=false,foundDead=false,action=false,ragdoll=false,low=false,steering=false,told=false,upTold=false,bones=false;
};
constexpr unsigned kDeaths=24;
SRWLOCK deathLock=SRWLOCK_INIT;Death deaths[kDeaths];
constexpr float kLowM=.5f,kUpM=.8f;
bool Hips(uintptr_t body,float out[3]){
    static thread_local evaluated_pose::Rig rig;
    if(!evaluated_pose::Read(Image(),body,rig,Word,Copy))return false;
    float root[3]{},yaw=0;if(!Copy(body+0x70,root,12)||!Copy(body+0x174,&yaw,4))return false;
    for(unsigned i=0;i<rig.count;++i)if(rig.hashes[i]==kHips){bones::Trs t;
        if(!Copy(rig.model+i*sizeof(bones::Trs),&t,sizeof(t))||!std::isfinite(t.t[0]+t.t[1]+t.t[2]+yaw))return false;
        const float s=std::sin(yaw),c=std::cos(yaw);
        out[0]=root[0]+c*t.t[0]+s*t.t[2];out[1]=root[1]+t.t[1];out[2]=root[2]-s*t.t[0]+c*t.t[2];return true;}
    return false;
}
}
void NpcDeathFallCommitted(uintptr_t body,uint32_t id,uint32_t generation,uint32_t kind){
    // The Alien and the facehugger die by paths of their own.
    if(!Config::Get().npcDeathFall||kind==npc_kind::Alien||kind==5||!npc_kind::Generic(kind))return;
    if(Config::Get().npcKillPicture){bool held=false;AcquireSRWLockShared(&deathLock);
        for(const auto& d:deaths)held|=d.body==body&&d.id==id&&d.generation==generation&&d.lastHealth==1;
        ReleaseSRWLockShared(&deathLock);
        if(held){const auto n=shownNext++%4;shownAt[n]=GetTickCount();shown[n]=body;AIMP_INFO("npc kill: id=%u is let go",id);}}
    AcquireSRWLockExclusive(&pendingLock);
    Pending* row=nullptr;for(auto& p:pending)if(p.body==body||(!row&&!p.body))row=&p;
    if(row){if(!row->body)++waiting;*row={body,id,generation,GetTickCount()};}
    ReleaseSRWLockExclusive(&pendingLock);
}
bool NpcDeathFallShowsHost(uintptr_t body){
    for(unsigned i=0;i<4;++i)if(body&&shown[i].load(std::memory_order_acquire)==body&&uint32_t(GetTickCount()-shownAt[i].load())<kShowHostMs)return true;
    return false;
}
void NpcDeathFallDropped(uintptr_t body,unsigned frames,bool done,unsigned again,float lowest,float lift){
    if(again){AIMP_WARN("npc kill: id=%u fell through the floor (%.2f m); put back, %.2f m higher (%u)",Word(body+0x50),lowest,lift,again);return;}
    if(!done)for(auto& s:shown){auto was=body;s.compare_exchange_strong(was,0);}
    if(done)AIMP_INFO("npc kill: id=%u drops from the host's pose (%u frames; its lowest part %.2f m over the floor, lifted %.2f m)",Word(body+0x50),frames,lowest,lift);
    else AIMP_WARN("npc kill: id=%u falls from its own stance: its ragdoll did not start in %u frames",Word(body+0x50),frames);
}
const char* NpcPaceLever(int pace){if(pace<-1||pace>3)return "npc_pace_bad_command";paceAsked=pace;return pace<0?"npc_pace_off":"npc_pace_on";}
void NpcDeathFallAiPhase(uintptr_t body){
    if(const int pace=paceAsked.load(std::memory_order_relaxed);pace>=0&&body&&Word(body)==Image()+kCharacter){
        const auto spec=Word(body+0x64),steering=Word(body+0x42A8),kind=Word(spec+4);
        if(spec&&steering&&!Byte(spec+0x1C)&&Byte(spec+0x1F)&&kind!=npc_kind::Alien&&npc_kind::Generic(kind)&&Word(steering+0x194)<=3)Put(steering+0x194,uint32_t(pace));
    }
    if(!waiting.load(std::memory_order_acquire)||!body)return;
    Pending work;AcquireSRWLockExclusive(&pendingLock);
    for(auto& p:pending)if(p.body==body){work=p;p={};--waiting;break;}
    ReleaseSRWLockExclusive(&pendingLock);
    if(!work.body)return;
    const auto now=GetTickCount();const auto action=Word(body+0x36C);
    const auto why=!IsBody(body,work.id)||work.generation!=CharacterSpawnGeneration()?"another body":(Word(body+0x33C)&0xffff)?"alive":uint32_t(now-work.at)>kAskForMs?"too late":
        Byte(body+0x297)?"in a grab":!action||Word(action+4)!=body?"no action":Byte(action+0x1A)==kDeathType?"it falls already":!PostReady()?"no message call":nullptr;
    if(why){++refused;AIMP_INFO("npc death: id=%u is not told to fall (%s)",work.id,why);return;}
    // Who struck it last (3D2850 and the hit receivers keep it here): the side it falls to. Unknown: itself, as the engine's own fallback says.
    uintptr_t source=Word(body+0x1194);if(!source||!Registered(source)||!IsBody(source,Word(body+0x1198)))source=body;
    alignas(16) uint8_t message[kMessageBytes]{};const auto from=uint32_t(source);std::memcpy(message,&from,4);std::memcpy(message+kMessageType,&kDie,4);
    const auto before=Word(action);const auto ok=PostCall(body,message);const auto after=Word(body+0x36C);
    ++asked;AIMP_INFO("npc death: id=%u is told to fall %u ms after its health was 0, struck by id %u: action %06X -> %06X%s",work.id,uint32_t(now-work.at),
        source==body?0:Word(source+0x50),before?before-uint32_t(Image()):0,Word(after)?Word(after)-uint32_t(Image()):0,ok?"":" (the engine refused)");
}
bool NpcDeathFallPermits(uintptr_t body,uintptr_t request){
    if(!Config::Get().npcDeathFall||!body||Word(body)!=Image()+kCharacter||(Word(body+0x33C)&0xffff))return false;
    if(Word(request)!=Image()+0xEB198C||Word(request+0x10)!=5||Word(request+0x1C)!=kDeathType||Word(request+0x14)!=body+0x2CD0)return false;
    ++permitted;return true;
}
void NpcDeathWatch(uintptr_t body,uint32_t id,uint32_t generation,uint32_t kind,uint32_t leaf,uint32_t parent,const float* hostRoot){
    if(!IsBody(body,id))return;
    const auto now=GetTickCount();const auto packed=Word(body+0x33C);const bool dead=(packed>>16)&&!(packed&0xffff);
    AcquireSRWLockExclusive(&deathLock);
    Death* d=nullptr;Death* spare=nullptr;
    for(auto& x:deaths){if(x.body==body&&x.id==id&&x.generation==generation){d=&x;break;}
        if(!spare||(x.lastSeen<spare->lastSeen))spare=&x;}
    if(!d){d=spare;*d={};d->body=body;d->id=id;d->generation=generation;d->kind=kind;d->leaf=leaf;d->parent=parent;d->dead=d->foundDead=dead;d->at=now;
        float root[3]{};if(Copy(body+0x70,root,12))d->floor=root[1];}
    d->lastSeen=now;
    if(!dead){d->dead=d->foundDead=false;d->lastHealth=packed&0xffff;float root[3]{};if(Copy(body+0x70,root,12)&&std::isfinite(root[1]))d->floor=root[1];ReleaseSRWLockExclusive(&deathLock);return;}
    if(!d->dead){d->dead=true;d->at=now;d->serial=0;d->diedIn=0;d->upAt=d->upFrames=0;}
    const auto since=uint32_t(now-d->at);const auto action=Word(body+0x36C);
    if(!d->diedIn&&action&&Word(action))d->diedIn=Word(action)-uint32_t(Image());
    const auto type=action?Byte(action+0x1A):0;const auto serial=action?Byte(action+0x19):0;
    if(type>=kDeathType&&type<=15&&serial!=d->serial){d->serial=serial;++d->actions;if(!d->action){d->action=true;d->actionMs=since;}}
    const auto dolls=Word(body+0x3F0+0x324);
    if(!d->ragdoll&&dolls&&Byte(dolls+0x138)){d->ragdoll=true;d->ragdollMs=since;}
    if(!d->steering&&!Word(body+0x42A8)){d->steering=true;d->steeringMs=since;}
    if(since>8000&&uint32_t(now-d->measuredAt)<500){ReleaseSRWLockExclusive(&deathLock);return;}
    d->measuredAt=now;float hips[3]{};d->bones=Hips(body,hips);
    if(d->bones){std::memcpy(d->hips,hips,12);d->height=hips[1]-d->floor;
        if(d->height<kLowM&&!d->low){d->low=true;d->lowMs=since;d->highest=d->height;}
        if(d->low&&d->height>d->highest)d->highest=d->height;
        if(d->low&&d->height>kUpM){if(!d->upFrames++)d->upAt=since;}
        if(hostRoot)d->apart=std::hypot(hips[0]-hostRoot[0],hips[2]-hostRoot[2]);}
    const Death out=*d;const bool tell=!d->told&&!d->foundDead&&since>=5000,up=d->low&&d->highest>kUpM&&!d->upTold;
    if(tell)d->told=true;if(up)d->upTold=true;
    ReleaseSRWLockExclusive(&deathLock);
    if(tell){char low[40];if(out.low)_snprintf_s(low,sizeof(low),_TRUNCATE,"%u ms",out.lowMs);else _snprintf_s(low,sizeof(low),_TRUNCATE,"NEVER (%.2f m)",out.height);
        AIMP_INFO("npc death: id=%u (%s, %08X) died: death action after %d ms (%u of them), in action %06X, ragdoll after %d ms, hips under 0.5 m after %s, now %.2f m; lies at %.2f %.2f %.2f%s%s",out.id,
            npc_kind::Name(out.kind),out.parent,out.action?int(out.actionMs):-1,out.actions,out.diedIn,out.ragdoll?int(out.ragdollMs):-1,low,out.height,out.hips[0],out.hips[1],out.hips[2],
            out.apart>=0?", off the host's by ":"",out.apart>=0?[&]{static thread_local char m[24];_snprintf_s(m,sizeof(m),_TRUNCATE,"%.2f m",out.apart);return m;}():"");}
    if(up)AIMP_WARN("npc death: id=%u (%s, %08X) is up again: hips %.2f m high %u ms after its death",out.id,npc_kind::Name(out.kind),out.parent,out.highest,since);
}
void NpcDeathWatchReset(){AcquireSRWLockExclusive(&deathLock);for(auto& d:deaths)d={};ReleaseSRWLockExclusive(&deathLock);}
std::atomic<uint32_t> heldTestMs{0};
const char* NpcDeathHeldTwin(uint32_t ms){heldTestMs=ms>5000?5000:ms;return ms?"npc_held_on":"npc_held_off";}
bool NpcDeathHeldForTest(uintptr_t body){
    const auto ms=heldTestMs.load(std::memory_order_relaxed);if(!ms||!body)return false;bool held=false;const auto now=GetTickCount();
    AcquireSRWLockShared(&deathLock);for(const auto& d:deaths)if(d.body==body&&d.generation==CharacterSpawnGeneration())held|=!d.dead||uint32_t(now-d.at)<ms;
    ReleaseSRWLockShared(&deathLock);return held;
}
std::string NpcDeathFallJson(){
    char row[512];std::string s;_snprintf_s(row,sizeof(row),_TRUNCATE,"{\"on\":%s,\"asked\":%u,\"notAsked\":%u,\"permitted\":%u,\"rows\":[",Config::Get().npcDeathFall?"true":"false",
        asked.load(),refused.load(),permitted.load());s=row;
    bool first=true;AcquireSRWLockShared(&deathLock);
    for(const auto& d:deaths)if(d.body&&d.dead&&d.generation==CharacterSpawnGeneration()){
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"id\":%u,\"kind\":%u,\"atMs\":%u,\"foundDead\":%s,\"actionMs\":%d,\"actions\":%u,\"ragdollMs\":%d,\"lowMs\":%d,\"steeringMs\":%d,"
            "\"height\":%.3f,\"highest\":%.3f,\"upFrames\":%u,\"upMs\":%u,\"hips\":[%.3f,%.3f,%.3f],\"apart\":%.3f,\"bones\":%s}",first?"":",",d.leaf,d.parent,d.id,d.kind,d.at,d.foundDead?"true":"false",
            d.action?int(d.actionMs):-1,d.actions,d.ragdoll?int(d.ragdollMs):-1,d.low?int(d.lowMs):-1,d.steering?int(d.steeringMs):-1,d.height,d.highest,d.upFrames,d.upAt,d.hips[0],d.hips[1],d.hips[2],d.apart,d.bones?"true":"false");
        s+=row;first=false;}
    ReleaseSRWLockShared(&deathLock);return s+"]}";
}
}
