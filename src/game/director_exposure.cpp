#include "game/director_exposure.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/npc_position_native.h"
#include "net/director_exposure_wire.h"
#include "net/frame_window.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp { namespace {
namespace wire = director_exposure_wire;
uintptr_t image=0;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Byte(uintptr_t at){uint8_t v=0;return Copy(at,&v,1)&&v!=0;}
bool Read(uintptr_t at,uint32_t* out){return at&&Copy(at,out,4);}
double Clock(uintptr_t rva){double v=0;Copy(image+rva,&v,8);return std::isfinite(v)?v:0;}

// The retail leaves, as 2FBEB0 calls them (thiscall on the menace object).
using RangeFn=bool(__thiscall*)(void*,uintptr_t,float*);   // 2CEC00, RET 8
using FrustumFn=bool(__thiscall*)(void*,uintptr_t);        // 2CEC70, RET 4 (argument unused)
using PollFn=bool(__thiscall*)(void*);                     // 2CEFA0
using IssueFn=void(__thiscall*)(void*,uintptr_t);          // 2CF080, RET 4
using ReleaseFn=void(__thiscall*)(void*);                  // 3F2510 (ecx = the handle)
RangeFn range=nullptr;FrustumFn frustum=nullptr;PollFn poll=nullptr;IssueFn issue=nullptr;ReleaseFn release=nullptr;
int natives=-1;   // -1 unchecked, 0 refused, 1 verified
bool Natives(){
    if(natives>=0)return natives==1;
    image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto match=[](uintptr_t rva,const char* bytes,size_t n){uint8_t actual[16]{};return Copy(image+rva,actual,n)&&!std::memcmp(actual,bytes,n);};
    auto calls=[&](uintptr_t at,uintptr_t to){return match(at,"\xE8",1)&&Word(image+at+1)==uint32_t(to-(at+5));};
    const bool ok=
        match(0x2CEC00,"\x55\x8B\xEC\x83\xE4\xF0\x83\xEC\x10\x8B\x81\xD0\x01\x00\x00",15)&&
        // 2CEC70: mov ecx,[1766A00] (the camera manager) at 2CEC80; reads ebx = this, [ebx+1D0]+70.
        match(0x2CEC70,"\x55\x8B\xEC\x83\xE4\xF0\x81\xEC\xF4\x00\x00\x00",12)&&match(0x2CEC80,"\x8B\x0D",2)&&Word(image+0x2CEC82)==image+0x1366A00&&
        // 2CEFA0: movsd xmm0,[16410A8] (the game clock); the handles at this+190, release 3F2510 at 2CF030.
        match(0x2CEFA0,"\xF2\x0F\x10\x05",4)&&Word(image+0x2CEFA4)==image+0x12410A8&&match(0x2CEFC8,"\x8D\xB5\x90\x01\x00\x00",6)&&calls(0x2CF030,0x3F2510)&&
        // 2CF080: lea edi,[ecx+190] at 2CF091; issue 3F9AD0 at 2CF20F.
        match(0x2CF080,"\x55\x8B\xEC\x83\xE4\xF0\x81\xEC\x94\x00\x00\x00",12)&&match(0x2CF091,"\x8D\xB9\x90\x01\x00\x00",6)&&calls(0x2CF20F,0x3F9AD0)&&
        match(0x3F2510,"\x56\x8B\xF1\x56\xE8",5)&&
        // 2FBEB0 calls them in this order: 2CEC00 (2FBF88), 2CEC70 (2FBF98), 2CEFA0 (2FBFB2), 2CF080 (2FC041).
        calls(0x2FBF88,0x2CEC00)&&calls(0x2FBF98,0x2CEC70)&&calls(0x2FBFB2,0x2CEFA0)&&calls(0x2FC041,0x2CF080);
    if(ok){range=reinterpret_cast<RangeFn>(image+0x2CEC00);frustum=reinterpret_cast<FrustumFn>(image+0x2CEC70);
        poll=reinterpret_cast<PollFn>(image+0x2CEFA0);issue=reinterpret_cast<IssueFn>(image+0x2CF080);release=reinterpret_cast<ReleaseFn>(image+0x3F2510);}
    natives=ok?1:0;
    AIMP_INFO("director exposure: retail exposure leaves (2CEC00/2CEC70/2CEFA0/2CF080, release 3F2510) %s",ok?"verified":"differ; client probe off");
    return ok;
}

