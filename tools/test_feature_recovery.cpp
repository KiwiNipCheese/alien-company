// net/feature_recovery.h: when a failed feature stops, waits, comes up again, and what the two machines tell each other.
#include "net/feature_recovery.h"
#include <cassert>
#include <cstdio>
using namespace aimp::feature_recovery;
static void Policy(){
    Machine m;assert(m.phase==Phase::Running&&!m.Resume(0,true)&&!m.WantsSend(0));
    m.Fail(1000,true);assert(m.phase==Phase::Stopped&&m.round==1&&!m.acked&&m.WantsSend(1000)&&m.WaitMs(1000)==500);
    m.Sent(1000);assert(!m.WantsSend(1999)&&m.WantsSend(2000));
    assert(!m.Resume(5000,true));                            // not before the peer confirmed it has reset too
    assert(!m.PeerAck(2)&&m.PeerAck(1)&&!m.PeerAck(1));
    assert(!m.Resume(1499,true)&&!m.Resume(1500,false)&&m.Resume(1500,true)&&m.phase==Phase::Resuming);
    assert(!m.ResumeExpired(1500+kResumeMs)&&m.ResumeExpired(1501+kResumeMs));
    m.Up();assert(m.phase==Phase::Running&&m.recovered==1);m.Up();assert(m.recovered==1);
    // Repeated failures wait longer, never forever; a quiet while makes the next one a first one again.
    uint32_t now=10000;const uint32_t waits[]={2000,8000,30000,60000,60000,60000};
    for(auto w:waits){m.Fail(now,false);assert(m.WaitMs(now)==w&&m.acked);assert(m.Resume(now+w,true));m.Up();now+=w+1;}
    m.Fail(now+kQuietMs+1,false);assert(m.failures==1&&m.WaitMs(now+kQuietMs+1)==500);
}
static void Peer(){
    Machine m;assert(m.PeerReset(100,1,2000)&&m.phase==Phase::Stopped&&m.WaitMs(100)==2000);   // it was up: reset it
    assert(!m.PeerReset(150,1,2000)&&m.peerTotal==1);                                           // the same request again
    assert(m.Resume(2100,true));assert(m.PeerReset(2200,2,500));                                // while coming up: once more
    // Both fail at once: each resets its own half, neither resets twice, the longer wait counts.
    Machine a,b;a.Fail(1000,true);b.Fail(1000,true);b.Fail(1001,true);
    assert(!a.PeerReset(1010,b.round,b.WaitMs(1010))&&a.WaitMs(1010)==1991&&!b.PeerReset(1010,a.round,a.WaitMs(1010)));
    assert(!a.Resume(3001,true)&&a.PeerAck(a.round)&&a.Resume(3001,true));
    Machine c;assert(c.PeerReset(0,1,0xFFFFFFFFu)&&c.WaitMs(0)==60000);                          // a wait is bounded
    // Across the clock's wrap.
    Machine w;w.Fail(0xFFFFFF00u,false);assert(!w.Resume(0xFFFFFFFFu,true)&&w.Resume(0xFFFFFF00u+500,true));
}
static void Wire(){
    uint8_t b[MaxBytes];Packet p;p.kind=Kind::Reset;p.feature=Feature::Hiding;p.key=0x1122334455667788ull;p.round=3;p.waitMs=500;p.reason="hiding_native_flag_readback_failed";
    const auto n=Encode(p,b,sizeof(b));assert(n==Header+p.reason.size());Packet q;
    assert(Decode(b,n,q)&&q.kind==p.kind&&q.feature==p.feature&&q.key==p.key&&q.round==3&&q.waitMs==500&&q.reason==p.reason);
    assert(!Decode(b,n-1,q)&&!Decode(b,n+1,q));b[7]=1;assert(!Decode(b,n,q));b[7]=0;b[Header]='"';assert(Decode(b,n,q)&&q.reason[0]=='_');
    b[5]=uint8_t(Feature::Thrown);assert(!Decode(b,n,q));                                        // not a shared one
    Packet s;s.kind=Kind::Stopping;s.reason=std::string(400,'x')+"\"";const auto k=Encode(s,b,sizeof(b));assert(k==MaxBytes&&Decode(b,k,q)&&q.reason.size()==MaxReason);
    s.round=1;assert(!Encode(s,b,sizeof(b)));assert(Clean(nullptr).empty()&&Clean("a b\"c")=="a_b_c");
    for(unsigned i=1;i<=kFeatures;++i)assert(Parse(Name(Feature(i)))==Feature(i));assert(!uint8_t(Parse("none"))&&!uint8_t(Parse("x")));
    assert(Shared(Feature::Npc)&&!Shared(Feature::Alien)&&!Shared(Feature(0)));
}
int main(){Policy();Peer();Wire();std::puts("feature recovery PASS: stop, wait, resume, both at once, FRS1");return 0;}