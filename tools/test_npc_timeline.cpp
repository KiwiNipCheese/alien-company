#include "net/npc_timeline.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <deque>
using namespace aimp;
npc_position::State Frame(uint32_t tick,float x,uint32_t seq){
    npc_position::State s;s.epoch={1,2,3,4};s.incarnation=5;s.path.count=2;s.path.ids={0x4AF05BFE,6};
    s.sampleTimeMs=tick;s.root[0]=s.physics[0]=x;s.sequence=seq;s.health=100;return s;
}
// Two PCs: a host NPC sampled at 20 Hz by a clock running ppm faster (+) or
// slower (-) than the client's, over a path whose one-way delay is 30 ms, plus
// changeMs from changeAtS on (a route change), plus 0..jitter ms. The client
// reads the presentation target At(now,100) every 16 ms frame, as
// npc_replica_native does. stale: frames after fromS whose target was not
// interpolated between two samples (the replica extrapolates or holds).
struct Run {unsigned frames=0,stale=0;bool monotonic=true;npc_timeline::Clock clock;};
Run Simulate(double ppm,double seconds,double changeAtS=-1,double changeMs=0,uint32_t jitter=0,double fromS=0){
    Run r;npc_timeline::Buffer buffer;const npc_position::Epoch epoch{1,2,3,4};
    struct Flight{double at;npc_position::State s;};std::deque<Flight> wire;
    uint32_t seq=0,lastTarget=0,noise=12345;bool targeted=false;double next=0;
    for(double t=0;t<=seconds*1000;t+=16){
        for(;next<=t;next+=50){
            const auto tick=uint32_t(1000+std::llround(next*(1+ppm*1e-6)));
            noise=noise*1664525u+1013904223u;
            const double delay=30+(changeAtS>=0&&next>=changeAtS*1000?changeMs:0)+(jitter?(noise>>8)%(jitter+1):0);
            wire.push_back({next+delay,Frame(tick,float(std::fabs(std::fmod(next*0.002,100.0)-50.0)),++seq)});
        }
        while(!wire.empty()&&wire.front().at<=t){
            const auto& f=wire.front();if(r.clock.Observe(f.s.epoch,f.s.sampleTimeMs,uint32_t(50000+t)))buffer.Push(f.s);wire.pop_front();
        }
        if(!r.clock.ready)continue;
        const auto target=r.clock.At(uint32_t(50000+t),100);
        if(targeted&&int32_t(target-lastTarget)<0)r.monotonic=false;
        lastTarget=target;targeted=true;
        if(t<fromS*1000)continue;
        const auto sample=buffer.At(target);++r.frames;if(!sample.valid||!sample.interpolated)++r.stale;
    }
    return r;
}
void DriftAndRouteChanges(){
    // Crystal drift: a host clock 50/100 ppm slower than the client's. Without
    // the windowed re-anchor the target ran 90/180 ms ahead after 30 min, past
    // every sample (stutter after 17/9 min). Now it tracks the drift
    // in ~1 ms slews and playback never runs backwards.
    for(double ppm:{-50.0,-100.0}){
        const auto r=Simulate(ppm,1800,-1,0,20,1740);
        std::printf("  host clock %+.0f ppm, 30 min: %u/%u stale frames in the last minute, %u slews (%u ms)\n",
            ppm,r.stale,r.frames,r.clock.slews,r.clock.slewedMs);
        // The drift (ppm x 1800 s) less the deadband is the floor of the total;
        // jitter may add a few ms, taken back by the next earlier arrival.
        assert(r.monotonic&&r.stale*20<r.frames&&!r.clock.jumps&&r.clock.slewedMs>=uint32_t(-ppm*1.8*0.8));
    }
    // A faster host clock re-anchors forward by itself (jitter beyond the
    // deadband may still slew now and then; the next earlier arrival takes it back).
    {const auto r=Simulate(+100,600,-1,0,20,540);assert(r.monotonic&&r.stale*20<r.frames);
     const auto still=Simulate(+100,600,-1,0,0,540);assert(still.monotonic&&!still.stale&&!still.clock.slewedMs);}
    // A route change (direct P2P -> Steam relay): +80 ms at 60 s. Within two
    // windows the clock has slewed the 80 ms less its 10 ms deadband, at 3/4
    // playback speed (never backwards), and interpolation is back for good.
    {const auto r=Simulate(0,120,60,80,0,66);
     std::printf("  +80 ms route change: %u/%u stale frames from 6 s after it, %u slews (%u ms)\n",r.stale,r.frames,r.clock.slews,r.clock.slewedMs);
     assert(r.monotonic&&!r.stale&&r.clock.slews==1&&r.clock.slewedMs==80-npc_timeline::Clock::DeadbandMs);}
    {const auto r=Simulate(0,120,60,400,20,70);assert(r.monotonic&&r.stale*20<r.frames&&r.clock.slewedMs>=370);}
    // And back (relay -> direct, -80 ms): an earlier arrival re-anchors at once.
    {npc_timeline::Clock c;const npc_position::Epoch e{1,2,3,4};uint32_t now=10000,tick=500;
     assert(c.Observe(e,tick,now));for(unsigned i=0;i<60;++i){now+=50;tick+=50;c.Observe(e,tick,now+80);}
     assert(c.slewedMs==70&&!c.slewRemaining);const auto before=c.At(now+80,0);
     now+=50;tick+=50;assert(c.Observe(e,tick,now)&&c.At(now,0)==tick&&!c.slewRemaining&&int32_t(c.At(now,0)-before)>0);}
    // Protections. One late outlier per window never moves the clock: the
    // window's least delayed arrival decides.
    {npc_timeline::Clock c;const npc_position::Epoch e{1,2,3,4};uint32_t now=10000,tick=500;assert(c.Observe(e,tick,now));
     for(unsigned i=1;i<=400;++i){now+=50;tick+=50;c.Observe(e,tick,i%20==0?now+500:now);}
     assert(!c.slews&&!c.slewedMs&&c.At(now,0)==tick);}
    // A window needs WindowSamples arrivals: nine late ones over 10 s decide nothing.
    {npc_timeline::Clock c;const npc_position::Epoch e{1,2,3,4};uint32_t now=10000,tick=500;assert(c.Observe(e,tick,now));
     for(unsigned i=0;i<9;++i){now+=1100;tick+=1100;c.Observe(e,tick,now+60);}assert(!c.slews);
     now+=1100;tick+=1100;c.Observe(e,tick,now+60);assert(c.slews==1&&c.slewRemaining==50); // 60 late, 10 ms deadband
     // The slew pays 1 ms per 4 ms of local time; At() follows it exactly and
     // folding the paid part into the anchor (the next arrival) changes nothing.
     assert(c.At(now+60,0)==tick+60&&c.At(now+100,0)==tick+90);
     c.Observe(e,tick+40,now+100);assert(c.slewRemaining==40&&c.slewedMs==10&&c.At(now+100,0)==tick+90);
     assert(c.At(now+100+200,0)==tick+90+200-40&&c.At(now+100+400,0)==tick+90+400-40);}
    // Lateness within the deadband is left alone.
    {npc_timeline::Clock c;const npc_position::Epoch e{1,2,3,4};uint32_t now=10000,tick=500;assert(c.Observe(e,tick,now));
     for(unsigned i=0;i<200;++i){now+=50;tick+=50;c.Observe(e,tick,now+npc_timeline::Clock::DeadbandMs);}assert(!c.slews);}
    // A refused far-ahead arrival never counts, and a confirmed jump drops a pending slew.
    {npc_timeline::Clock c;const npc_position::Epoch e{1,2,3,4};uint32_t now=10000,tick=500;assert(c.Observe(e,tick,now));
     for(unsigned i=0;i<45;++i){now+=50;tick+=50;c.Observe(e,tick,now+100);}assert(c.slewRemaining==40&&c.slewedMs==50);
     assert(!c.Observe(e,tick+5000,now+110)&&!c.Observe(e,tick+5020,now+130)&&!c.Observe(e,tick+5050,now+160));
     assert(c.Observe(e,tick+5100,now+210)&&c.jumps==1&&!c.slewRemaining&&c.At(now+210,0)==tick+5100);}
    // A new epoch starts a fresh clock but keeps the diagnostics.
    {npc_timeline::Clock c;const npc_position::Epoch e{1,2,3,4};uint32_t now=10000,tick=500;assert(c.Observe(e,tick,now));
     for(unsigned i=0;i<60;++i){now+=50;tick+=50;c.Observe(e,tick,now+100);}const auto slews=c.slews;assert(slews);
     auto other=e;other.clientGeneration++;assert(c.Observe(other,7,now)&&c.slews==slews&&!c.slewRemaining&&c.At(now,0)==7);}
}
int main(){
    npc_timeline::Clock clock;auto a=Frame(1000,0,1),b=Frame(1100,.2f,2);
    assert(clock.Observe(a.epoch,1000,5000));assert(clock.At(5200,100)==1100);
    assert(clock.Observe(a.epoch,1100,5180));assert(clock.At(5200,100)==1100); // 80ms jitter does not drag clock back.
    assert(!clock.Observe(a.epoch,4000,5200));
    // One far-ahead arrival never moves the clock; an inconsistent second one
    // restarts the candidate; the same offset confirmed 3x over >=100 ms
    // re-anchors (the anchor was the late arrival, e.g. a reliable first sample).
    assert(!clock.Observe(a.epoch,4600,5210)&&clock.At(5210,0)==1210&&clock.refused==2&&!clock.jumps);
    assert(!clock.Observe(a.epoch,4620,5230)&&!clock.Observe(a.epoch,4650,5260)&&clock.candidateCount==3&&!clock.jumps);
    assert(clock.Observe(a.epoch,4700,5310)&&clock.jumps==1&&clock.At(5310,0)==4700);
    assert(clock.Observe(a.epoch,4750,5360)&&clock.At(5360,100)==4650);
    // A lone outlier never confirms; its candidate expires after 1 s.
    assert(!clock.Observe(a.epoch,7000,5400)&&clock.Observe(a.epoch,4800,5410));
    assert(!clock.Observe(a.epoch,7010,6500)&&clock.candidateCount==1&&clock.jumps==1);
    // A new epoch restarts the clock at its first arrival.
    auto other=a.epoch;other.clientGeneration++;assert(clock.Observe(other,100,6600)&&clock.At(6600,0)==100);
    npc_timeline::Buffer buffer;assert(buffer.Push(a));assert(buffer.Push(b));
    auto s=buffer.At(1050);assert(s.valid&&s.interpolated&&s.velocityValid&&std::fabs(s.state.root[0]-.1f)<1e-5f&&std::fabs(s.velocity[0]-2)<1e-5f);
    assert(!buffer.Push(b));b.sequence=3;assert(!buffer.Push(b));
    assert(buffer.At(999).state.root[0]==0);assert(buffer.At(1100).valid&&buffer.At(1100).velocityValid);
    s=buffer.At(1150);assert(s.valid&&s.velocityValid&&s.extrapolationMs==50&&std::fabs(s.state.root[0]-.3f)<1e-5f);
    assert(!buffer.At(1201).velocityValid&&buffer.At(1201).state.root[0]==.4f&&buffer.At(1201).extrapolationMs==100);
    assert(buffer.At(1250).state.root[0]==buffer.At(1200).state.root[0]);
    assert(!buffer.At(1351).valid);
    b=Frame(3100,.3f,4);assert(buffer.Push(b));assert(!buffer.At(2000).valid);assert(buffer.At(3100).valid);
    b.incarnation++;assert(buffer.Push(b));assert(buffer.At(3100).state.incarnation==b.incarnation);
    buffer.Clear();a=Frame(0xfffffff0,0,1);b=Frame(84,.1f,2);assert(buffer.Push(a)&&buffer.Push(b));
    assert(std::fabs(buffer.At(34).state.root[0]-.05f)<1e-5f);
    buffer.Clear();a=Frame(100,0,1);b=Frame(200,0,2);a.yawValid=b.yawValid=true;a.yaw=3.1f;b.yaw=-3.1f;
    assert(buffer.Push(a)&&buffer.Push(b));s=buffer.At(150);assert(std::fabs(s.state.yaw)>3.14f);
    b=Frame(300,0,3);assert(buffer.Push(b));assert(!buffer.At(250).state.yawValid&&buffer.At(250).state.yaw==0);
    for(unsigned i=4;i<100;++i)assert(buffer.Push(Frame(i*100,float(i)/100,i)));
    assert(buffer.At(9850).valid);
    // A sprinting Alien (8 m/s, 50 ms samples): the default 4 m/s bound drops the
    // segment's velocity (the replica then has feedback alone); the species bound
    // the replica drive passes (npc_kind::AlienDrive.maxSampleSpeed 12) keeps it,
    // for interpolation and for the bounded extrapolation past the newest sample.
    buffer.Clear();a=Frame(1000,0,1);b=Frame(1050,.4f,2);assert(buffer.Push(a)&&buffer.Push(b));
    s=buffer.At(1025);assert(s.valid&&s.interpolated&&!s.velocityValid&&std::fabs(s.state.root[0]-.2f)<1e-5f);
    s=buffer.At(1025,12.f,3.f);assert(s.valid&&s.velocityValid&&std::fabs(s.velocity[0]-8)<1e-3f);
    s=buffer.At(1100);assert(s.valid&&!s.velocityValid&&s.state.root[0]==.4f);   // frozen at the newest root
    s=buffer.At(1100,12.f,3.f);assert(s.valid&&s.velocityValid&&s.extrapolationMs==50&&std::fabs(s.state.root[0]-.8f)<1e-4f);
    // A real discontinuity (a vent drop, 30 m/s) stays invalid under the species bound.
    b=Frame(1100,2.0f,3);assert(buffer.Push(b));assert(!buffer.At(1075,12.f,3.f).velocityValid);
    // Set down 58 m away: it was never in between, so the old place holds until the new one's time.
    buffer.Clear();a=Frame(1000,0,1);b=Frame(1050,58.f,2);assert(buffer.Push(a)&&buffer.Push(b)&&buffer.Push(Frame(1100,58.f,3)));
    s=buffer.At(1040);assert(s.valid&&!s.interpolated&&!s.velocityValid&&s.state.root[0]==0);
    s=buffer.At(1060,12.f,3.f);assert(s.valid&&s.state.root[0]==58.f);
    DriftAndRouteChanges();
    std::puts("NPC timeline: shared clock, jitter, interpolation, yaw wrap, gap, lifetime, capacity, species speed bound, drift, route change and slew protection checks PASS");
}