// A private shadow menace object per replica Alien (AI thread only). The leaves
// read +1D0 (the Alien), the ray handles +190/+194/+198, the poll stamp +1E8 and
// the latch +1F0; the probe keeps retail's sticky +1F3 and seen stamp +1EC in it.
// A fresh handle holds 0x00FFFFFF: index bits set (no pool entry), type nibble 0
// (the ray pool), which 3F9AD0 keeps when it issues a ray; 3F2510 sets the index
// bits again and keeps the rest (tools/snapshot/director_probe_check.py).
struct alignas(16) Shadow {
    uint8_t bytes[0x200];
    uintptr_t alien;uint32_t generation;bool used;
};
Shadow shadows[2]{};
constexpr unsigned kHandles=0x190,kSeenAt=0x1EC,kSticky=0x1F3;
uintptr_t Base(Shadow& s){return reinterpret_cast<uintptr_t>(s.bytes);}
void Init(Shadow& s,uintptr_t alien,uint32_t generation){
    std::memset(s.bytes,0,sizeof(s.bytes));s.alien=alien;s.generation=generation;s.used=true;
    std::memcpy(s.bytes+0x1D0,&alien,4);
    for(unsigned i=0;i<3;++i){const uint32_t released=0x00FFFFFF;std::memcpy(s.bytes+kHandles+4*i,&released,4);}
}
uint32_t releasedCount=0,droppedCount=0;
// Release the shadow's three ray references the way 2CEFA0 does. A shadow of an
// earlier level is dropped without release (a release against a pool reset with
// that level could free another owner's entry): at most three references leak per
// level change, while the pool holds 16 x 256 entries.
void Retire(Shadow& s){
    if(!s.used)return;
    if(s.generation==CharacterSpawnGeneration()&&release){for(unsigned i=0;i<3;++i)release(s.bytes+kHandles+4*i);++releasedCount;}
    else ++droppedCount;
    s.used=false;s.alien=0;
}

// Client probe results, per Alien (shared with the session tick under the lock).
struct Probe {
    uint32_t pair[2]{};uintptr_t alien=0;
    // The newest probe frame, and the probe frames (all / seen) since the last send.
    uint8_t latestFlags=0;float latestK=1.f;uint32_t latestAt=0;
    uint32_t accFrames=0,accSeen=0;
    uint8_t sentFlags=0;uint32_t sentAt=0;bool everSent=false;
};
constexpr unsigned kProbes=2;
struct Client {
    std::atomic<bool> armed{false};
    uint64_t stream=0;uint32_t sequence=0;
    Probe probes[kProbes];
    uint32_t frames=0,inRange=0,onScreen=0,raysClear=0,seen=0,hidden=0,noPlayer=0,sent=0,sendFailed=0,stale=0,seenSent=0;
    float lastK=1.f;
} client;
struct HostSlot {uint32_t pair[2]{};wire::Report report;uint32_t receivedAt=0;bool used=false;};
struct Host {
    bool armed=false;wire::Receiver receiver;HostSlot slots[2];
    uint32_t received=0,accepted=0,rejected=0,stale=0,rateLimited=0,seenReports=0,full=0;
    const char* lastRefusal="none";
} host;
const char* role="off";uint64_t authorityKey=0;
bool loggedProbe=false,loggedSeenSend=false,loggedSeenReceive=false;

Probe* ProbeFor(uint32_t p0,uint32_t p1,uintptr_t alien){
    for(auto& p:client.probes)if(p.alien==alien&&p.pair[0]==p0&&p.pair[1]==p1)return &p;
    for(auto& p:client.probes)if(!p.alien||!p.latestAt||GetTickCount()-p.latestAt>wire::LiveMs){p={};p.alien=alien;p.pair[0]=p0;p.pair[1]=p1;return &p;}
    return nullptr;
}
}

