// Frame-derived freshness windows (src/net/frame_window.h) and the player
// movement stream that uses them: the real player_wire sender bound/codec and
// Receiver, the real full_player_remote::Inbox and full_player_input::Consumer,
// driven by a timeline of two game loops at different frame rates. Native
// application is not modelled; the twin scenarios prove that.
#include "net/frame_window.h"
#include "net/player_wire.h"
#include "game/full_player_remote_policy.h"
#include <cassert>
#include <cmath>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <crtdbg.h>
using namespace aimp;
namespace fw=aimp::frame_window;
namespace pw=aimp::player_wire;

namespace {
FullPlayerRemoteState Moving(uint32_t sequence,uint32_t captured){
    FullPlayerRemoteState s;s.rootValid=true;s.root[0]=1;
    auto& f=s.input;f.generation=7;f.sequence=sequence;f.capturedMs=captured;f.enabled=1;f.direction=1;f.forward=1;f.magnitude=1;
    f.aim.valid=1;f.aim.direction[2]=1;f.aim.distance=100;
    for(auto& a:f.actions)a=0x10;
    return s;
}
// One sender game loop and one receiver game loop, both on the same ms clock
// (a separate source clock offset proves nothing extra: MapAge is relative).
// Sender: the native update captures early in each frame and Present (where
// Session::Tick sends) ends the frame, as the twin frame cap does. Receiver:
// Present drains the socket at the end of its frame; the copy's native input
// update runs early in the next frame. Returns the number of consumer updates,
// after the first admitted sample, that found the input stale.
struct Result {unsigned sent=0,accepted=0,refused=0,updates=0,stale=0;uint32_t lease=0;};
struct Options {uint32_t senderFrame,receiverFrame,durationMs=12000,stallFrom=0,stallMs=0,jitter=0;bool fixedOldLease=false;};
Result Stream(const Options& o){
    Result r;pw::Receiver receiver;receiver.Begin(8,{72,7});
    pw::Packet ack;ack.kind=pw::Kind::Ack;ack.source={31,7};ack.target={72,7};assert(receiver.Acknowledge(8,ack));
    full_player_remote::Inbox inbox;assert(inbox.Begin(8,31,7));
    fw::Recent senderFrames;uint32_t lastPresent=0,nextInputAt=0,sequence=0,lastSentSequence=0;
    struct Wire{uint32_t arrives;pw::Packet packet;};std::vector<Wire> wire;
    // Sender loop.
    uint32_t frameStart=1000;unsigned frame=0;
    while(frameStart<1000+o.durationMs){
        const uint32_t length=o.senderFrame+(o.jitter&&frame%3==1?o.jitter:0);++frame;
        const bool stalled=o.stallMs&&frameStart>=1000+o.stallFrom&&frameStart<1000+o.stallFrom+o.stallMs;
        if(stalled){frameStart+=length;continue;}           // no update, no Present: a stall
        const uint32_t captured=frameStart+2;const auto state=Moving(++sequence,captured);
        const uint32_t present=frameStart+length-1;
        if(lastPresent)senderFrames.Add(present-lastPresent);lastPresent=present;
        // PlayerChannelTick: the newest capture, if not older than the send bound.
        const auto sendAge=fw::SourceAge(pw::kStateSendFloorMs,senderFrames.Max());
        if((!nextInputAt||int32_t(present-nextInputAt)>=0)&&present-captured<=sendAge&&sequence!=lastSentSequence){
            nextInputAt=present+50;
            pw::Packet p;p.kind=r.sent?pw::Kind::State:pw::Kind::Baseline;p.source={31,7};p.target={72,7};
            p.input=state.input;p.rootValid=true;p.root[0]=1;p.ageMs=uint16_t(present-captured);
            uint8_t bytes[pw::MaxBytes];const auto n=pw::Encode(p,bytes,sizeof(bytes));assert(n==pw::Size(p.kind)); // codec admits the age
            pw::Packet decoded;assert(pw::Decode(bytes,n,decoded));
            wire.push_back({present+1,decoded});++r.sent;lastSentSequence=sequence;
        }
        frameStart+=length;
    }
    // Receiver loop, while the sender's stream lasts.
    size_t next=0;bool admitted=false;frameStart=1000;
    while(next<wire.size()){
        const uint32_t update=frameStart+2,present=frameStart+o.receiverFrame-1;
        if(admitted){++r.updates;if(!inbox.Fresh(7,update))++r.stale;}
        while(next<wire.size()&&wire[next].arrives<=present){
            const auto& p=wire[next++].packet;
            const uint32_t localFrame=o.fixedOldLease?0:o.receiverFrame;
            if(!receiver.Accept(8,p,present,localFrame)){++r.refused;continue;}
            const auto lease=o.fixedOldLease?full_player_input::kMovementLeaseMs:receiver.leaseMs;
            FullPlayerRemoteState s;s.input=p.input;s.rootValid=true;s.root[0]=1;
            assert(inbox.Receive(8,31,7,s,present-receiver.acceptedAge,lease));
            ++r.accepted;admitted=true;r.lease=lease;
        }
        frameStart+=o.receiverFrame;
    }
    return r;
}
}

