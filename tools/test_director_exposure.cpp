// Compile the production client probe, sender and host receiver. The retail
// leaves (2CEC00 range, 2CEC70 frustum, 2CEFA0 poll, 2CF080 issue, 3F2510
// release) are explicit boundary doubles: this proves the order, the sticky
// rule, the shadow's lifetime, the send cadence and the host's gates, not what
// the game's camera or ray pool answer (that is the twin's director_menace_client).
#include <windows.h>
DWORD ExposureTestTick();
#define GetTickCount ExposureTestTick
#include "game/director_exposure.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <vector>

namespace fixture {
unsigned char* module=nullptr;
unsigned char alien[0x3600]{},spec[0x40]{},player[0x400]{},menace[0x200]{},world[0x40]{},manager[0x100]{},players[4]{};
uint32_t generation=7,now=1000;
bool inRange=true,onScreen=true,clear=true;float k=0.25f;
unsigned ranges=0,frustums=0,polls=0,issues=0,releases=0;
std::vector<uintptr_t> released;
std::vector<std::vector<uint8_t>> packets;uint64_t self=2,sentTo=0;
aimp::FullPlayerRemoteSnapshot remote;
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,unsigned at,uint32_t v){std::memcpy(static_cast<unsigned char*>(p)+at,&v,4);}
void Clock(double t){std::memcpy(module+0x12410A8,&t,8);}
uintptr_t ShadowAlien(void* s){uint32_t v=0;std::memcpy(&v,static_cast<unsigned char*>(s)+0x1D0,4);return v;}
bool __fastcall Range(void* s,void*,uintptr_t target,float* out){++ranges;assert(ShadowAlien(s)==P(alien)&&target==P(player));*out=k;return inRange;}
bool __fastcall Frustum(void* s,void*,uintptr_t target){++frustums;assert(ShadowAlien(s)==P(alien)&&target==P(player));return onScreen;}
bool __fastcall Poll(void* s,void*){++polls;assert(ShadowAlien(s)==P(alien));return clear;}
void __fastcall Issue(void* s,void*,uintptr_t target){++issues;assert(ShadowAlien(s)==P(alien)&&target==P(player));
    // 3F9AD0 writes the handles in place.
    for(unsigned i=0;i<3;++i)W(s,0x190+4*i,0x00000100u+i);}
void __fastcall Release(void* handle,void*){++releases;released.push_back(P(handle));W(handle,0,0x00FFFFFF);}
void Setup(){
    using namespace aimp;
    if(!module)module=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x1400000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    assert(module);image=P(module);natives=1;
    range=reinterpret_cast<RangeFn>(&Range);frustum=reinterpret_cast<FrustumFn>(&Frustum);poll=reinterpret_cast<PollFn>(&Poll);
    issue=reinterpret_cast<IssueFn>(&Issue);release=reinterpret_cast<ReleaseFn>(&Release);
    std::memset(alien,0,sizeof(alien));std::memset(spec,0,sizeof(spec));std::memset(player,0,sizeof(player));std::memset(menace,0,sizeof(menace));
    W(alien,0,image+0xEF5D80);W(alien,0x64,P(spec));W(spec,4,1);W(alien,0x54,0x1C3460B3);W(alien,0x58,0x26685B31);
    W(player,0,image+0xEF5D80);W(menace,0x1D0,P(alien));
    W(module,0x12F0C88,P(world));W(world,8,P(manager));W(manager,0x84,1);W(manager,0x80,P(players));W(players,0,P(player));
    Clock(50.0);inRange=onScreen=clear=true;k=0.25f;ranges=frustums=polls=issues=releases=0;released.clear();packets.clear();
    for(auto& s:shadows)s={};client.frames=client.seen=client.inRange=client.onScreen=client.raysClear=client.sent=client.seenSent=0;
    DirectorExposureReset();Config::Get().directorExposureProbe=true;
    remote={};remote.active=remote.bound=true;remote.generation=generation;
}
void Probe(){aimp::DirectorExposureProbe(P(menace));}
// The client: the host is 1, this process 2; the host's copy here is bound.
void ClientTick(){remote.peerId=1;self=2;const uint64_t admitted[1]{1};aimp::DirectorExposureTick(1,admitted,1);}
aimp::director_exposure_wire::Report Last(){aimp::director_exposure_wire::Report r;assert(!packets.empty()&&aimp::director_exposure_wire::Decode(packets.back().data(),unsigned(packets.back().size()),r));return r;}