void DirectorExposureProbe(uintptr_t menace){
    const bool armed=client.armed.load(std::memory_order_relaxed)&&Config::Get().directorExposureProbe;
    const auto generation=CharacterSpawnGeneration();
    if(!armed){for(auto& s:shadows)if(s.used)Retire(s);return;}
    if(!Natives()||!menace)return;
    const auto alien=Word(menace+0x1D0);
    if(!alien||Word(alien)!=image+0xEF5D80)return;
    const auto spec=Word(alien+0x64);if(!spec||Word(spec+4)!=1||Byte(spec+0x1F))return;   // a held replica Alien only
    const uint32_t p0=Word(alien+0x54),p1=Word(alien+0x58);if(!p0||!p1)return;
    // This Alien's shadow; a slot of an earlier level, or of an Alien no longer probed, is retired.
    Shadow* s=nullptr;
    for(auto& c:shadows)if(c.used&&(c.generation!=generation))Retire(c);
    for(auto& c:shadows)if(c.used&&c.alien==alien)s=&c;
    if(!s){for(auto& c:shadows)if(!c.used){s=&c;break;}
        if(!s){Retire(shadows[0]);s=&shadows[0];}
        Init(*s,alien,generation);}
    const auto player=npc_position_native::NativePlayer(image,Read);
    const auto shadow=reinterpret_cast<void*>(Base(*s));
    const float now=float(Clock(0x12410A8));
    uint8_t flags=0;float k=1.f;bool hidden=false,noPlayer=false;
    if(!player||Word(player)!=image+0xEF5D80)noPlayer=true;
    else if(Byte(alien+0x2DA))hidden=true;   // 37A300: an Alien hidden from view is never exposure (2FBEB0's first gate)
    else if(range(shadow,player,&k)&&std::isfinite(k)&&k>=0&&k<=1.f){
        flags|=wire::InRange;
        // 2FBF95..2FC046: frustum; if on screen or sticky, poll the rays; seen when clear.
        const bool onScreen=frustum(shadow,player);
        if(onScreen)flags|=wire::OnScreen;
        if(onScreen||s->bytes[kSticky]){
            if(poll(shadow)){
                flags|=wire::RaysClear|wire::Seen;
                s->bytes[kSticky]|=onScreen?1:0;std::memcpy(s->bytes+kSeenAt,&now,4);
            }else{
                float seenAt=0;std::memcpy(&seenAt,s->bytes+kSeenAt,4);
                if(now-seenAt>3.0f)s->bytes[kSticky]=0;   // 2FC04B: 3 s (11BBCE8) without clear rays
            }
            issue(shadow,player);
        }
    }else{k=1.f;s->bytes[kSticky]=0;}   // out of range (retail clears the sticky through its menace history)
    if(hidden||noPlayer){k=1.f;s->bytes[kSticky]=0;}
    const auto tick=GetTickCount();
    Lock l;
    ++client.frames;if(hidden)++client.hidden;if(noPlayer)++client.noPlayer;
    if(flags&wire::InRange){++client.inRange;client.lastK=k;}
    if(flags&wire::OnScreen)++client.onScreen;
    if(flags&wire::RaysClear)++client.raysClear;
    if(flags&wire::Seen)++client.seen;
    if(auto* p=ProbeFor(p0,p1,alien)){
        p->latestFlags=flags;p->latestK=k;p->latestAt=tick;
        ++p->accFrames;if(flags&wire::Seen)++p->accSeen;
    }
    if(!loggedProbe){loggedProbe=true;AIMP_INFO("director exposure: client probe running on the replica Alien %08X:%08X (shadow %p)",p0,p1,shadow);}
}