int main(){
    _set_error_mode(_OUT_TO_STDERR);_CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    // A stream comes out at the rate it is named, although the clock moves in steps of 15.625 ms and is looked at once a frame; what was
    // planned from `now` came out at 26 to 32 a second for 40.
    for(const double frame:{5.0,1000./144,1000./60,1000./30})for(const uint32_t period:{25u,50u})for(const uint32_t base:{1000u,0xFFFFF000u}){
        unsigned even=0,old=0;uint32_t due=base,dueOld=base,last=base;uint32_t least=UINT32_MAX;
        for(double t=0;t<60000;t+=frame){const uint32_t now=base+uint32_t(std::floor(t/15.625)*15.625);
            if(int32_t(now-due)>=0){if(even)least=(std::min)(least,now-last);last=now;++even;due=fw::NextDue(due,now,period);}
            if(int32_t(now-dueOld)>=0){++old;dueOld=now+period;}}
        const double want=(std::min)(60000./period,60000./frame);
        assert(even>want*.97&&even<want*1.03&&even>=old&&least>0);
        if(frame<20&&period==25)assert(old<want*.85);}
    assert(fw::NextDue(100,100,25)==125&&fw::NextDue(100,113,25)==125&&fw::NextDue(100,124,25)==136&&fw::NextDue(100,136,25)==148&&fw::NextDue(100,137,25)==162&&fw::NextDue(100,5000,25)==5025);   // a stall is not made up for
    assert(fw::NextDue(0,0x90000000u,25)==0x90000019u&&fw::NextDue(5000,1000,25)==1025);                                                 // no plan yet; a clock set back
    // With a hitch every 97 frames: never two in one step of the clock, never more than one over the rate in any second.
    for(const double hitch:{40.0,60.0,90.0})for(const double tick:{15.625,1.0})for(const double frame:{1000./349,5.0,1000./60})for(const uint32_t period:{25u,50u}){
        std::vector<uint32_t> sent;uint32_t due=1000;unsigned n=0;
        for(double t=0;t<60000;t+=frame+(++n%97?0:hitch)){const uint32_t now=1000+uint32_t(std::floor(t/tick)*tick);if(int32_t(now-due)>=0){sent.push_back(now);due=fw::NextDue(due,now,period);}}
        for(size_t i=1;i<sent.size();++i)assert(sent[i]-sent[i-1]>=period/2);
        for(size_t i=0,j=0;i<sent.size();++i){while(j<sent.size()&&sent[j]-sent[i]<1000)++j;assert(j-i<=1000/period+1);}}
    // Recent: the largest of the last 16 frames; a stall (or zero) is not a frame.
    fw::Recent recent;assert(recent.Max()==0);
    recent.Add(0);recent.Add(fw::kMaxFrameMs+1);assert(recent.count==0);
    recent.Add(125);recent.Add(33);assert(recent.Max()==125);
    for(unsigned i=0;i<15;++i)recent.Add(33);assert(recent.Max()==33); // 125 aged out after 16 frames
    recent.Add(fw::kMaxFrameMs);assert(recent.Max()==fw::kMaxFrameMs);
    recent.Add(500,fw::kSourceAgeMaxMs);assert(recent.Max()==500); // ages have their own limit

    // SourceAge: the historical floor while 1.5 frames fit in it (100 ms: 15+ fps), 1.5 frames below.
    assert(fw::SourceAge(100,0)==100&&fw::SourceAge(100,33)==100&&fw::SourceAge(100,66)==100);
    assert(fw::SourceAge(100,125)==187&&fw::SourceAge(100,200)==300);
    assert(fw::SourceAge(250,125)==250&&fw::SourceAge(250,200)==300);
    assert(fw::SourceAge(100,10000)==fw::kSourceAgeMaxMs);
    // The State codec admits every age a sender may legitimately send.
    assert(pw::kStateMaxAgeMs==fw::kSourceAgeMaxMs&&pw::kStateMaxAgeMs>=fw::SourceAge(pw::kStateSendFloorMs,fw::kMaxFrameMs));

    // Lease: 250 ms at 30 fps on both ends (send cadence 66 ms, age <= a frame).
    assert(fw::Lease(250,66,33,33)==250&&fw::Lease(250,50,16,16)==250&&fw::Lease(250,0,0,0)==250);
    // 8 fps sender: its next sample is a frame later and itself a frame old.
    assert(fw::Lease(250,125,123,33)==381);
    assert(fw::Lease(250,200,198,33)==531);     // 5 fps sender
    assert(fw::Lease(250,125,123,125)==473);    // both at 8 fps
    assert(fw::Lease(250,10000,10000,10000)==fw::kLeaseMaxMs);
    // The first sample of a 5 fps stream: its 197 ms send age proves the frame.
    assert(fw::Lease(250,0,197,33)==527);

    // A request the peer answers (pickup permit): unchanged at 20+ fps, two of
    // our frames and one of the peer's below that.
    assert(fw::RoundTrip(250,33,33)==250&&fw::RoundTrip(250,100,100)==400&&fw::RoundTrip(250,125,33)==383);
    assert(fw::RoundTrip(250,33,200)==366&&fw::RoundTrip(250,10000,10000)==3*fw::kMaxFrameMs+fw::kTransitMs);
    // Peer clock: what the player channel measured of the peer's stream. Host
    // NPC states on a client and answers to our requests share its frame.
    fw::PublishPeer(0,0);assert(fw::PeerFrameMs()==0&&fw::PeerLeaseMs(250)==250);
    fw::PublishPeer(200,197);assert(fw::PeerFrameMs()==200);
    fw::PublishPeer(0,120);assert(fw::PeerFrameMs()==120); // the send age proves the frame
    fw::PublishPeer(0,0);

    // Local frame clock: one observation per Present. Our own frame longer than
    // kMaxFrameMs counts as the longest frame (no cliff back to the 100 ms send
    // bound below 2.5 fps); it ages out after 16 Presents.
    fw::LocalClock clock;clock.Record(1000);assert(clock.frameMs.load()==0);
    clock.Record(1125);clock.Record(1250);assert(clock.frameMs.load()==125);
    clock.Record(3250);assert(clock.frameMs.load()==fw::kMaxFrameMs);
    for(uint32_t t=3375;t<3250+16*125+1;t+=125)clock.Record(t);assert(clock.frameMs.load()==125);
    assert(fw::SourceAge(pw::kStateSendFloorMs,clock.frameMs.load())==187);
    fw::RecordLocalFrame(5000);fw::RecordLocalFrame(5200);assert(fw::LocalFrameMs()==200);
    fw::PublishPeer(125,122);assert(fw::PeerLeaseMs(250)==fw::Lease(250,125,122,200)); // 8 fps host, 5 fps us

    // Reliable traffic over a real path: one lost message, or one queued behind
    // it, arrives one retransmission late. kTransitMs already absorbs what the
    // twins' loopback needs, so ~0 ms RTT leaves every window unchanged.
    assert(fw::RetransmitMs(0)==50&&fw::RetransmitMs(100)==200&&fw::RetransmitMs(250)==425);
    assert(fw::RetransmitMs(60000)==fw::RetransmitMs(fw::kRttMaxMs));
    assert(fw::Reliable(250,0)==250&&fw::Reliable(250,33)==250&&fw::Reliable(250,34)==251);
    assert(fw::Reliable(250,100)==350&&fw::Reliable(250,150)==425&&fw::Reliable(250,250)==575);
    assert(fw::Reliable(531,250)==856); // a 5 fps sender keeps its frame terms on top
    // A request the peer answers: the round trip itself plus one retransmission
    // of either leg (both reliable). Unchanged without a measurement.
    assert(fw::RoundTrip(250,33,33,0)==250&&fw::RoundTrip(250,100,100,0)==400);
    assert(fw::RoundTrip(250,16,16,200)==2*16+16+200+350&&fw::RoundTrip(250,16,16,100)==2*16+16+100+200);
    assert(fw::RoundTrip(250,16,16,25)==250); // 25+87 ms of transit still fits the floor
    // The link probe is answered at the peer's Present and read at ours: the
    // published round trip includes a frame of each, which every window already
    // budgets, so NetRttMs subtracts both (here 200 ms ours, 125 ms the peer's).
    fw::PublishRtt(0);assert(fw::RttMs()==0&&fw::NetRttMs()==0&&fw::ReliableWindowMs(250)==250);
    fw::PublishRtt(300);assert(fw::NetRttMs()==0&&fw::ReliableWindowMs(250)==250);
    fw::PublishRtt(400);assert(fw::NetRttMs()==75&&fw::ReliableWindowMs(250)==fw::Reliable(250,75)&&fw::ReliableWindowMs(250)==312);
    fw::PublishRtt(5000);assert(fw::NetRttMs()==fw::kRttMaxMs);
    fw::PublishPeer(0,0);fw::PublishRtt(0);

    // Receiver admission: a delayed sample at 30 fps is still refused. The
    // lease grows with frame time, never with transit delay.
    {
        pw::Receiver r;r.Begin(8,{72,7});pw::Packet ack;ack.kind=pw::Kind::Ack;ack.source={31,7};ack.target={72,7};assert(r.Acknowledge(8,ack));
        pw::Packet p;p.kind=pw::Kind::Baseline;p.source={31,7};p.target={72,7};p.rootValid=true;p.input=Moving(1,1000).input;
        assert(r.Accept(8,p,1000,33)&&r.leaseMs==250);
        p.kind=pw::Kind::State;p.input.sequence=2;p.input.capturedMs=1066;assert(!r.Accept(8,p,1066+251,33)); // 251 ms in transit
        assert(r.Accept(8,p,1066+250,33));
        // An 8 fps peer: its sample is ~120 ms old when sent and arrives a frame after the last.
        pw::Receiver slow;slow.Begin(8,{72,7});assert(slow.Acknowledge(8,ack));
        auto b=p;b.kind=pw::Kind::Baseline;b.input.sequence=1;b.input.capturedMs=1000;b.ageMs=120;assert(slow.Accept(8,b,1121,33));
        assert(slow.leaseMs==fw::Lease(250,0,120,33)&&slow.acceptedAge==120);
        auto s=p;s.input.sequence=2;s.input.capturedMs=1125;s.ageMs=120;assert(slow.Accept(8,s,1246,33));
        assert(slow.leaseMs==fw::Lease(250,125,120,33)&&slow.peerFrames.Max()==125&&slow.peerAges.Max()==120);
        // A two-second gap in the peer's stream is a stall, not its frame.
        s.input.sequence=3;s.input.capturedMs=3125;assert(slow.Accept(8,s,3246,33));assert(slow.peerFrames.Max()==125);
        // Transit delay still counts against the lease like any other delay.
        s.input.sequence=4;s.input.capturedMs=3250;
        const auto mapped=slow.clockLocal+(3250-slow.clockSource);
        {auto late=slow;assert(!late.Accept(8,s,mapped+slow.leaseMs+1,33));}
        assert(slow.Accept(8,s,mapped+slow.leaseMs,33));
    }

    // Steady streams at the frame rates the twins and slow PCs run at. Every
    // sample is sent (no codec refusal) and accepted, and the peer's copy never
    // sees stale input between samples.
    struct Case{uint32_t sender,receiver;};
    for(const auto c:{Case{33,33},Case{125,33},Case{33,125},Case{125,125},Case{200,33},Case{33,200},Case{200,200},Case{125,200},Case{200,125}}){
        const auto r=Stream({c.sender,c.receiver});
        std::printf("  sender %3u ms, receiver %3u ms: %u sent, %u accepted, %u refused, lease %u ms, %u/%u stale updates\n",
            c.sender,c.receiver,r.sent,r.accepted,r.refused,r.lease,r.stale,r.updates);
        const unsigned expectedSent=12000/(c.sender<50?(c.sender*((50+c.sender-1)/c.sender)):c.sender);
        assert(r.sent+1>=expectedSent&&r.accepted==r.sent&&!r.refused);
        assert(r.updates&&!r.stale);
        assert(r.lease>=250&&r.lease<=fw::kLeaseMaxMs);
        if(c.sender==33&&c.receiver==33)assert(r.lease==250); // unchanged at 30 fps
    }
    // Jittered 8 and 5 fps (every third frame longer): still no stale gap.
    {const auto r=Stream({125,33,12000,0,0,50});assert(r.accepted==r.sent&&!r.refused&&!r.stale);}
    {const auto r=Stream({200,33,12000,0,0,100});assert(r.accepted==r.sent&&!r.refused&&!r.stale);}
    // The old fixed 250 ms lease (had the 100 ms codec bound let an 8 fps sender
    // send at all) leaves no margin at 8 fps: the next sample lands ~248 ms after
    // the last capture, so any jitter goes stale. At 5 fps most updates are stale.
    {const auto r=Stream({125,33,12000,0,0,50,true});assert(r.stale>0);
     std::printf("  old 250 ms lease, jittered 8 fps sender: %u/%u stale updates\n",r.stale,r.updates);}
    {const auto r=Stream({200,33,12000,0,0,0,true});assert(r.stale*2>=r.updates);
     std::printf("  old 250 ms lease, 5 fps sender: %u/%u stale updates\n",r.stale,r.updates);}

    // A stall of the sender: the copy goes neutral one lease after the last
    // sample, and the stall does not lengthen the lease afterwards. (Each 5 fps
    // sample is captured 2 ms into its frame and sent 197 ms later.)
    {
        const auto lease=fw::Lease(250,200,197,33);
        const auto r=Stream({200,33,12000,4000,2000});
        assert(r.accepted==r.sent&&!r.refused&&r.lease==lease);
        assert(r.stale>=(2000-lease)/33-2&&r.stale<=(2000+lease)/33+2);
        std::printf("  2 s stall of a 5 fps sender: %u stale updates (lease %u ms)\n",r.stale,lease);
    }

    // The production consumer neutralizes a duplicate exactly at its lease and
    // never re-applies it; an ordered edge (wider window) starts its grace when applied.
    {
        uint8_t native[0x2950]{};full_player_input::Consumer consumer;auto f=Moving(1,1000).input;f.generation=7;f.lease=3;
        assert(consumer.ApplyNew(native,f,7,1100,true,500,500)&&native[0x294D]==1);
        assert(!consumer.ApplyNew(native,f,7,1500,true,500,500)&&native[0x294D]==1&&consumer.presenting); // inside its 500 ms lease
        assert(!consumer.ApplyNew(native,f,7,1501,true,1000,500)&&native[0x294D]==0&&!consumer.presenting);
        auto edge=f;edge.sequence=2;edge.capturedMs=2000;
        assert(consumer.ApplyNew(native,edge,7,4000,true,3000,500)); // ordered edge, 2 s late
        assert(!consumer.ApplyNew(native,edge,7,4500,true,3000,500)&&consumer.presenting);
        assert(!consumer.ApplyNew(native,edge,7,4501,true,3000,500)&&!consumer.presenting);
    {   // Late samples: the copy stands still with its buttons held, for kStallHoldMs; then it lets go.
        uint8_t in[0x2950]{};aimp::full_player_input::Consumer c;auto aim=f;aim.sequence=1;aim.capturedMs=1000;aim.actions[5]=0x13;
        assert(!c.Stall(in,1000));                                   // nothing accepted yet
        assert(c.ApplyNew(in,aim,7,1050,true,250,250)&&in[5*0x40+0x3C]==0x13&&in[0x294D]==1);
        assert(c.Stall(in,1400)&&in[5*0x40+0x3C]==0x12&&in[0x294D]==0&&c.presenting);   // held, no second press, no walking
        aim.sequence=2;aim.capturedMs=1900;assert(c.ApplyNew(in,aim,7,1920,true,250,250)&&in[0x294D]==1);   // and on
        in[11*0x40+0x3C]=0x12;assert(c.Stall(in,2900)&&in[11*0x40+0x3C]==0x12);   // 1 s after the last sample the trigger goes, the rest later
        assert(c.Stall(in,2901)&&in[11*0x40+0x3C]==0x10&&in[5*0x40+0x3C]==0x12&&c.Stall(in,3500)&&!c.Stall(in,3501));
        assert(!c.ApplyNew(in,aim,7,2901,false,250,250)&&in[5*0x40+0x3C]==0x10&&!c.presenting);
    }
    }
    std::puts("frame window: frame clock, send bound, codec, lease admission, slow-stream freshness, stall expiry and consumer grace PASS");
}