void ClientProbe(){Setup();using namespace aimp;namespace w=director_exposure_wire;
    // Not armed (no session tick yet): nothing runs, nothing is sent.
    Probe();assert(!ranges&&!frustums&&!polls);
    ClientTick();assert(client.armed);
    // In range, on screen, clear rays: retail's seen branch, then the rays are re-issued.
    Probe();assert(ranges==1&&frustums==1&&polls==1&&issues==1&&client.seen==1);
    assert(shadows[0].used&&shadows[0].bytes[0x1F3]==1);
    now+=5;ClientTick();{const auto r=Last();assert(r.flags==(w::InRange|w::OnScreen|w::RaysClear|w::Seen)&&r.k==0.25f&&r.seenFrames==1&&
        r.pair[0]==0x1C3460B3&&r.pair[1]==0x26685B31&&r.ageMs==5&&sentTo==1);}
    // Nothing changed: the next report is due after 100 ms in range.
    Probe();now+=50;ClientTick();assert(packets.size()==1);
    now+=60;ClientTick();assert(packets.size()==2&&(Last().flags&w::Seen));
    // Off screen but sticky: the rays are still polled; seen while they stay clear (2FBF9D).
    onScreen=false;Probe();assert(polls==3&&client.seen==3);
    // Rays blocked: not seen; the sticky survives 3 s without clear rays, then clears and polling stops.
    clear=false;Clock(52.0);Probe();assert(polls==4&&client.seen==3&&shadows[0].bytes[0x1F3]==1);
    Clock(53.5);Probe();assert(polls==5&&shadows[0].bytes[0x1F3]==0);
    Probe();assert(polls==5&&frustums==6);   // off screen, no sticky: no poll, no issue
    now+=10;ClientTick();{const auto r=Last();assert(r.flags==w::InRange&&!r.seenFrames);}   // the change goes out at once
    // Out of range: no frustum; the report is an empty heartbeat once a second.
    inRange=false;onScreen=clear=true;Probe();assert(frustums==6);
    now+=10;ClientTick();assert(Last().flags==0&&Last().k==1.f);
    const auto n=packets.size();Probe();now+=500;ClientTick();assert(packets.size()==n);
    Probe();now+=600;ClientTick();assert(packets.size()==n+1);
    // A probe frame older than 1 s is not reported (the replica's update stopped).
    now+=1200;ClientTick();assert(packets.size()==n+1&&client.stale>=1);
    // The Alien hidden from view: no leaves at all (2FBEB0's first gate), never seen.
    inRange=true;alien[0x2DA]=1;const auto r0=ranges;Probe();assert(ranges==r0);alien[0x2DA]=0;
    // A local Alien (spec+1F) is the host's: the probe leaves it alone.
    spec[0x1F]=1;Probe();assert(ranges==r0);spec[0x1F]=0;
    // Disarmed (probe knob off): the shadow's three ray references are released, in the shadow.
    Probe();assert(shadows[0].used);
    Config::Get().directorExposureProbe=false;Probe();assert(releases==3&&!shadows[0].used);
    for(unsigned i=0;i<3;++i)assert(released[i]==P(shadows[0].bytes)+0x190+4*i);
    // A shadow from an earlier level is dropped without touching its handles.
    Config::Get().directorExposureProbe=true;Probe();assert(shadows[0].used&&shadows[0].generation==generation);
    ++generation;Probe();assert(releases==3&&shadows[0].used&&shadows[0].generation==generation&&droppedCount==1);
    --generation;
}
void HostReceive(){Setup();using namespace aimp;namespace w=director_exposure_wire;
    // A client report, encoded as the client would.
    w::Report r;r.stream=77;r.sequence=1;r.pair[0]=0x1C3460B3;r.pair[1]=0x26685B31;r.flags=w::InRange|w::OnScreen|w::RaysClear|w::Seen;r.k=0.2f;r.ageMs=20;r.seenFrames=3;
    uint8_t bytes[w::Bytes];assert(w::Encode(r,bytes,sizeof(bytes))==w::Bytes);
    // Not the host yet: consumed (it is ours) but rejected.
    assert(DirectorExposureReceive(2,bytes,w::Bytes)&&host.rejected==1);
    remote.peerId=2;self=1;const uint64_t admitted[1]{2};DirectorExposureTick(1,admitted,1);assert(host.armed&&!client.armed);
    // From a peer that is not the bound copy: rejected.
    assert(DirectorExposureReceive(3,bytes,w::Bytes)&&host.rejected==2);
    assert(DirectorExposureReceive(2,bytes,w::Bytes)&&host.accepted==1);
    auto e=DirectorExposureLatest(0x1C3460B3,0x26685B31);assert(e.live&&e.fresh&&e.seen&&e.k==0.2f&&e.ageMs==20);
    assert(!DirectorExposureLatest(0x1C3460B3,0x11111111).live);   // another Alien
    // Stale (an older sequence) is dropped; a not-seen report replaces the seen one.
    assert(DirectorExposureReceive(2,bytes,w::Bytes)&&host.stale==1);
    r.sequence=2;r.flags=w::InRange;r.seenFrames=0;w::Encode(r,bytes,sizeof(bytes));DirectorExposureReceive(2,bytes,w::Bytes);
    e=DirectorExposureLatest(0x1C3460B3,0x26685B31);assert(e.live&&!e.seen);
    // Freshness: 330 ms after receipt the 20 ms old frame is past 250 + 100 ms; live for 3 s.
    now+=331;e=DirectorExposureLatest(0x1C3460B3,0x26685B31);assert(e.live&&!e.fresh);
    now+=3000;e=DirectorExposureLatest(0x1C3460B3,0x26685B31);assert(!e.live);
    // Not ours: another magic passes through.
    uint8_t other[w::Bytes]{};assert(!DirectorExposureReceive(2,other,w::Bytes));
    // Malformed DXP1: consumed and counted.
    bytes[4]=9;const auto rejected=host.rejected;assert(DirectorExposureReceive(2,bytes,w::Bytes)&&host.rejected==rejected+1);
    // The session ends: nothing is live.
    DirectorExposureReset();assert(!DirectorExposureLatest(0x1C3460B3,0x26685B31).live);
    const auto json=DirectorExposureJson();assert(json.find("\"role\":\"off\"")!=std::string::npos);
}
}
namespace aimp {
void LogWrite(const char*,const char*,...){}
Config& Config::Get(){static Config config;return config;}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::remote;}
SteamTransport& SteamTransport::Get(){static SteamTransport transport;transport.m_selfId=fixture::self;return transport;}
bool SteamTransport::Send(uint64_t to,const void* data,uint32_t size,P2PSend){
    fixture::sentTo=to;const auto b=static_cast<const uint8_t*>(data);fixture::packets.emplace_back(b,b+size);return true;}
}
DWORD ExposureTestTick(){return fixture::now;}
int main(){fixture::ClientProbe();fixture::HostReceive();
    std::puts("director exposure: client probe order, sticky, shadow release, cadence and host gates passed (native leaves doubled)");}