DirectorExposureReport DirectorExposureLatest(uint32_t pair0,uint32_t pair1){
    DirectorExposureReport out;const auto now=GetTickCount();
    AcquireSRWLockShared(&lock);
    if(host.armed)for(const auto& s:host.slots){
        if(!s.used||s.pair[0]!=pair0||s.pair[1]!=pair1)continue;
        const auto& r=s.report;
        out.live=wire::Live(now,s.receivedAt);
        out.fresh=out.live&&wire::Fresh(now,s.receivedAt,r.ageMs,frame_window::PeerLeaseMs(wire::FreshFloorMs));
        out.seen=(r.flags&wire::Seen)!=0;out.inRange=(r.flags&wire::InRange)!=0;
        out.onScreen=(r.flags&wire::OnScreen)!=0;out.raysClear=(r.flags&wire::RaysClear)!=0;
        out.k=r.k;out.ageMs=now-s.receivedAt+r.ageMs;
    }
    ReleaseSRWLockShared(&lock);
    return out;
}

void DirectorExposureTick(uint64_t authority,const uint64_t* admitted,unsigned count){
    const auto self=SteamTransport::Get().SelfSteamId();const auto r=FullPlayerRemoteGetSnapshot();
    bool peerAdmitted=false;for(unsigned i=0;i<count;++i)peerAdmitted|=admitted&&admitted[i]&&admitted[i]==r.peerId;
    const bool bound=r.active&&r.bound&&!r.restartRequired&&!r.inputRevoked&&peerAdmitted&&r.generation==CharacterSpawnGeneration();
    wire::Report send[kProbes];unsigned sending=0;
    {Lock l;
        if(!authority||!self){role="off";client.armed=false;host.armed=false;return;}
        if(authorityKey!=authority){authorityKey=authority;host.receiver={};for(auto& s:host.slots)s={};for(auto& p:client.probes)p={};}
        if(authority==self){role="host";client.armed=false;host.armed=bound;if(!bound)for(auto& s:host.slots)s={};return;}
        role="client";host.armed=false;
        const bool armed=bound&&r.peerId==authority&&Config::Get().directorExposureProbe;
        client.armed=armed;
        if(!armed){for(auto& p:client.probes)p.accFrames=p.accSeen=0;return;}
        if(!client.stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);client.stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart)^0x44585031ull)|1;}
        const auto now=GetTickCount();
        for(auto& p:client.probes){
            if(!p.alien||!p.latestAt)continue;
            const auto age=now-p.latestAt;
            if(age>wire::MaxAgeMs){++client.stale;continue;}   // the replica's update stopped: no report, the host's stream ages out
            const uint8_t state=p.latestFlags&(wire::Seen|wire::InRange);
            const bool changed=!p.everSent||state!=(p.sentFlags&(wire::Seen|wire::InRange));
            if(!wire::Due(changed,(p.latestFlags&wire::InRange)!=0,now-p.sentAt))continue;
            wire::Report out;out.stream=client.stream;out.sequence=++client.sequence;if(!out.sequence)out.sequence=++client.sequence;
            out.pair[0]=p.pair[0];out.pair[1]=p.pair[1];
            // The newest probe frame decides (the host tops up while it is fresh and seen);
            // seenFrames counts the seen frames since the last send.
            out.flags=p.latestFlags;out.k=p.latestK;
            out.ageMs=uint16_t(age);out.seenFrames=uint16_t(p.accSeen>0xFFFF?0xFFFF:p.accSeen);
            if(!(out.flags&wire::Seen))out.seenFrames=0;
            if(!(out.flags&wire::InRange)){out.flags=0;out.k=1.f;}
            p.sentFlags=out.flags;p.sentAt=now;p.everSent=true;p.accFrames=p.accSeen=0;
            send[sending++]=out;
        }
    }
    for(unsigned i=0;i<sending;++i){uint8_t bytes[wire::Bytes];const auto n=wire::Encode(send[i],bytes,sizeof(bytes));
        const bool ok=n&&SteamTransport::Get().Send(authority,bytes,n,P2PSend::UnreliableNoDelay);
        bool first=false;
        {Lock l;if(ok){++client.sent;if(send[i].flags&wire::Seen){++client.seenSent;first=!loggedSeenSend;loggedSeenSend=true;}}else ++client.sendFailed;}
        if(first)AIMP_INFO("director exposure: first seen report sent (k=%.2f, %u frames)",send[i].k,unsigned(send[i].seenFrames));
    }
}

