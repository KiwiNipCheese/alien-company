#include <windows.h>
#include <algorithm>
DWORD TestToolTick();
#define GetTickCount TestToolTick
#include "../src/net/tool_channel.cpp"
#undef GetTickCount
#include "world_channel_test_stubs.h"
#include <cstdio>
#include <cstring>
namespace {
aimp::ToolNativeSnapshot native;
bool nativeBusy=false;unsigned rejected=0,finished=0,submitted=0,cleared=0;
aimp::tool_wire::Packet Source(){aimp::tool_wire::Packet p;const auto a=world_channel_fixture::Player();
    p.load={1,11,22,3};p.source={a.localEpoch,a.generation};p.target={a.peerEpoch,a.peerGeneration};
    p.transaction=1;p.sourceMs=world_channel_fixture::now;p.path=aimp::tool_catalog::Path(0,aimp::tool_catalog::Node::MechanismLock);return p;}
void Begin(uint64_t id,uint32_t now){world_channel_fixture::endpoint=id;world_channel_fixture::now=now;
    native={};aimp::ToolChannelReset();native={};nativeBusy=false;rejected=finished=submitted=cleared=0;
    world_channel_fixture::packets.clear();aimp::SteamTransport::Get().Init();const uint64_t peer=id==1?2:1;
    assert(aimp::ToolChannelPrepare(1,&peer,1)&&aimp::ToolChannelGameplayOpen());}
void Tick(){const uint64_t peer=world_channel_fixture::Player().peer;aimp::ToolChannelTick(1,&peer,1,true);}
aimp::tool_wire::Packet Sent(unsigned index){aimp::tool_wire::Packet p;const auto& bytes=world_channel_fixture::packets.at(index);
    assert(aimp::tool_wire::Decode(bytes.data(),unsigned(bytes.size()),p));return p;}
}
DWORD TestToolTick(){return world_channel_fixture::now;}
namespace aimp {
void LogWrite(const char*,const char*,...){}
ToolNativeSnapshot ToolNativeRead(){return native;}
bool ToolNativeRetireReady(){return true;}
bool ToolNativeArm(const tool_wire::LoadKey&,const tool_wire::Epoch&,const tool_wire::Epoch&,uint64_t){native.armed=true;return true;}
bool ToolNativeOpen(){native.open=true;return true;}
void ToolNativeClear(){++cleared;native.armed=native.open=native.request=native.pending=native.applied=false;}
bool ToolNativeSubmit(const tool_wire::Packet& p,bool check,bool,uint32_t,const char** why){assert(!check);   // a won hack is not judged again
    ++submitted;if(nativeBusy){if(why)*why="busy";return false;}native.commit=p;native.pending=true;return true;}
bool ToolNativeFinish(const tool_wire::Packet& p){assert(native.applied&&tool_wire::Same(p,native.commit));++finished;
    native.applied=native.pending=native.request=false;return true;}
bool recoverNative=false;unsigned dropAnswered=0;
bool ToolNativeReject(const tool_wire::Packet& p,bool* recovered){assert(native.request&&tool_wire::Same(p,native.local));++rejected;
    if(recovered)*recovered=recoverNative;if(recoverNative){native.request=false;native.local={};}else native.failed=true;return true;}
bool ToolNativeDropAnswered(const tool_wire::Packet& p){assert(native.dropped&&tool_wire::Same(p,native.droppedCommit));++dropAnswered;
    native.dropped=false;native.droppedCommit={};return true;}
void ToolNativeConfigure(bool recover){recoverNative=recover;}
std::string ToolNativeStationsJson(){return "\"stations\":[]";}
}
int main(){using namespace aimp;using namespace world_channel_fixture;
    for(const uint32_t start:{0x80000020u,0xfffffff0u}){
        Begin(2,start);native.request=true;native.local=Source();Tick();
        assert(packets.size()==1&&Sent(0).kind==tool_wire::Kind::Request&&!ToolChannelRead().failed);
        now+=49;Tick();assert(packets.size()==1);++now;Tick();assert(packets.size()==2);
        Begin(1,start);native.request=true;native.local=Source();Tick();
        assert(submitted==1&&packets.empty()&&!finished); // Queue is not application.
        native.pending=false;native.applied=true;Tick();
        assert(finished==1&&packets.size()==1&&Sent(0).kind==tool_wire::Kind::Commit);
        now+=99;Tick();assert(packets.size()==1);++now;Tick();assert(packets.size()==2&&finished==1);
    }
    // A completion 251 ms old (one 10 fps frame late) is still admitted.
    Begin(1,1500);native.request=true;native.local=Source();now+=251;Tick();
    assert(!ToolChannelRead().failed&&submitted==1);
    // ... and so is one behind a hitch of any length: it is won.
    Begin(1,1000);native.request=true;native.local=Source();now+=session_timeouts::kOrderedEventMaxAgeMs+1;Tick();
    assert(!ToolChannelRead().failed&&submitted==1&&!rejected);
    // The host's own win while the native side is busy is kept and tried again, and given back only after WinHoldMs.
    Begin(1,2000);native.request=true;native.local=Source();nativeBusy=true;Tick();
    assert(submitted==1&&!ToolChannelRead().failed&&packets.empty());
    now+=WinHoldMs-1;Tick();assert(submitted==2&&!ToolChannelRead().failed&&!rejected);
    now+=1;Tick();assert(ToolChannelRead().failed&&!strcmp(ToolChannelRead().reason,"tool_local_completion_not_applied_in_time")&&rejected==1&&!finished);
    // ---- Recoverable refusals ([net] tool_refusal_recover) ----
    auto Bytes=[](tool_wire::Packet p,tool_wire::Kind kind){p.kind=kind;std::vector<uint8_t> b(tool_wire::MaxBytes);
        const auto n=tool_wire::Encode(p,b.data(),unsigned(b.size()));assert(n);b.resize(n);return b;};
    // Off (default): the host's Reject of the friend's completion still ends the channel.
    ToolChannelConfigure(false,0);
    Begin(2,5000);native.request=true;native.local=Source();Tick();assert(packets.size()==1);
    {auto b=Bytes(native.local,tool_wire::Kind::Reject);assert(ToolChannelReceive(1,b.data(),unsigned(b.size())));}
    assert(ToolChannelRead().failed&&!strcmp(ToolChannelRead().reason,"tool_host_rejected_native_completion")&&rejected==1);
    // On: that one completion is dropped, the channel stays up and later requests still flow.
    ToolChannelConfigure(true,0);
    Begin(2,6000);native.request=true;native.local=Source();Tick();assert(packets.size()==1);
    {auto b=Bytes(native.local,tool_wire::Kind::Reject);assert(ToolChannelReceive(1,b.data(),unsigned(b.size())));}
    assert(!ToolChannelRead().failed&&ToolChannelRead().refused==1&&rejected==1&&!native.request&&!cleared);
    assert(!strcmp(ToolChannelRead().lastRefusal,"host_refused_completion"));
    now+=100;Tick();assert(packets.size()==1);                       // nothing outstanding: no resend
    native.request=true;native.local=Source();native.local.transaction=2;native.local.sourceMs=now;Tick();
    assert(packets.size()==2&&Sent(1).kind==tool_wire::Kind::Request&&Sent(1).transaction==2&&!ToolChannelRead().failed);
    {auto b=Bytes(native.local,tool_wire::Kind::Reject);b[60]^=0x7;  // another transaction: not ours, ignored
        ToolChannelReceive(1,b.data(),unsigned(b.size()));}
    assert(native.request&&ToolChannelRead().refused==1&&!ToolChannelRead().failed);
    // Host, its own completion never applicable: refused after the hold, not fatal.
    Begin(1,7000);native.request=true;native.local=Source();nativeBusy=true;Tick();now+=WinHoldMs;Tick();
    assert(!ToolChannelRead().failed&&ToolChannelRead().refused==1&&rejected==1&&!native.request);
    // The friend's win reaches the host while its copy is held by the hacking animation, or behind a
    // latency peak (the interaction check says no). It counts at once.
    {Begin(1,7500);tool_wire::Packet won=Source();won.source={202,41};won.target={101,31};interactionWindow=0;now+=9000;won.age=9000;
     auto b=Bytes(won,tool_wire::Kind::Request);ToolChannelReceive(2,b.data(),unsigned(b.size()));
     assert(submitted==1&&native.pending&&packets.empty()&&!ToolChannelRead().rejected);interactionWindow=250;
     // Not applicable at this moment: kept through ticks alone (its requests stopped coming), then applied and committed.
     Begin(1,20000);won.sourceMs=now;won.age=0;nativeBusy=true;b=Bytes(won,tool_wire::Kind::Request);ToolChannelReceive(2,b.data(),unsigned(b.size()));
     now+=5000;Tick();assert(submitted==2&&packets.empty()&&!ToolChannelRead().failed);
     nativeBusy=false;now+=1000;Tick();assert(submitted==3&&native.pending);
     native.pending=false;native.applied=true;Tick();assert(finished==1&&packets.size()==1&&Sent(0).kind==tool_wire::Kind::Commit&&Sent(0).transaction==won.transaction);
     // Never applicable: one Reject with its reason after the hold, a late retransmission gets the same, the channel lives.
     Begin(1,60000);won.sourceMs=now;nativeBusy=true;b=Bytes(won,tool_wire::Kind::Request);ToolChannelReceive(2,b.data(),unsigned(b.size()));
     now+=WinHoldMs;Tick();assert(packets.size()==1&&Sent(0).kind==tool_wire::Kind::Reject&&Sent(0).refusal==tool_wire::Refusal::NoTime&&!ToolChannelRead().failed);
     nativeBusy=false;const auto calls=submitted;ToolChannelReceive(2,b.data(),unsigned(b.size()));assert(submitted==calls&&packets.size()==2&&Sent(1).kind==tool_wire::Kind::Reject);
     won.transaction=2;b=Bytes(won,tool_wire::Kind::Request);ToolChannelReceive(2,b.data(),unsigned(b.size()));assert(submitted==calls+1&&native.pending);}
    // Host, a queued commit whose source expired before dispatch (native dropped it): the friend's row gets a
    // Reject and is freed, so the friend's next completion is admitted.
    Begin(1,8000);tool_wire::Packet remoteReq=Source();remoteReq.source={202,41};remoteReq.target={101,31};
    {auto b=Bytes(remoteReq,tool_wire::Kind::Request);assert(ToolChannelReceive(2,b.data(),unsigned(b.size())));}
    assert(submitted==1&&native.pending);
    native.pending=false;native.dropped=true;native.droppedCommit=native.commit;native.commit={};Tick();
    assert(!ToolChannelRead().failed&&dropAnswered==1&&ToolChannelRead().refused==1&&packets.size()==1&&Sent(0).kind==tool_wire::Kind::Reject);
    {auto b=Bytes(remoteReq,tool_wire::Kind::Request);b[60]=2;ToolChannelReceive(2,b.data(),unsigned(b.size()));}
    assert(submitted==2&&!ToolChannelRead().failed);
    // Twin fault [debug] tool_refusals=1: the friend's first completion is refused (and its retransmits), the next admitted.
    ToolChannelConfigure(true,1);
    Begin(1,9000);
    {auto b=Bytes(remoteReq,tool_wire::Kind::Request);ToolChannelReceive(2,b.data(),unsigned(b.size()));ToolChannelReceive(2,b.data(),unsigned(b.size()));}
    assert(!submitted&&ToolChannelRead().twinRefused==1&&packets.size()==2&&Sent(0).kind==tool_wire::Kind::Reject&&Sent(1).kind==tool_wire::Kind::Reject);
    {auto b=Bytes(remoteReq,tool_wire::Kind::Request);b[60]=2;ToolChannelReceive(2,b.data(),unsigned(b.size()));}
    assert(submitted==1&&ToolChannelRead().twinRefused==1&&!ToolChannelRead().failed);
    ToolChannelConfigure(false,0);
    std::puts("tool channel: native receipt ordering, stale local completion, high uptime and timer wrap, recoverable refusals PASS");
}
