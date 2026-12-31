#include <windows.h>
#include <algorithm>
DWORD TestPickupTick();
#define GetTickCount TestPickupTick
#include "../src/net/pickup_channel.cpp"
#undef GetTickCount
#include "world_channel_test_stubs.h"
#include <cstdio>
#include <cstring>
namespace {
aimp::PickupNativeSnapshot native;unsigned acknowledgments=0,authorized=0;bool copyFree=true;
void Begin(uint32_t now){world_channel_fixture::endpoint=2;world_channel_fixture::now=now;native={};
    aimp::PickupChannelReset();native={};world_channel_fixture::packets.clear();acknowledgments=0;
    aimp::SteamTransport::Get().Init();const uint64_t peer=1;
    assert(aimp::PickupChannelPrepare(1,&peer,1)&&aimp::PickupChannelGameplayOpen());
    native.pending=true;auto& p=native.request;p.load={1,11,22,3};p.source={202,31};p.target={101,41};
    p.transaction=1;p.sourceMs=now;p.itemKey=123;p.requested=7;p.path=aimp::pickup_catalog::Entries()[0].path;}
void Tick(){const uint64_t peer=1;aimp::PickupChannelTick(1,&peer,1,true);}
aimp::pickup_wire::Packet Sent(unsigned i){aimp::pickup_wire::Packet p;const auto& bytes=world_channel_fixture::packets.at(i);
    assert(aimp::pickup_wire::Decode(bytes.data(),unsigned(bytes.size()),p));return p;}
}
DWORD TestPickupTick(){return world_channel_fixture::now;}
namespace aimp {
void LogWrite(const char*,const char*,...){}
PickupNativeSnapshot PickupNativeRead(){return native;}
bool PickupNativeRetireReady(){return true;}
bool PickupNativeArm(const pickup_wire::LoadKey&,const pickup_wire::Epoch&,const pickup_wire::Epoch&,uint64_t){native.armed=true;return true;}
bool PickupNativeOpen(){native.open=true;return true;}
void PickupNativeClear(){native={};}
bool PickupNativeCheck(const pickup_wire::Packet&,bool,uint64_t,uint32_t& initial){initial=7;return copyFree;}
bool PickupNativeAuthorize(uint64_t,bool allowed){authorized+=allowed;return true;}
bool PickupNativeAcknowledge(uint64_t transaction){assert(native.result&&transaction==native.request.transaction);
    ++acknowledgments;native.result=false;return true;}
}
int main(){using namespace aimp;using namespace world_channel_fixture;
    for(const uint32_t start:{0x80000020u,0xfffffff0u}){
        Begin(start);Tick();assert(packets.size()==1&&Sent(0).kind==pickup_wire::Kind::Request&&!acknowledgments);
        now+=99;Tick();assert(packets.size()==1);++now;Tick();assert(packets.size()==2);
        // Native readback is retained until the actual matching host receipt.
        native.pending=false;native.result=true;native.request.kind=pickup_wire::Kind::Result;
        native.request.granted=3;native.request.remaining=4;now+=100;Tick();
        assert(packets.size()==3&&Sent(2).kind==pickup_wire::Kind::Result&&!acknowledgments);
        auto ack=native.request;ack.kind=pickup_wire::Kind::Ack;uint8_t bytes[pickup_wire::MaxBytes];
        const auto size=pickup_wire::Encode(ack,bytes,sizeof(bytes));assert(size&&PickupChannelReceive(1,bytes,size));
        assert(acknowledgments==1&&PickupChannelRead().granted==3&&!PickupChannelRead().failed);
        Begin(start);native.pending=false;native.result=true;native.request.kind=pickup_wire::Kind::Result;
        native.request.granted=0;native.request.remaining=7;Tick();
        assert(packets.size()==1&&Sent(0).kind==pickup_wire::Kind::Result&&!acknowledgments);
    }
    // Tick zero is a valid reservation anchor, never the inactive sentinel.
    endpoint=1;now=0;native={};PickupChannelReset();native={};packets.clear();SteamTransport::Get().Init();
    const uint64_t client=2;assert(PickupChannelPrepare(1,&client,1)&&PickupChannelGameplayOpen());
    pickup_wire::Packet request;request.load={1,11,22,3};request.source={202,41};request.target={101,31};
    request.transaction=1;request.itemKey=123;request.requested=7;request.path=pickup_catalog::Entries()[0].path;
    uint8_t bytes[pickup_wire::MaxBytes];const auto size=pickup_wire::Encode(request,bytes,sizeof(bytes));
    assert(size&&PickupChannelReceive(client,bytes,size)&&packets.size()==1&&Sent(0).kind==pickup_wire::Kind::Permit);
    // The peer gets kPeerReceiptMs (60 s) to answer; a 30 s stall is not a failure.
    now=5001;PickupChannelTick(1,&client,1,true);assert(!PickupChannelRead().failed);
    now=30001;PickupChannelTick(1,&client,1,true);assert(!PickupChannelRead().failed);
    now=aimp::session_timeouts::kPeerReceiptMs+1;PickupChannelTick(1,&client,1,true);
    assert(PickupChannelRead().failed&&!std::strcmp(PickupChannelRead().reason,"pickup_remote_result_timeout"));
    // [net] pickup_at_once, the friend: asked and taken in one frame; the result goes out with the next one and nothing is waited for.
    PickupChannelConfigure(true);
    for(const uint32_t start:{0x80000020u,0xfffffff0u}){
        authorized=0;Begin(start);Tick();assert(packets.size()==1&&Sent(0).kind==pickup_wire::Kind::Request&&authorized==1);
        now+=16;native.pending=false;native.result=true;native.request.kind=pickup_wire::Kind::Result;native.request.granted=3;native.request.remaining=4;Tick();
        assert(packets.size()==2&&Sent(1).kind==pickup_wire::Kind::Result&&Sent(1).granted==3&&acknowledgments==1&&PickupChannelRead().granted==3);
        now+=16;Tick();assert(packets.size()==2);                                   // the next item, at once
        native.pending=true;native.request.transaction=2;native.request.kind=pickup_wire::Kind::Request;native.request.granted=native.request.remaining=0;native.request.sourceMs=now;Tick();
        assert(packets.size()==3&&Sent(2).transaction==2&&authorized==2);
        // The host's answers come later and change nothing.
        auto late=Sent(0);late.kind=pickup_wire::Kind::Deny;uint8_t raw[pickup_wire::MaxBytes];const auto n=pickup_wire::Encode(late,raw,sizeof(raw));
        const auto rejected=PickupChannelRead().rejected;assert(n&&PickupChannelReceive(1,raw,n)&&PickupChannelRead().rejected==rejected&&!PickupChannelRead().failed);
    }
    // The host: its copy of the friend is held by an animation (the native check says no). The friend's own loot is booked all the same,
    // twice, with a count that is not the host's, and a request without a result keeps nobody waiting.
    endpoint=1;now=1000;native={};copyFree=false;PickupChannelReset();native={};packets.clear();SteamTransport::Get().Init();
    assert(PickupChannelPrepare(1,&client,1)&&PickupChannelGameplayOpen());
    const auto give=[&](pickup_wire::Packet p){uint8_t raw[pickup_wire::MaxBytes];const auto n=pickup_wire::Encode(p,raw,sizeof(raw));assert(n&&PickupChannelReceive(client,raw,n));};
    request.sourceMs=now;request.requested=9;give(request);assert(packets.size()==1&&Sent(0).kind==pickup_wire::Kind::Permit);
    auto took=request;took.kind=pickup_wire::Kind::Result;took.granted=5;took.remaining=4;give(took);assert(packets.size()==2&&Sent(1).kind==pickup_wire::Kind::Ack);
    request.transaction=2;give(request);request.transaction=3;give(request);assert(packets.size()==4&&Sent(3).kind==pickup_wire::Kind::Permit&&Sent(3).transaction==3);
    now+=aimp::session_timeouts::kPeerReceiptMs+1;PickupChannelTick(1,&client,1,true);assert(!PickupChannelRead().failed);
    std::puts("pickup channel: high uptime/wrap request and result retry, exact result acknowledgment PASS");
}