bool DirectorExposureReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||wire::Get(data,4)!=wire::Magic)return false;
    wire::Report report;const bool decoded=wire::Decode(data,size,report);
    const auto r=FullPlayerRemoteGetSnapshot();const auto now=GetTickCount();
    bool first=false;
    {Lock l;++host.received;
        if(!host.armed||!decoded){++host.rejected;host.lastRefusal=decoded?"not_host_with_bound_copy":"malformed";return true;}
        if(!r.active||!r.bound||r.peerId!=sender||r.restartRequired||r.inputRevoked){++host.rejected;host.lastRefusal="sender_is_not_the_copy";return true;}
        const auto verdict=host.receiver.Admit(report,now);
        if(verdict==wire::Receiver::Verdict::Stale){++host.stale;return true;}
        if(verdict==wire::Receiver::Verdict::RateLimited){++host.rateLimited;return true;}
        HostSlot* slot=nullptr;
        for(auto& s:host.slots)if(s.used&&s.pair[0]==report.pair[0]&&s.pair[1]==report.pair[1])slot=&s;
        if(!slot)for(auto& s:host.slots)if(!s.used||!wire::Live(now,s.receivedAt)){slot=&s;break;}
        if(!slot){++host.full;return true;}
        slot->used=true;slot->pair[0]=report.pair[0];slot->pair[1]=report.pair[1];slot->report=report;slot->receivedAt=now;
        ++host.accepted;if(report.flags&wire::Seen){++host.seenReports;first=!loggedSeenReceive;loggedSeenReceive=true;}
    }
    if(first)AIMP_INFO("director exposure: first seen report from the client for %08X:%08X (k=%.2f)",report.pair[0],report.pair[1],report.k);
    return true;
}

void DirectorExposureReset(){
    Lock l;role="off";client.armed=false;host.armed=false;host.receiver={};for(auto& s:host.slots)s={};
    for(auto& p:client.probes)p={};authorityKey=0;
}

std::string DirectorExposureJson(){
    std::string out;char row[640];const auto now=GetTickCount();
    Lock l;
    _snprintf_s(row,sizeof(row),_TRUNCATE,
        "{\"role\":\"%s\",\"enabled\":%s,\"natives\":%d,\"client\":{\"armed\":%s,\"frames\":%u,\"inRange\":%u,\"onScreen\":%u,\"raysClear\":%u,"
        "\"seen\":%u,\"hidden\":%u,\"noPlayer\":%u,\"lastK\":%.3f,\"sent\":%u,\"seenSent\":%u,\"sendFailed\":%u,\"stale\":%u,"
        "\"shadows\":%u,\"released\":%u,\"dropped\":%u},",
        role,Config::Get().directorExposureProbe?"true":"false",natives,client.armed.load()?"true":"false",client.frames,client.inRange,client.onScreen,
        client.raysClear,client.seen,client.hidden,client.noPlayer,client.lastK,client.sent,client.seenSent,client.sendFailed,client.stale,
        unsigned(shadows[0].used)+unsigned(shadows[1].used),releasedCount,droppedCount);
    out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,
        "\"host\":{\"armed\":%s,\"received\":%u,\"accepted\":%u,\"rejected\":%u,\"stale\":%u,\"rateLimited\":%u,\"full\":%u,\"seenReports\":%u,"
        "\"lastRefusal\":\"%s\",\"reports\":[",
        host.armed?"true":"false",host.received,host.accepted,host.rejected,host.stale,host.rateLimited,host.full,host.seenReports,host.lastRefusal);
    out+=row;bool first=true;
    for(const auto& s:host.slots){if(!s.used)continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"flags\":%u,\"k\":%.3f,\"ageMs\":%u,\"seenFrames\":%u,\"sequence\":%u}",
            first?"":",",s.pair[0],s.pair[1],unsigned(s.report.flags),s.report.k,unsigned(now-s.receivedAt+s.report.ageMs),unsigned(s.report.seenFrames),s.report.sequence);
        out+=row;first=false;}
    out+="]}}";
    return out;
}
}
