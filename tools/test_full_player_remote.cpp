#include "game/full_player_remote_policy.h"
#include "game/world_animation.h"
#include "game/copy_held.h"
#include "game/copy_hands.h"
#include "game/npc_paired_descriptor.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <utility>
#include <vector>
using namespace aimp;
using namespace aimp::full_player_remote;

FullPlayerRemoteState State(uint32_t sequence){
    FullPlayerRemoteState s;s.rootValid=true;s.root[0]=2;
    s.input.sequence=sequence;s.input.generation=99;s.input.lease=999;s.input.capturedMs=300000;
    s.input.enabled=1;s.input.aim.valid=1;s.input.aim.direction[2]=1;s.input.aim.distance=100;s.input.direction=1;s.input.forward=1;s.input.magnitude=1;
    return s;
}
static void AWayThatCrossesItself(){
    using namespace aimp::full_player_remote;
    Trail t;float at[3]{0,1,0};                      // from side to side over the same 2.4 m, a little further on every time
    const auto go=[&](float x0,float x1,float z){for(int i=0;i<=24;++i){at[0]=x0+(x1-x0)*i/24;at[2]=z;t.Add(3,at,false);}};
    go(0,2.4f,0);go(2.4f,0,.1f);go(0,2.4f,.2f);      // the head at x=2.4 on the third pass
    float c[3]{1.9f,1,.02f};auto p=t.Find(c);        // 0.5 m late and 0.18 m beside: 2 cm from the first pass, 5 m ago
    assert(p.behind<.6f&&p.off<.25f);
    float lag[3]{.6f,1,.2f};p=t.Find(lag);assert(std::abs(p.behind-1.8f)<.05f&&p.off<.02f);   // truly late: still said so
    // Its owner went 1.7 m to the side and back, .7 m further on: 3.4 m of way, .8 m apart.
    Trail u;for(int i=0;i<=17;++i){float q[3]{i*.1f,1,0};u.Add(3,q,false);}for(int i=1;i<=7;++i){float q[3]{1.7f,1,i*.1f};u.Add(3,q,false);}
    for(int i=1;i<=13;++i){float q[3]{1.7f-i*.1f,1,.7f};u.Add(3,q,false);}
    const float near[3]{0,1,0};p=u.Find(near);assert(p.behind>3&&p.off<.05f&&Wrong(p,Distance(near,u.head),0)==Why::No&&Wrong(p,2.6f,0)==Why::Behind);
    const auto was=[](float apart,float off,float behind,bool joined){Trail::Place w{true,off,behind};w.joined=joined;return Wrong(w,apart,0);};   // sprint_ways
    assert(was(.80f,.07f,3.25f,true)==Why::No&&was(.80f,.01f,3.74f,true)==Why::No&&was(1.13f,.01f,5.90f,true)==Why::No&&was(1.55f,.05f,3.02f,true)==Why::No&&was(.80f,.07f,3.25f,false)==Why::Behind);
}
static void HoldsAgainAfterACorrection(){
    using aimp::full_player_remote::HoldsAgain;const uint64_t all=~0ull;
    for(unsigned i=0;i<41;++i)assert(HoldsAgain(i,0x12,0x10,0,7,7,aimp::full_player_remote::kHoldsAgain)==(i==8||i==10||i==37));  // sprint and aim, never the trigger
    assert(HoldsAgain(3,0x12,0x10,0,7,7,all));       // its owner still holds it, the correction let go of it
    assert(!HoldsAgain(3,0x12,0x10,1,7,7,all));      // an edge is still to come
    assert(!HoldsAgain(3,0x12,0x10,0,7,8,all));      // the sample knows an edge this machine has not seen: its press comes by itself
    assert(!HoldsAgain(3,0x12,0x12,0,7,7,all));      // held already
    using aimp::full_player_remote::kTrackerSlot;using aimp::full_player_remote::kTrackerAgain;   // held up through a correction ([spawn] remote_hand)
    assert(kTrackerSlot==(0x73C-0x3C)/0x40&&HoldsAgain(kTrackerSlot,0x12,0x10,0,7,7,aimp::full_player_remote::kHoldsAgain|kTrackerAgain)&&
        !HoldsAgain(kTrackerSlot,0x10,0x10,0,7,7,kTrackerAgain)&&!HoldsAgain(kTrackerSlot,0x12,0x10,1,7,7,kTrackerAgain));
    assert(!HoldsAgain(3,0x10,0x10,0,7,7,all)&&!HoldsAgain(15,0x12,0x10,0,7,7,all)&&!HoldsAgain(3,0x12,0x10,0,7,7,1));
}
static void ASprinterIsTurnedNotItsStick(){
    using namespace aimp::full_player_remote;
    for(float heading:{0.f,1.f,-2.5f})for(float to:{.1f,.7f,-1.2f,2.8f}){
        float l=.8f*std::sin(to),f=.8f*std::cos(to);const float s=std::sin(heading),c=std::cos(heading),x=l*c+f*s,z=-l*s+f*c;   // Follow's stick, in the world
        const float turn=TurnInstead(l,f,.1f,.9f);
        assert(std::abs(l/f-.1f/.9f)<1e-4f&&f>0&&std::abs(std::sqrt(l*l+f*f)-.8f)<1e-4f);                              // its owner's stick, Follow's speed
        const float s2=std::sin(heading+turn),c2=std::cos(heading+turn);assert(std::abs(l*c2+f*s2-x)<1e-3f&&std::abs(-l*s2+f*c2-z)<1e-3f);}
    float l=0,f=0;assert(TurnInstead(l,f,0,1)==0);l=.5f;f=.5f;assert(TurnInstead(l,f,0,0)==0&&l==.5f);
}
static void LetsGoAfterRetiredEdges(){
    using aimp::full_player_remote::LetsGo;
    assert(LetsGo(0,9,7,9));        // 8 and 9 were too old to apply
    assert(!LetsGo(1,9,7,9));       // another edge is still to come
    assert(!LetsGo(0,9,10,10));     // applied past them: the copy holds what its owner does
    assert(!LetsGo(0,9,7,11));      // the sample knows edges this machine has not seen
    assert(!LetsGo(0,0,0,0));
}
static void RestingCopyIsPlacedOnce(){
    float spot[3]{1,2,3},near[3]{1.04f,2,3},moved[3]{1.2f,2,3};
    FullPlayerRemoteState s=State(1);assert(!AtRest(s.input));      // walking
    s.input.forward=s.input.magnitude=s.input.lateral=0;for(auto& a:s.input.actions)a=0x10;assert(AtRest(s.input));
    s.input.actions[15]=0;assert(AtRest(s.input));                  // the paired channel's slot
    s.input.actions[9]=0x11;assert(!AtRest(s.input));s.input.actions[9]=0x10; // holds a button: a correction would let go
    s.input.peek=s.input.kCrouched;assert(AtRest(s.input));s.input.peek|=s.input.kNoRoom;assert(AtRest(s.input));s.input.peek=s.input.kCrouched|s.input.kInVent;assert(!AtRest(s.input));
    s.input.peek=1;assert(!AtRest(s.input));s.input.peek=0;s.input.enabled=0;assert(!AtRest(s.input));
    {Lasting x;for(unsigned i=0;i<200;++i)assert(!x.Step(true,1000+i*7));   // 1.4 s at 144 fps: nothing yet
     assert(x.Step(true,1000+kLastingMs));assert(!x.Step(false,9000)&&!x.Step(true,9007));
     Lasting y;assert(!y.Step(true,100)&&!y.Step(true,100+3*kLastingMs));}   // one long stall: two steps are no evidence
    assert(CorrectionPauseMs(0)==1000&&CorrectionPauseMs(1)==3000&&CorrectionPauseMs(3)==3000&&CorrectionPauseMs(9)==10000);
    {RelocationLease d;float at[3]={1,2,3};assert(d.Grant(RelocationLease::Cause::Owner,20,1000));d.Applied(at);assert(d.BeginRecovery(1500));
     d.Drop(2000);assert(!d.Live(2000)&&d.expired==1&&!d.hasOrigin&&!d.Grant(RelocationLease::Cause::Owner,20,3000)&&
         d.Grant(RelocationLease::Cause::Owner,20,2000+kRelocationCooldownMs));}
    RestDrift r;assert(!r.Due(9,5000));
    r.Step(spot,true,1000);assert(!r.Due(.7f,1000+kRestMs-1)&&r.Due(.7f,1000+kRestMs)&&!r.Due(kRestDriftM,9000));
    r.Step(near,true,1500);assert(r.Due(.7f,1000+kRestMs));         // breathing is not moving
    r.Spend();r.Step(spot,true,9000);assert(!r.Due(.7f,20000));     // blocked there: once only
    r.Step(moved,true,21000);assert(!r.Due(.7f,21001)&&r.Due(.7f,21000+kRestMs)); // a new spot
    r.Step(moved,false,22000);assert(!r.Due(.7f,30000));
    r.Step(moved,true,0xFFFFFF00u);assert(r.Due(.7f,0xFFFFFF00u+kRestMs));        // clock wrap
}
static void SteersTowardsItsOwner(){
    float owner[3]{0,0,0},copy[3]{0,0,0};float l=0,f=1,m=1;
    assert(!Steer(l,f,m,0,owner,copy)&&l==0&&f==1);                                  // on the path: the owner's stick
    copy[0]=-.5f;assert(Steer(l,f,m,0,owner,copy)&&l>.2f&&f>.9f&&m<=1.0001f&&m>=.99f);  // left of it: a little to the right, no faster than full
    l=0;f=1;m=1;copy[0]=0;copy[2]=.5f;assert(Steer(l,f,m,0,owner,copy)&&std::abs(l)<1e-4f&&f<.8f&&f>=kSteerSlow-1e-4f&&m<.8f);  // ahead of it: slower
    l=0;f=.5f;m=.5f;copy[2]=-.5f;assert(Steer(l,f,m,0,owner,copy)&&f>.55f&&f<=.5f*kSteerFast+1e-4f);          // behind a slow walk: a little faster
    // Looking along +x (yaw 90 degrees), the owner is to the left of the copy (+z): the stick goes left.
    l=0;f=1;m=1;copy[0]=0;copy[2]=-.5f;assert(Steer(l,f,m,1.5707963f,owner,copy)&&l<-.2f&&f>.9f);
    l=0;f=0;m=0;assert(!Steer(l,f,m,0,owner,copy));                                  // the owner stands: RestDrift's job
    l=0;f=1;m=1;copy[2]=-5;assert(!Steer(l,f,m,0,owner,copy));copy[2]=-.5f;copy[1]=2;assert(!Steer(l,f,m,0,owner,copy)&&f==1);
    // It converges: a copy beside a walking owner ends on its path without passing it by much.
    float o[3]{0,0,0},p[3]{.6f,0,0},worst=0;for(int i=0;i<200;++i){l=0;f=1;m=1;Steer(l,f,m,0,o,p);o[2]+=.1f;p[0]+=l*.1f;p[2]+=f*.1f;worst=(std::min)(worst,p[0]);}
    assert(std::abs(p[0]-o[0])<.12f&&worst>-.1f&&std::abs(p[2]-o[2])<.4f);
}
// A partner that left while its copy worked a lever or a keypad (mode 5 for good, its input service asleep).
void DepartedCopyIsReleased(){
    Departure d;bool forced=true;
    assert(d.Due(7,true,true,false,1000,forced)&&!forced);                                   // idle and neutral: at once, the ordinary way
    d.Reset();assert(!d.Due(7,false,false,true,1000,forced)&&!forced&&!d.Due(7,false,false,true,1000+Departure::ScriptedMs-1,forced));
    assert(d.Due(7,false,false,true,1000+Departure::ScriptedMs,forced)&&forced);              // in a script: after a short wait
    assert(d.Due(7,true,true,false,9000,forced)&&!forced);                                    // it came out by itself after all
    d.Reset();assert(!d.Due(7,true,false,false,1000,forced)&&d.Due(7,true,false,false,1000+Departure::ScriptedMs,forced)&&forced);   // never neutral
    d.Reset();assert(!d.Due(7,false,false,false,1000,forced)&&!d.Due(7,false,false,false,1000+Departure::ScriptedMs,forced)&&
        d.Due(7,false,false,false,1000+Departure::LongMs,forced)&&forced);                     // falling or still paired: longer
    d.Reset();d.Due(7,false,false,false,1000,forced);assert(!d.Park(1000+Departure::ParkMs-1)&&d.Park(1000+Departure::ParkMs));
    assert(!d.Due(8,false,false,true,20000,forced)&&!d.Park(20000));                          // another body: its own time
}
// --- its owner's way --------------------------------------------------------
static void ATrailIsTheOwnersWay(){
    Trail t;float at[3]{0,1,0};assert(!t.Find(at).any);
    for(int i=0;i<=20;++i){float p[3]{0,1,i*.1f};t.Add(7,p,false);}                       // 2 m along +z
    for(int i=1;i<=20;++i){float p[3]{i*.1f,1,2};t.Add(7,p,false);}                       // then 2 m along +x
    float c[3]{0,1,1};auto p=t.Find(c);assert(p.any&&p.off<.01f&&std::abs(p.behind-3.f)<.02f);
    float to[3];t.Ahead(p,.5f,to);assert(std::abs(to[0])<.01f&&std::abs(to[2]-1.5f)<.02f);
    t.Ahead(p,1.5f,to);assert(std::abs(to[0]-.5f)<.02f&&std::abs(to[2]-2.f)<.02f);        // round the corner
    t.Ahead(p,99.f,to);assert(std::abs(to[0]-2.f)<.01f);                                  // its end
    float side[3]{1,1,1};p=t.Find(side);assert(std::abs(p.off-1.f)<.02f);                 // a metre off either leg
    float end[3]{2,1,2};p=t.Find(end);assert(p.off<.01f&&p.behind<.01f);
    float beyond[3]{2.4f,1,2};p=t.Find(beyond);assert(std::abs(p.off-.4f)<.02f&&p.behind<.01f);
    float far[3]{50,1,2};t.Add(7,far,true);assert(t.count==1&&t.Find(far).off<.01f);      // a lift: no way leads there
    t.Add(8,at,false);assert(t.count==1&&t.lease==8);                                     // another link
    for(int i=0;i<500;++i){float q[3]{i*.1f,0,0};t.Add(8,q,false);}
    assert(t.count==Trail::kPoints);float early[3]{44.f,0,0};p=t.Find(early);assert(p.off<.01f&&std::abs(p.behind-5.9f)<.02f);
    Trail back;for(int i=0;i<=20;++i){float q[3]{0,0,i*.1f};back.Add(1,q,false);}for(int i=19;i>=5;--i){float q[3]{0,0,i*.1f};back.Add(1,q,false);}
    float turn[3]{0,0,1};p=back.Find(turn);assert(p.behind<.6f);                          // turned round: the later pass
}
static void OnlyACopyOffTheWayIsPlaced(){
    Trail::Place on{true,.1f,1.6f},off{true,.9f,.4f},late{true,.1f,3.4f},none{};
    assert(Wrong(on,1.5f,0)==Why::No);                    // late, but on its way
    assert(Wrong(on,.5f,60000)==Why::No);
    assert(Wrong(on,1.5f,kStoodMs)==Why::Stands);         // its owner waits and it does not come
    assert(Wrong(off,1.f,0)==Why::OffPath&&Wrong(late,3.4f,0)==Why::Behind&&Wrong(none,1.f,0)==Why::OffPath);
    for(unsigned i=0;i<unsigned(Why::Count);++i)assert(WhyName(Why(i))&&*WhyName(Why(i)));
}
static void AfterAnAnimationALateCopyStaysOnItsWay(){
    Trail::Place late{true,.05f,1.2f},off{true,.9f,.4f},gone{true,9.f,0};
    assert(Judge(true,false,true,false,late,1.2f,0)==Why::No);            // the lease of a lever: only late (was put back, every second for 10 s)
    assert(Judge(true,false,true,false,off,1.f,0)==Why::OffPath&&Judge(true,false,true,false,late,1.2f,kStoodMs)==Why::Stands);
    assert(Judge(true,false,false,false,gone,12.f,0)==Why::Moved&&Judge(true,false,false,true,gone,12.f,0)==Why::Moved);   // a lift ride
    assert(Judge(true,true,true,false,late,1.2f,0)==Why::Moved&&Judge(true,true,true,false,late,.5f,0)==Why::No);          // back to its origin
    assert(Judge(false,false,true,true,off,1.f,0)==Why::No&&Judge(false,false,true,false,off,1.f,0)==Why::OffPath);
}
static void StairsAreOneWalk(){
    const float foot[3]{0,0,0},stairs[3]{0,2.f,3.f},over[3]{0,2.f,.5f},floor[3]{0,4.f,6.f},live1[3]{-18.19f,24.15f,39.41f},live1o[3]{-13.23f,25.01f,35.74f};
    assert(CanCorrect(foot,stairs,true)&&!CanCorrect(foot,stairs,false));   // the first placement keeps the flat limit
    assert(!CanCorrect(foot,over,true)&&!CanCorrect(foot,floor,true));      // overhead, or a storey up: never without a reason
    assert(CanCorrect(live1,live1o,true));                                  // seen in play
    float l=0,f=1,m=1;const float copy[3]{.4f,-1.2f,-1.5f};assert(Steer(l,f,m,0,foot,copy)&&l<0);
}
static void ALateCopyGoesRoundTheCorner(){
    Trail t;for(int i=0;i<=20;++i){float p[3]{0,0,i*.1f};t.Add(1,p,false);}for(int i=1;i<=15;++i){float p[3]{i*.1f,0,2};t.Add(1,p,false);}
    // 1.5 m before the corner; its owner looks and walks along +x already.
    float l=0,f=1,m=1;const float copy[3]{0,0,.5f};assert(Follow(l,f,m,1.5707963f,t,copy));
    assert(l<-.95f&&std::abs(f)<.05f&&m<=1.0001f);                          // still along +z: to the left of where it looks
    l=0;f=1;m=1;const float near[3]{1.45f,0,2};assert(!Follow(l,f,m,1.5707963f,t,near)&&f==1);   // there: its owner's stick
    l=0;f=.5f;m=.5f;assert(Follow(l,f,m,1.5707963f,t,copy)&&m>.55f&&m<=.6001f);                  // a slow walk: a fifth faster
    l=0;f=0;m=0;assert(!Follow(l,f,m,0,t,copy)&&l==0&&f==0);
}
static void PastItsOwnerItWaits(){
    Trail t;for(int i=0;i<=20;++i){float p[3]{0,0,i*.1f};t.Add(1,p,false);}
    float copy[3]{0,0,2.1f},l=0,f=1,m=1;Follow(l,f,m,0,t,copy);assert(f>.7f);                 // a step ahead: hardly slower
    l=0;f=1;m=1;copy[2]=2.6f;assert(Follow(l,f,m,0,t,copy)&&f>0&&f<=.11f&&m<=.11f);
    l=0;f=-1;m=1;assert(!Follow(l,f,m,0,t,copy)||f<-.9f);                                    // its owner turns back: towards it at full speed
    copy[2]=2;                                                                             // the stick held, the owner stands: 1 s
    for(int i=0;i<60;++i){l=0;f=1;m=1;Follow(l,f,m,0,t,copy);copy[2]+=f*3.5f*.016f;}
    assert(copy[2]<2.75f);
}
static void ItWalksTheLastStretch(){
    Trail t;for(int i=0;i<=20;++i){float p[3]{0,0,i*.1f};t.Add(1,p,false);}
    WalkIn w;float copy[3]{0,0,1.f};uint32_t now=1000,steps=0;
    for(;now<1000+kRestMs+500;now+=16){float l=0,f=0,m=0;if(!w.Step(l,f,m,0,t,copy,now))continue;++steps;assert(m>.3f&&m<=1&&std::abs(l)<.01f);copy[2]+=f*3.5f*.016f;}
    assert(steps&&copy[2]>1.85f&&copy[2]<2.05f&&w.walks==1&&!w.on);         // arrived, once, and it stays there
    copy[2]=1.2f;float l=0,f=0,m=0;assert(!w.Step(l,f,m,0,t,copy,now));      // pushed away afterwards: RestDrift's job
    l=0;f=1;m=1;assert(!w.Step(l,f,m,0,t,copy,now)&&f==1);                   // its owner walks on
    l=f=m=0;assert(w.Step(l,f,m,0,t,copy,now+10));                           // a new stop
    WalkIn blocked;const float wall[3]{0,0,1.f};uint32_t walked=0;for(now=1000;now<9000;now+=16){l=f=m=0;walked+=blocked.Step(l,f,m,0,t,wall,now)?16:0;}
    assert(walked<=kRestMs+32);                                             // it does not walk against a door for ever
    WalkIn below;const float under[3]{0,-3,1.9f};l=f=m=0;assert(!below.Step(l,f,m,0,t,under,1000));
}
static void ACopyThatRanPastItsOwnersStopWalksBack(){
    Trail t;for(int i=0;i<=20;++i){float p[3]{0,0,i*.1f};t.Add(1,p,false);}
    const auto judge=[&](float x,float y,float z,uint32_t still){const float c[3]{x,y,z};return Wrong(t.Find(c),Distance(c,t.head),still);};
    assert(judge(0,0,2.76f,62)==Why::No&&judge(.2f,0,3.2f,62)==Why::No);        // .76 m past the stop, its owner stands 62 ms
    assert(judge(0,0,2.76f,kStoodMs)==Why::Stands);                             // it did not walk back
    assert(judge(0,0,3.6f,62)==Why::OffPath&&judge(.8f,0,2.3f,62)==Why::OffPath&&judge(.8f,0,1.f,62)==Why::OffPath&&judge(0,.9f,2.3f,62)==Why::OffPath);
    WalkIn w;float copy[3]{0,0,2.76f};for(uint32_t now=1000;now<1000+kRestMs;now+=16){float l=0,f=0,m=0;if(w.Step(l,f,m,0,t,copy,now)){assert(f<0);copy[2]+=f*3.5f*.016f;}}
    assert(std::abs(copy[2]-2.f)<.15f&&w.walks==1);
    Trail stands;const float at[3]{0,0,0},side[3]{.8f,0,0};stands.Add(1,at,false);assert(stands.Find(side).past==0&&Wrong(stands.Find(side),.8f,0)==Why::OffPath);
}
static void AtTheLimitItDoesNotFlicker(){
    // Its owner runs along a wall (a way at 45 degrees) and looks 24 degrees into it; the copy is .30 to .75 m behind on that way.
    Trail t;for(int i=0;i<=20;++i){float q[3]{i*.0707f,1,i*.0707f};t.Add(1,q,false);}
    float last=0,big=0;bool any=false;
    for(float b=.30f;b<.76f;b+=.02f){
        const float copy[3]{t.head[0]-b*.7071f,1,t.head[2]-b*.7071f};float l=0,f=1,m=1;Follow(l,f,m,.7854f+.42f,t,copy);
        const float turn=TurnInstead(l,f,0,1);if(any&&std::abs(turn-last)>big)big=std::abs(turn-last);last=turn;any=true;}
    assert(big<.12f);                                                                 // one step of the way (10 cm); .35 with a hard limit
    assert(std::abs(last+.42f)<.03f);                                                 // truly late: along the way
}
static void AMoverStands(){
    Mover o;float p[3]{};uint32_t now=1000;for(int i=0;i<80;++i,now+=25){p[0]+=.02f;o.Step(p,now,now);}     // .8 m/s: a crouched walk
    assert(o.Still(now)<300&&o.speed>.7f&&o.speed<.9f);
    for(int i=0;i<80;++i,now+=25)o.Step(p,now,now);
    assert(o.Still(now)>1800&&o.speed<.01f);
    Tally t;t.Add(Why::OffPath,1);assert(t.Say(5000)&&!t.Say(5000+kSayMs-1)&&t.unsaid==1&&t.Say(5000+kSayMs)&&t.Of(Why::OffPath)==1);
    assert(!t.Sum(5000)&&!t.Sum(5000+kSumMs-1)&&t.Sum(5000+kSumMs));t.Summed();assert(!t.Sum(5000+2*kSumMs));
}
static void ALadderTakesTheLeaseBack(){
    RelocationLease l;assert(l.Grant(RelocationLease::Cause::Owner,1.3f,1000)&&l.Live(1001));l.Unspent();assert(!l.Live(1002)&&l.expired==1);
    const float root[3]{};assert(l.Grant(RelocationLease::Cause::Owner,1.3f,2000));l.Applied(root);l.Unspent();assert(l.active);   // under way: it is finished
    // Its owner's next rung came while a reset was under way: that reset is over, nobody goes back to the foot, and the next relocation is free at once.
    {RelocationLease o;assert(o.Grant(RelocationLease::Cause::Owner,1.39f,1000));o.Applied(root);o.Overtaken();assert(!o.active&&!o.inFlight&&!o.hasOrigin&&!o.BeginRecovery(4700)&&o.recovered==0);
    assert(!o.CoolingDown(4700)&&o.Grant(RelocationLease::Cause::Owner,5,4700));}
    // On a ladder until its cue ends it: getting on takes 2.6 s, a rest a minute. Seen elsewhere, it is off.
    {const float at[3]={34.85f,1.77f,54.39f},up[3]={34.85f,5.72f,54.39f},off[3]={37.0f,8.f,54.4f};
    assert(StillClimbs(at,at,2660)&&StillClimbs(at,up,70000)&&StillClimbs(at,off,kClimbingMs-1)&&!StillClimbs(at,off,kClimbingMs));}
    // The rest its script plays after each step; none after a way off (D161AE07, 853C53C0), the way on from the top (9BA9A978) or a rest.
    {namespace la=aimp::world_animation;assert(la::RestAfter(0xC1126A4Bu)==la::kRestLeft&&la::RestAfter(0x49B55D80u)==la::kRestRight&&la::RestAfter(0x7B080F53u)==la::kRestLeft&&
        la::RestAfter(0xEE7C3C52u)==la::kRestRight&&la::RestAfter(0x55FE09AEu)==la::kRestLeft);
    assert(!la::RestAfter(0xD161AE07u)&&!la::RestAfter(0x853C53C0u)&&!la::RestAfter(0x9BA9A978u)&&!la::RestAfter(la::kRestLeft)&&la::Rests(la::kRestRight)&&!la::Rests(0x49B55D80u));}
    DesyncWatch w;assert(!w.Step(true,true,false,1000,kDesyncWalkMs)&&w.Step(true,true,false,1000+kDesyncWalkMs,kDesyncWalkMs));
}
// A real link (55 ms round trip, 40 samples a second), a 60 fps game, a sprint round corners: the copy starts 0.9 m
// late. A placement costs it 0.2 s standing. `asBefore`: judged by the newest spot, steered straight at it (0.10.10).
struct Sprint {unsigned placed=0;float worstOff=0,endError=0;};
static Sprint Run(bool asBefore,float speed,uint32_t spikeAt=0,uint32_t spikeMs=0,bool corners=true){
    struct Sample {uint32_t at;float root[3],heading;bool moves;};
    static Sample sent[2000];unsigned made=0,got=0;Sprint r;Trail way,whole;WalkIn walk;Mover owner;
    float o[3]{},c[3]{0,0,-.9f},heading=0;uint32_t stopUntil=0,placedAt=0,last=0;bool any=false;
    {float before[3]{0,0,-.9f};way.Add(1,before,false);}
    const uint32_t kWalks=14000;
    for(uint32_t now=1000;now<1000+kWalks+3000;now+=16){
        const bool moves=now<1000+kWalks;heading=corners&&((now-1000)/1500)%2?1.5707963f:0.f;     // a corner every 1.5 s, or none
        if(moves){o[0]+=std::sin(heading)*speed*.016f;o[2]+=std::cos(heading)*speed*.016f;}
        if(now-last>=25){last=now;auto& s=sent[made++];s.at=now;std::memcpy(s.root,o,12);s.heading=heading;s.moves=moves;}
        while(got<made){const auto& s=sent[got];const bool spike=spikeMs&&s.at>=spikeAt&&s.at<spikeAt+spikeMs;
            if(now<(spike?spikeAt+spikeMs+28:s.at+28))break;
            way.Add(1,s.root,false);owner.Step(s.root,s.at,now);++got;any=true;}
        if(!any)continue;
        const auto& s=sent[got-1];
        const float error=Distance(c,s.root);const auto p=way.Find(c);
        r.worstOff=(std::max)(r.worstOff,p.off);
        if(now<stopUntil)continue;
        const bool wrong=asBefore?error>.75f:Wrong(p,error,owner.Still(now))!=Why::No;
        if(wrong&&now-placedAt>=1000){++r.placed;placedAt=now;stopUntil=now+200;std::memcpy(c,s.root,12);continue;}
        if(now-s.at>250)continue;                                                         // late samples: it stands
        float l=0,f=s.moves?1.f:0.f,m=f;
        if(asBefore)Steer(l,f,m,s.heading,s.root,c);else if(!walk.Step(l,f,m,s.heading,way,c,now))Follow(l,f,m,s.heading,way,c);
        const float sn=std::sin(s.heading),cs=std::cos(s.heading);
        c[0]+=(l*cs+f*sn)*speed*.016f;c[2]+=(-l*sn+f*cs)*speed*.016f;
    }
    r.endError=Distance(c,o);return r;
}
static void ASprintIsNotPutBackEverySecond(){
    for(const float speed:{3.5f,5.f,6.f}){
        const auto before=Run(true,speed),now=Run(false,speed);
        std::printf("sprint %.1f m/s: before %u placements, now %u; furthest off the way %.2f -> %.2f m, end %.2f -> %.2f m\n",speed,before.placed,now.placed,
            before.worstOff,now.worstOff,before.endError,now.endError);
        assert(now.placed==0&&now.worstOff<.35f&&now.endError<.35f);
        const auto spike=Run(false,speed,5000,690),spikeBefore=Run(true,speed,5000,690);                                      // the worst spike seen
        std::printf("  with a 690 ms spike: before %u, now %u; end %.2f m\n",spikeBefore.placed,spike.placed,spike.endError);
        assert(spike.placed<=1&&spike.endError<.35f);
    }
    // Straight on, nothing closes the gap a placement itself makes. Round corners the copy of before caught up by cutting them, which
    // only this open plane allows.
    const auto straight=Run(true,5.f,0,0,false),follows=Run(false,5.f,0,0,false);
    std::printf("straight on, 5 m/s: before %u placements in 14 s, now %u, end %.2f m\n",straight.placed,follows.placed,follows.endError);
    assert(straight.placed>=8&&follows.placed==0&&follows.endError<.35f);
}
// A start for the copy never lands on this machine's own player (the generator crank of ENG_REACTORCORE).
static void AStartForTheCopyStaysOnTheCopy(){
    namespace wa=aimp::world_animation;
    std::map<uintptr_t,uint32_t> m;const uintptr_t local=0x10000,copy=0x90000,at=0x3570;const uint32_t leaf=0xDEA3FE2F,parent=0xB155C9D8;
    const auto word=[&](uintptr_t a)->uint32_t{const auto i=m.find(a);return i==m.end()?0:i->second;};
    m[local+at+0x34]=uint32_t(local);m[copy+at+0x34]=uint32_t(copy);
    // The native start: the command's own player if it carries one, else the actor its message names (130340); a redirect overrules both.
    const auto start=[&](uintptr_t named,uintptr_t carried,uintptr_t redirect){
        const auto processor=redirect?redirect:carried?carried:named;const auto slot=m[processor]?processor+4:processor;
        const auto request=processor+(slot==processor?0x10:0x160);m[slot]=uint32_t(request);
        m[request+0x34]=leaf;m[request+0x38]=parent;m[request+0x3C]=0xBACD9525;m[request+0x40]=1;};
    const auto clear=[&]{for(const auto b:{local,copy})for(const uintptr_t o:{0x0,0x4})m.erase(b+at+o);};
    for(const bool identity:{true,false})for(const bool carries:{true,false})for(const bool busy:{true,false}){
        clear();
        if(busy){m[local+at]=uint32_t(local+at+0x10);m[local+at+0x10+0x34]=0x11111111;m[local+at+0x10+0x38]=0x22222222;}     // the player's own animation
        const auto before=wa::RequestsOf(local,word);
        const auto to=wa::ProcessorForCopy(local,local+at,copy,identity?copy+at:0,word);assert(to==copy+at);
        start(identity?copy+at:local+at,carries?local+at:0,to);
        assert(word(copy+at)&&!wa::Strayed(before,wa::RequestsOf(local,word),leaf,parent));
        assert(word(local+at)==(busy?uint32_t(local+at+0x10):0)&&!word(local+at+4));
    }
    // As it was until 0.10.11: an identity, no redirect. Only a command that carries its own player strays, and only that request is named.
    for(const bool busy:{true,false}){
        clear();if(busy){m[local+at]=uint32_t(local+at+0x10);m[local+at+0x10+0x34]=0x11111111;m[local+at+0x10+0x38]=0x22222222;}
        const auto before=wa::RequestsOf(local,word);start(copy+at,local+at,0);
        assert(wa::Strayed(before,wa::RequestsOf(local,word),leaf,parent)==(busy?local+at+0x160:local+at+0x10));
    }
    // The player's own request, for this very command or for another one, before or at the same moment: never named.
    clear();start(local+at,0,0);auto before=wa::RequestsOf(local,word);assert(!wa::Strayed(before,before,leaf,parent));
    clear();before=wa::RequestsOf(local,word);m[local+at]=uint32_t(local+at+0x10);m[local+at+0x10+0x34]=0x11111111;m[local+at+0x10+0x38]=0x22222222;
    assert(!wa::Strayed(before,wa::RequestsOf(local,word),leaf,parent));
    // An identity that answers another body's processor is not trusted; with nothing left the start is skipped.
    assert(wa::ProcessorForCopy(local,local+at,copy,local+at,word)==copy+at);
    assert(!wa::ProcessorForCopy(local,0,copy,local+at,word)&&!wa::ProcessorForCopy(local,0,copy,0,word));
}
static void TheProcessorIsKnownByItsBody(){
    std::map<uintptr_t,uint32_t> m;const uintptr_t local=0x10000,copy=0x90000,at=0x3570;
    const auto word=[&](uintptr_t a)->uint32_t{const auto i=m.find(a);return i==m.end()?0:i->second;};
    m[local+at+0x34]=uint32_t(local);m[copy+at+0x34]=uint32_t(copy);
    assert(aimp::world_animation::ProcessorOnCopy(local,local+at,copy,word)==copy+at);
    m[local+at]=0x1234;                                                                   // this machine's own player climbs
    assert(aimp::world_animation::ProcessorOnCopy(local,local+at,copy,word)==copy+at);
    assert(!aimp::world_animation::ProcessorOnCopy(local,0,copy,word)&&!aimp::world_animation::ProcessorOnCopy(local,local+0x9000,copy,word));
    m[copy+at+0x34]=0;assert(!aimp::world_animation::ProcessorOnCopy(local,local+at,copy,word));
}
static void HeldInputsAreRetired(){
    HeldInputs h;assert(!h.Retire(5000)&&!h.Retire(7000)&&h.Retire(7001)&&h.Retire(9000));          // the same hold
    h.Free();assert(!h.Retire(9001)&&!h.Retire(11001)&&h.Retire(11002));                             // a new one starts anew
    HeldInputs at0;assert(!at0.Retire(0)&&!at0.Retire(2000)&&at0.Retire(2001));                      // the clock may read 0, or wrap
    HeldInputs wrap;assert(!wrap.Retire(0xFFFFFF00u)&&!wrap.Retire(0xFFFFFF00u+2000)&&wrap.Retire(0xFFFFFF00u+2001));
}
static void AUseThatDoesNotEnd(){
    UseOfItem u;assert(!u.Stuck(0,0)&&!u.Stuck(0,60000));                                             // none
    assert(!u.Stuck(0x1000,60000)&&!u.Stuck(0x1000,64000)&&!u.Stuck(0x1000,65000)&&u.Stuck(0x1000,65001));
    assert(!u.Stuck(0x2000,65002)&&!u.Stuck(0,66000)&&!u.Stuck(0x2000,90000)&&!u.Stuck(0x2000,95000)&&u.Stuck(0x2000,95001));   // each its own time
}
static void AUseItsOwnerHasPutAway(){
    UseOfItem u;assert(!u.Stuck(1,0,true)&&!u.Stuck(1,999,true)&&u.Stuck(1,1000,true)&&u.away);          // nothing in its hand from the start: a second
    u={};assert(!u.Stuck(1,0,false)&&!u.Stuck(1,3700,true)&&!u.Stuck(1,4699,true)&&u.Stuck(1,4700,true)); // a medkit that ends by itself does so first
    u={};assert(!u.Stuck(1,0,true)&&!u.Stuck(1,900,false)&&!u.Stuck(1,1000,true)&&!u.Stuck(1,1999,true)&&u.Stuck(1,2000,true));   // taken out again meanwhile
    u={};assert(!u.Stuck(1,0,true)&&!u.Stuck(2,900,true)&&!u.Stuck(2,1899,true)&&u.Stuck(2,1900,true));   // the next use counts anew
    u={};assert(!u.Stuck(1,0xFFFFFF00u,true)&&u.Stuck(1,0xFFFFFF00u+1000,true));
}
static void BusyHandsLetButtonsGo(){
    BusyHands b;const EdgeKind release{false,true,false},trigger{false,true,true};
    assert(b.Goes(release,1000)&&!b.waits);                                                                // the X of its reload comes up at once
    assert(!b.Goes(trigger,1000)&&!b.Goes(trigger,1249)&&b.Goes(trigger,1250));b.Applied();                // a shot waits for hands that are nearly done, once
    assert(!b.Goes(trigger,5000)&&b.Goes(release,5001)&&b.Goes(trigger,5250));
    b={};assert(!b.Goes(trigger,0xFFFFFFF0u)&&b.Goes(trigger,0xFFFFFFF0u+250));
}
static void BusyHandsAreNoGrab(){
    using namespace aimp::copy_hands;
    const uint32_t base=0xC40000,body=0x2000;std::map<uint32_t,uint32_t> m;const auto word=[&](uint32_t at){const auto i=m.find(at);return i==m.end()?0u:i->second;};
    const auto action=[&](uint32_t slot,uint32_t at,uint32_t kind,uint32_t of){m[body+kActions+4*slot]=at;m[at]=base+kind;m[at+4]=of;};
    const auto busy=[&](bool on){m[body+0x294]=on?0x01000000u:0u;};
    action(0,0x5000,kWalks,body);assert(!Held(base,body,word,true)&&!HandsOnly(base,body,word));
    busy(true);assert(Held(base,body,word,true));                                                         // no reason known: held, as before
    for(const uint32_t kind:{kReload,kUse,kPlace}){action(3,0x6000,kind,body);assert(HandsOnly(base,body,word)&&!Held(base,body,word,true)&&Held(base,body,word,false));}
    action(0,0x5000,kStands,body);assert(!Held(base,body,word,true));
    for(const uint32_t kind:{0xEAE278u,0xEAE690u,0xEADE68u,0xEAE4B8u,0xEADF28u,0xEAE3F8u,0xEAC1C0u,0xEAC280u,0xEADB58u}){   // grabbed, breaking out, struck, falling, dead, in a scene
        action(0,0x5000,kind,body);assert(Held(base,body,word,true));}
    action(0,0x5000,kWalks,body);action(3,0x6000,kReload,0x9000);assert(Held(base,body,word,true));      // somebody else's
    m[body+kActions]=0;action(3,0x6000,kReload,body);assert(Held(base,body,word,true));                  // no legs
    busy(false);assert(!Held(base,body,word,false)&&Running(base,body,word)==Act::Reload);
}
static void AVentCrouchesTheCopyAtOnce(){
    using F=full_player_input::Frame;const uint8_t down=F::kCrouched,vent=F::kCrouched|F::kInVent;
    StanceAsk a;assert(!a.Step(false,vent,0)&&!a.Step(true,down,1000)&&!a.Step(true,down,1699)&&a.Step(true,down,1700));   // a script's crouch: after the presses
    assert(!a.Step(true,down,2399)&&a.Step(true,down,2400)&&!a.Step(false,down,2401));
    StanceAsk v;assert(v.Step(true,vent,5000));                                                        // in a vent: at once,
    assert(!v.Step(true,vent,5001)&&!v.Step(true,vent,5699)&&v.Step(true,vent,5700));                  // but not every frame
    assert(!v.Step(false,vent,5701)&&v.Step(true,vent,5702));                                          // taken: the next one anew
    StanceAsk up;assert(!up.Step(true,F::kInVent,9000)&&!up.Step(true,0,9100)&&up.Step(true,0,9700));  // getting up is never hurried
    StanceAsk l;assert(!l.Step(true,down,0)&&l.Step(true,vent,10));                                    // the flag may come a sample later
}
// Two bodies on one command of the level (a vent's climb, a jack): the queue, the command's callback (12C5C0) and its list of users in small.
// Both requests may name the same actor (no script identity for the copy): only the place an event was posted from tells them apart.
struct FakeCommand {
    struct Posted {uint32_t type,actor;};
    uint32_t request[2][0x54]{},pair[2]={0xBB66ADCCu,0xC26D6F80u};          // [0] the copy's, [1] this player's
    std::vector<Posted> queue;std::vector<uint32_t> users;std::vector<uint32_t> outputs;
    aimp::world_animation::TakenCommand taken;bool muted=false;
    uintptr_t At(unsigned who)const{return reinterpret_cast<uintptr_t>(request[who]);}
    void Start(unsigned who,uint32_t actor){
        if(who&&request[0][0x3C/4]){taken.Take(At(0),pair[0],pair[1]);}if(who)muted=false;else muted=true;
        request[who][0x34/4]=actor;request[who][0x3C/4]=pair[0];request[who][0x40/4]=pair[1];users.push_back(actor);Post(who,0x100001);}
    void Post(unsigned who,uint32_t type){const uint32_t* r=request[who]+0x3C/4;
        if(!taken.Drops(reinterpret_cast<uintptr_t>(r),r,type))queue.push_back({type,request[who][0x34/4]});}
    void Unbind(uint32_t actor){for(size_t i=0;i<users.size();++i)if(users[i]==actor){users.erase(users.begin()+i);return;}}
    void Deliver(){for(const auto& e:queue){if(aimp::world_animation::EndsRequest(e.type))Unbind(e.actor);if(!muted)outputs.push_back(e.type);}queue.clear();}
    void End(unsigned who,bool finished){const auto actor=request[who][0x34/4];if(finished)Post(who,0x100003);else Post(who,0x100049);Post(who,0x100004);request[who][0x3C/4]=0;
        if(!who&&taken.Release())Unbind(actor);}
};
static void TheCopysEndIsNotThisPlayersEnd(){
    using V=std::vector<uint32_t>;const uint32_t local=1;
    for(const uint32_t copy:{1u,2u}){                                         // 1: the copy goes by the own player's identity; 2: by its own
        {FakeCommand c;c.Start(0,copy);c.Deliver();c.Start(1,local);c.Deliver();assert(c.outputs==V{0x100001});           // the copy climbs, this player presses
         c.End(0,true);c.Deliver();assert(c.outputs==V{0x100001}&&c.users==V{local});                                    // the copy is through: nothing is heard, this player still counts
         c.End(1,true);c.Deliver();assert((c.outputs==V{0x100001,0x100003,0x100004})&&c.users.empty());}                 // its own end, once; nobody left on the list
        {FakeCommand c;c.Start(0,copy);c.Deliver();c.Start(1,local);c.End(1,false);c.Deliver();                           // this player lets go first
         c.End(0,true);c.Deliver();assert((c.outputs==V{0x100001,0x100049,0x100004})&&c.users.empty());}                 // the copy's end pulls no lever
        {FakeCommand c;c.Start(0,copy);c.Deliver();c.End(0,true);c.Deliver();assert(c.outputs.empty()&&c.users.empty());  // the copy alone: muted, as before
         c.Start(1,local);c.End(1,true);c.Deliver();assert((c.outputs==V{0x100001,0x100003,0x100004})&&c.users.empty()&&!c.taken.dropped);}
        {FakeCommand c;c.Start(0,copy);c.Start(1,local);c.End(0,false);c.Start(0,copy);assert(!c.taken.request);          // the slot's next request is another one
         c.muted=false;c.queue.clear();c.outputs.clear();c.End(0,true);c.Deliver();assert(c.outputs.size()==2);}
    }
    using namespace aimp::world_animation;
    // The lift shaft: the copy joins the command its owner's partner is already on; only its own two request places are meant.
    assert(PlaysForBoth(0x08842F08u,0x30B2F915u)&&!PlaysForBoth(0x08842F08u,0x30B2F914u)&&!JoinDrops(0,kRequestPlaces[0]+kRequestCommand));
    assert(JoinDrops(0x1000,0x1000+0x3580+0x3C)&&JoinDrops(0x1000,0x1000+0x36D0+0x3C)&&!JoinDrops(0x1000,0x1000+0x3580)&&!JoinDrops(0x1000,0x2000+0x3580+0x3C));
    {BeginAgain b;assert(!b.Due(5,1000));b.Ended(5,16,1000);assert(!b.Due(5,1200)&&!b.Due(6,1400)&&b.Due(5,1400)&&!b.Due(5,1800));      // over at once: once more
     for(unsigned i=1;i<kBeginAgainMost;++i){b.Ended(5,16,2000+1000*i);assert(b.Due(5,2400+1000*i));}b.Ended(5,16,9000);assert(!b.Due(5,9900));      // not for ever
     b.Ended(6,17000,20000);assert(!b.Due(6,20900));}
    TakenCommand t;const uint32_t pair[2]={7,8},other[2]={7,9};t.Take(0,7,8);assert(!t.taken&&!t.Drops(kRequestCommand,pair,0x100004));
    t.Take(0x1000,7,8);t.Take(0x1000,7,8);assert(t.taken==1&&!t.Drops(0x1000,pair,0x100004)&&!t.Drops(0x1150+kRequestCommand,pair,0x100004)&&!t.Drops(0x1000+kRequestCommand,other,0x100004));
    assert(t.Drops(0x1000+kRequestCommand,pair,0x100003)&&!t.ended&&!TakenCommand(t).Release()&&t.Drops(0x1000+kRequestCommand,pair,0x100009)&&t.Release()&&!t.Release());
    assert(EndsRequest(0x100004)&&EndsRequest(0x900004)&&!EndsRequest(4)&&!EndsRequest(0x100049)&&!EndsRequest(0x100094));
    assert(CueWaitMs(kEnterVent,true)==kVentWaitMs&&CueWaitMs(kEnterVent,false)==kCueWaitMs&&CueWaitMs(0xB6A1470Cu,true)==kCueWaitMs);
}
// A hold ends by what the copy's owner does, not only by the word of whoever began it (copy_held.h).
static void AHoldHasAnEndOfItsOwn(){
    using namespace aimp::copy_held;const auto run=[](Watch& w,By by,bool fresh,bool own,bool busy,float metres,unsigned from,unsigned to){
        for(unsigned t=from;t<=to;t+=16)if(const auto e=w.Step(by,fresh,own,busy,metres,t);e!=End::No)return std::pair<End,unsigned>(e,t);
        return std::pair<End,unsigned>(End::No,0u);};
    // A real grab: its victim's action service stands still, no samples. It keeps its time.
    {Watch w;assert(run(w,By::Grab,false,false,false,0,1000,1000+kGrabMs-100).first==End::No);const auto e=run(w,By::Grab,false,false,false,0,1000+kGrabMs-99,60000);
     assert(e.first==End::Long&&e.second<=1000+kGrabMs+32);}
    // The host lets go of a freed friend for every Joe, the heavy one too (npc_paired_native.cpp Joe): both grabs, as measured, end by their own news long
    // before this does (ordinary 5.6 s, 0.89 m apart; heavy 7.0 s, 0.24 m; without a press 1000 health last it 12 s), and a friend that walks off is let go.
    static_assert(aimp::npc_paired_descriptor::Android(2)&&aimp::npc_paired_descriptor::Android(7)&&!aimp::npc_paired_descriptor::Android(1));
    for(const auto& g:{std::pair<unsigned,float>{5600,.89f},std::pair<unsigned,float>{12000,.24f}}){
        Watch w;assert(run(w,By::Grab,false,false,false,g.second,1000,1000+g.first).first==End::No);
        const auto e=run(w,By::Grab,true,true,false,2.0f,1016+g.first,60000);assert(e.first==End::Apart&&e.second<=1016+g.first+kApartMs+32);}
    // Its owner went down there and lies where it was; its samples run again. Not 60 s.
    {Watch w;const auto e=run(w,By::Grab,true,true,false,.3f,1000,60000);assert(e.first==End::Plays&&e.second<=1000+kPlaysMs+32);}
    // Its owner walks off: a second.
    {Watch w;const auto e=run(w,By::Grab,true,true,false,1.6f,1000,60000);assert(e.first==End::Apart&&e.second<=1000+kApartMs+32);
     // Still held: asked again, not every step.
     assert(run(w,By::Grab,true,true,false,1.6f,e.second+16,e.second+kAgainMs-32).first==End::No&&run(w,By::Grab,true,true,false,1.6f,e.second+kAgainMs,e.second+kAgainMs+64).first==End::Apart);
     assert(w.Step(By::Nobody,true,true,false,9,90000)==End::No&&w.For(90001)==0);}
    // How long its owner plays on by itself: nothing in the grab, counted from its first own sample, anew after a gap.
    {Watch w;for(unsigned t=1000;t<5000;t+=16){w.Step(By::Grab,false,false,false,0,t);assert(!w.PlaysFor(t));}
     unsigned t=5000;for(;t<=5300;t+=16)w.Step(By::Grab,true,true,false,.2f,t);
     assert(w.PlaysFor(t-16)>=250&&w.PlaysFor(t-16)<=300);
     for(;t<=6400;t+=16)w.Step(By::Grab,false,false,false,.2f,t);
     assert(!w.PlaysFor(t));w.Step(By::Grab,true,true,false,.2f,t);assert(w.PlaysFor(t)==0);
     w.Step(By::Nobody,true,true,false,0,t+16);assert(!w.PlaysFor(t+16));}
    // Late samples of the moment before the grab are no walk, and a gap begins the time anew.
    // A kill that throws its victim 3.9 m: not while it lasts, and not for ever.
    {assert(Dying(By::Grab,true,0)&&Dying(By::Grab,true,16900)&&!Dying(By::Grab,true,kDyingMs)&&!Dying(By::Grab,false,0)&&!Dying(By::Cupboard,true,0));
     Watch w;unsigned over=0;for(unsigned t=1000;t<30000&&!over;t+=16)if(w.Step(By::Grab,true,false,Dying(By::Grab,true,w.For(t)),3.9f,t)!=End::No)over=t;assert(over>=1000+kDyingMs+kApartMs&&over<1000+kDyingMs+kApartMs+100);}
    {Watch w;assert(run(w,By::Grab,true,true,false,1.6f,1000,1800).first==End::No&&run(w,By::Grab,false,false,false,1.6f,1816,9000).first==End::No);}
    // A cupboard lasts as long as its owner likes. One its owner has left by more than the way out: two seconds.
    {Watch w;assert(run(w,By::Cupboard,false,false,false,0,1000,600000).first==End::No);}
    {Watch w;assert(run(w,By::Cupboard,true,true,false,1.8f,1000,60000).first==End::No);const auto e=run(w,By::Cupboard,true,true,false,4,60016,90000);
     assert(e.first==End::Apart&&e.second<=60016+kApartPlacedMs+32);}
    // An animation: a ladder's owner is ahead of its copy; one that left the lever is not.
    {Watch w;assert(run(w,By::Animation,true,false,true,4,1000,30000).first==End::No);assert(run(w,By::Animation,true,true,false,4,30016,40000).first==End::Apart);}
}
static void AWorldThatStoodStillCatchesUp(){
    DesyncWatch w;assert(!w.Step(true,true,false,1000,kDesyncResumedMs)&&w.Step(true,true,false,1000+kDesyncResumedMs,kDesyncResumedMs));
    static_assert(kDesyncWalkMs<=1000&&kDesyncResumedMs<kDesyncWalkMs);
    Lasting x;for(unsigned i=0;i<20;++i)assert(!x.Step(true,1000+i*1000,kControllerLostMs));assert(x.Step(true,1000+kControllerLostMs,kControllerLostMs));
    // A copy that fell out of the world can be reached from any depth, one far away on the level cannot (461 m).
    const float owner[3]={22.7f,7.f,-53.3f},deep[3]={22.8f,-454.f,-53.4f},high[3]={22.8f,468.f,-53.4f},far_[3]={522.7f,-454.f,-53.3f},lift[3]={22.7f,-6.f,-53.3f};
    assert(Reaches(deep,owner)&&!Reaches(high,owner)&&!Reaches(far_,owner)&&Reaches(lift,owner));
    RelocationLease fall;assert(fall.Grant(RelocationLease::Cause::Owner,461.f,1000)&&fall.Allows(deep,owner,1100)&&!fall.Allows(far_,owner,1100));
    fall.Applied(deep);assert(!fall.BeginRecovery(1200,owner)&&fall.BeginRecovery(1200));          // never put back to where it was falling
    RelocationLease ride;ride.Grant(RelocationLease::Cause::Owner,13.f,1000);ride.Applied(lift);assert(ride.BeginRecovery(1200,owner));   // a lift's floor is a place to stand
    // Frozen by the physics world is not another controller: the same objects, other motions.
    Controller was;was.entry=1;was.wrapper=2;was.physical=3;was.shapes[0]=3;was.shapes[1]=4;was.vtables[0]=0x1013224;was.vtables[1]=0x1013144;Controller frozen=was;
    frozen.vtables[0]=frozen.vtables[1]=0x1012F64;assert(!frozen.Same(was)&&frozen.SameObjects(was)&&was.Same(was));
    Controller other=was;other.shapes[1]=5;assert(!other.SameObjects(was));other=was;other.wrapper=9;assert(!other.SameObjects(was));
    // Another controller: whatever cooled down or was in flight belonged to the old one.
    RelocationLease again;again.Grant(RelocationLease::Cause::Owner,5.f,1000);again.Applied(lift);again.Drop(1100);
    assert(again.CoolingDown(1200)&&!again.Grant(RelocationLease::Cause::Owner,5.f,1200));
    again.Again(461.f,1200);assert(again.Live(1200)&&again.Allows(deep,owner,1200)&&!again.inFlight&&!again.hasOrigin);
}
int main(){AHoldHasAnEndOfItsOwn();AWorldThatStoodStillCatchesUp();TheCopysEndIsNotThisPlayersEnd();AVentCrouchesTheCopyAtOnce();ATrailIsTheOwnersWay();OnlyACopyOffTheWayIsPlaced();AfterAnAnimationALateCopyStaysOnItsWay();ACopyThatRanPastItsOwnersStopWalksBack();AtTheLimitItDoesNotFlicker();StairsAreOneWalk();ALateCopyGoesRoundTheCorner();PastItsOwnerItWaits();ItWalksTheLastStretch();
    AMoverStands();ALadderTakesTheLeaseBack();ASprintIsNotPutBackEverySecond();AStartForTheCopyStaysOnTheCopy();TheProcessorIsKnownByItsBody();AUseThatDoesNotEnd();AUseItsOwnerHasPutAway();BusyHandsLetButtonsGo();BusyHandsAreNoGrab();HeldInputsAreRetired();DepartedCopyIsReleased();HoldsAgainAfterACorrection();AWayThatCrossesItself();ASprinterIsTurnedNotItsStick();LetsGoAfterRetiredEdges();RestingCopyIsPlacedOnce();SteersTowardsItsOwner();
    Inbox inbox;
    assert(!inbox.Begin(0,2,3));assert(!inbox.Begin(1,0,3));assert(!inbox.Begin(1,2,0));
    assert(inbox.Begin(1,2,3));const auto lease=inbox.lease;
    assert(inbox.Begin(1,2,3)&&inbox.lease==lease);
    assert(!inbox.Begin(2,2,3));assert(!inbox.Begin(1,3,3));assert(!inbox.Begin(1,2,4));
    auto state=State(1);state.input.actions[15]=0x11;
    assert(!inbox.Receive(2,2,3,state,1000));assert(!inbox.Receive(1,3,3,state,1000));
    assert(!inbox.Receive(1,2,4,state,1000));
    assert(inbox.Receive(1,2,3,state,1000));
    assert(inbox.latest.input.generation==3&&inbox.latest.input.lease==lease&&inbox.latest.input.capturedMs==1000);
    assert(inbox.latest.input.actions[15]==0x10); // No future-grab mash borrowing.
    assert(inbox.Fresh(3,1250));assert(!inbox.Fresh(3,1251));assert(!inbox.Fresh(4,1000));
    state.input.capturedMs=1260;
    assert(!inbox.Receive(1,2,3,state,1260));assert(!inbox.Fresh(3,1260));
    ++state.input.sequence;assert(inbox.Receive(1,2,3,state,1260));assert(inbox.Fresh(3,1260));
    for(unsigned fault=0;fault<8;++fault){
        auto bad=State(3);
        if(fault==0)bad.rootValid=false;
        if(fault==1)bad.root[0]=std::numeric_limits<float>::infinity();
        if(fault==2)bad.root[1]=100001;
        if(fault==3)bad.input.forward=2;
        if(fault==4)bad.input.heading=std::numeric_limits<float>::quiet_NaN();
        if(fault==5)bad.input.enabled=2;
        if(fault==6)bad.input.direction=2;
        if(fault==7)bad.input.sequence=0;
        assert(!inbox.Receive(1,2,3,bad,1300));assert(inbox.sequence==2);
    }
    inbox.Retire();assert(!inbox.active&&!inbox.restartRequired&&!inbox.Fresh(3,1260));
    assert(!inbox.Receive(1,2,3,State(3),1260));
    assert(inbox.Begin(2,4,5));assert(inbox.lease!=lease);
    inbox.consumed=true;assert(inbox.Receive(2,4,5,State(1),1500));
    inbox.Retire();assert(inbox.restartRequired);assert(!inbox.Begin(2,4,5));assert(!inbox.Begin(3,4,5));
    const auto retiredLease=inbox.lease;
    assert(!inbox.CompleteNativeRetirement(3,4,5,retiredLease));
    assert(!inbox.CompleteNativeRetirement(2,3,5,retiredLease));
    assert(!inbox.CompleteNativeRetirement(2,4,6,retiredLease));
    assert(!inbox.CompleteNativeRetirement(2,4,5,retiredLease-1));
    assert(inbox.restartRequired&&inbox.consumed&&!inbox.active);
    assert(inbox.CompleteNativeRetirement(2,4,5,retiredLease));
    assert(!inbox.restartRequired&&!inbox.consumed&&inbox.lease!=retiredLease);
    assert(!inbox.CompleteNativeRetirement(2,4,5,retiredLease));
    assert(!inbox.Receive(2,4,5,State(2),1501));
    assert(inbox.Begin(3,6,5)&&!inbox.CompleteNativeRetirement(3,6,5,inbox.lease));
    assert(!inbox.Receive(2,4,5,State(2),1502));assert(inbox.Receive(3,6,5,State(1),1502));
    // A slow peer's sample carries its frame-derived lease (net/frame_window.h):
    // fresh exactly that long after its mapped capture, never below 250 ms and
    // never above frame_window::kLeaseMaxMs. Retirement resets it.
    {
        Inbox slow;assert(slow.Begin(1,2,3));
        assert(slow.Receive(1,2,3,State(1),5000,531)&&slow.leaseMs==531);
        assert(slow.Fresh(3,5531)&&!slow.Fresh(3,5532));
        assert(slow.Receive(1,2,3,State(2),6000,100)&&slow.leaseMs==250&&slow.Fresh(3,6250)&&!slow.Fresh(3,6251));
        assert(slow.Receive(1,2,3,State(3),7000,60000)&&slow.leaseMs==frame_window::kLeaseMaxMs);
        assert(slow.Fresh(3,7000+frame_window::kLeaseMaxMs)&&!slow.Fresh(3,7001+frame_window::kLeaseMaxMs));
        slow.Retire();assert(slow.leaseMs==full_player_input::kMovementLeaseMs&&!slow.Fresh(3,7000));
    }
    // Wraparound is accepted within the usual signed serial-number window.
    Inbox wrapped;assert(wrapped.Begin(1,1,1));
    assert(wrapped.Receive(1,1,1,State(0xFFFFFFFE),0xFFFFFFE0));
    assert(wrapped.Receive(1,1,1,State(1),10));assert(wrapped.Fresh(1,11));
    assert(!wrapped.Receive(1,1,1,State(0xFFFFFFFE),12));
    // The production consumer clears a previously held native direction at the
    // exact expiry boundary and cannot resurrect it via a duplicate packet.
    uint8_t native[0x2950]{};full_player_input::Consumer consumer;
    assert(consumer.ApplyNew(native,wrapped.latest.input,1,10,true));assert(native[0x294D]==1);
    assert(!consumer.ApplyNew(native,wrapped.latest.input,1,261,wrapped.Fresh(1,261)));
    assert(native[0x294D]==0&&!consumer.presenting);
    {
        // A remote press edge (crouch, action 9, bit0) fires on exactly the one
        // native update that applied its transition. Movement-only updates in
        // between keep the held bit and never re-fire it (277C00 toggles per bit0).
        uint8_t in[0x2950]{};full_player_input::Neutral(in);
        unsigned toggles=0;
        auto update=[&](bool appliedTransition){
            if(!appliedTransition)full_player_input::ConsumePressEdges(in);
            if(in[9*0x40+0x3C]&full_player_input::PressEdge)++toggles;};
        full_player_input::Frame press{};press.enabled=1;
        for(auto& a:press.actions)a=0x10;
        press.actions[9]=0x03;press.actions[15]=0x11;
        full_player_input::Apply(in,press);update(true);
        assert(toggles==1&&in[9*0x40+0x3C]==0x03);
        for(unsigned i=0;i<3;++i)update(false);                 // the next transition is late
        assert(toggles==1&&in[9*0x40+0x3C]==0x02);             // held survives, edge consumed
        auto held=press;held.actions[9]=0x02;full_player_input::Apply(in,held);update(true);
        auto release=press;release.actions[9]=0x10;full_player_input::Apply(in,release);update(true);
        update(false);assert(toggles==1&&in[9*0x40+0x3C]==0x10);
        full_player_input::Apply(in,press);update(true);update(false);assert(toggles==2);
        // Mash (slot 15) belongs to the paired channel and is never rewritten here.
        in[15*0x40+0x3C]=0x11;full_player_input::ConsumePressEdges(in);assert(in[15*0x40+0x3C]==0x11);
    {   // "Take all" in a container (the reload button while a UI is open) is not told to the partner's copy, whose flare it would light.
        full_player_input::UiPress ui;constexpr uint8_t none=0x10,press=0x13,held=0x12,release=0x14;
        assert(!ui.Owns(false,none)&&!ui.Owns(false,press)&&!ui.Owns(false,held)&&!ui.Owns(false,release));   // a reload
        assert(ui.Owns(true,none)&&ui.Owns(true,press)&&ui.Owns(false,held)&&ui.Owns(false,release)&&!ui.Owns(false,none));   // closed with the button down
        assert(ui.Owns(true,none)&&ui.Owns(false,press)&&ui.Owns(false,release)&&!ui.Owns(false,press));      // closed in the frame of the press
        assert(ui.Owns(true,none)&&ui.Owns(false,none)&&!ui.Owns(false,press));                              // closed otherwise
    }
    }
    float origin[3]{},near[3]{16,0,0},far[3]{16.01f,0,0},high[3]{0,.751f,0};
    assert(CanCorrect(origin,near,false));assert(!CanCorrect(origin,near,true));
    assert(!CanCorrect(origin,far,false));assert(!CanCorrect(origin,high,false));
    {
        // Native relocations: a lift ride (10-13 m up in one sample) or a
        // scripted teleport is no locomotion; ordinary motion never is.
        float floor[3]{-5.8f,12.6f,10.4f},topFloor[3]{-5.8f,25.8f,13.f},step[3]{-5.5f,12.6f,10.4f},sprint[3]{.3f,0,0};
        assert(!CanCorrect(floor,topFloor,true)&&!CanCorrect(floor,topFloor,false)); // the envelope alone strands the copy
        assert(IsRelocation(floor,topFloor,50)&&IsRelocation(floor,topFloor,1000));
        assert(!IsRelocation(floor,step,50));                       // 0.3 m: walking
        assert(!IsRelocation(origin,sprint,16));
        float six[3]{6,0,0};assert(!IsRelocation(origin,six,1000)&&IsRelocation(origin,six,250)); // 6 m/s sprint vs a 6 m jump
        float lift[3]{0,13.2f,0};assert(!IsRelocation(origin,lift,1200));  // a long gap hides even a lift ride
        float across[3]{kRelocationMaxM+.1f,0,0},limit[3]{kRelocationMaxM,0,0};assert(!IsRelocation(origin,across,50)&&IsRelocation(origin,limit,50));
        float bad[3]{std::numeric_limits<float>::quiet_NaN(),0,0};assert(!IsRelocation(origin,bad,50));
        using Cause=RelocationLease::Cause;
        RelocationLease lease;
        assert(!lease.Live(0)&&!lease.Allows(floor,topFloor,0)&&lease.Destination(topFloor)==topFloor);
        assert(!lease.Grant(Cause::None,13,1000));
        assert(lease.Grant(Cause::Owner,13.5f,1000)&&lease.Live(1000)&&lease.granted==1&&lease.jump==13.5f);
        assert(lease.Allows(floor,topFloor,1000+kRelocationLeaseMs)&&!lease.Allows(floor,topFloor,1001+kRelocationLeaseMs));
        assert(!lease.Allows(origin,across,1000));                   // bounded even under a lease
        lease.Expire(1000+kRelocationLeaseMs);assert(lease.active);lease.Expire(1001+kRelocationLeaseMs);
        assert(!lease.active&&lease.expired==1&&!lease.Allows(floor,topFloor,1002+kRelocationLeaseMs));
        // Applied, then verified at the destination: spent, one relaxed reset.
        assert(lease.Grant(Cause::Copy,10,20000));lease.Applied(floor);lease.Applied(step); // a retry keeps the first origin
        assert(lease.applied==2&&lease.hasOrigin&&lease.origin[0]==floor[0]&&lease.Destination(topFloor)==topFloor);
        // A second ride while that reset is in flight keeps its recovery point.
        assert(lease.Grant(Cause::Owner,12,20500)&&lease.hasOrigin&&lease.origin[0]==floor[0]&&lease.cause==Cause::Owner);
        // Verifying the older reset does not spend the newer grant; that one's own reset does.
        lease.Verified();assert(lease.active&&lease.verified==1&&!lease.hasOrigin&&lease.Allows(floor,topFloor,20501));
        lease.Applied(floor);lease.Verified();assert(!lease.active&&lease.verified==2&&!lease.Allows(floor,topFloor,20502));
        // Moved by this machine's own lift: the owner gets a moment to follow before the copy is pulled back.
        assert(lease.Grant(Cause::Copy,13,25000)&&!lease.Allows(topFloor,floor,25000+kRelocationOwnerGraceMs-1)&&
               lease.Allows(topFloor,floor,25000+kRelocationOwnerGraceMs));
        assert(lease.Grant(Cause::Owner,13,25100)&&lease.Allows(floor,topFloor,25100));lease.Applied(floor);lease.Verified();
        assert(!lease.active&&lease.verified==3);
        // Did not hold (fell: zone not streamed here): one recovery to the origin, then a cooldown.
        assert(lease.Grant(Cause::Owner,13,30000));assert(!lease.BeginRecovery(30000)); // nothing applied yet
        lease.Applied(floor);assert(lease.BeginRecovery(31000)&&lease.cause==Cause::Recovery);
        assert(lease.Destination(topFloor)==lease.origin&&lease.Allows(topFloor,floor,31000+kRelocationLeaseMs));
        assert(!lease.BeginRecovery(31001));                         // never a second recovery
        lease.Recovered(32000);assert(!lease.active&&lease.recovered==1&&lease.CoolingDown(32000+kRelocationCooldownMs-1));
        assert(!lease.Grant(Cause::Owner,13,32000+kRelocationCooldownMs-1)&&lease.Grant(Cause::Owner,13,32000+kRelocationCooldownMs));
        assert(!std::strcmp(RelocationLease::Name(Cause::Recovery),"recovery")&&!std::strcmp(RelocationLease::Name(Cause::Owner),"owner"));
    }
    {   // Edges that arrive together keep their owner's spacing: the gun goes up before the trigger is pulled.
        full_player_remote::EdgePacer p;assert(p.Due(1000,5000));p.Applied(1000,5000);          // raise
        assert(!p.Due(1350,5016)&&!p.Due(1350,5349)&&p.Due(1350,5350));p.Applied(1350,5350);     // fire 350 ms later
        assert(p.Due(1350,5350)&&!p.Due(1470,5400)&&p.Due(1470,5470));p.Applied(1470,5470);
        assert(!p.Due(9000,5900)&&p.Due(9000,5470+full_player_remote::kEdgeSpacingMaxMs));       // a long pause: only so long
        assert(p.Due(1000,5471));                                                               // not after the last one
        p.Reset();assert(p.Due(1,1));}
    {   // A copy that is late catches up: looks at once, presses kEdgeSpacingLateMs apart, but nothing around the trigger.
        full_player_remote::EdgePacer p;uint8_t none[41],aim[41],fire[41],reload[41],sprint[41];
        for(auto* a:{none,aim,fire,reload,sprint})std::memset(a,0x10,41);
        aim[10]=aim[37]=3;std::memcpy(fire,aim,41);fire[10]=fire[37]=2;fire[11]=3;reload[16]=3;sprint[8]=3;
        assert(!p.Kind(none,1).look&&!p.Kind(none,1).buttons);p.Applied(1000,3000,none,1);
        auto k=p.Kind(none,1);assert(k.look&&!k.buttons&&!k.trigger&&p.Due(1200,3001,k));{full_player_remote::EdgePacer q;q.Applied(1000,1010);assert(!q.Due(1200,1205,k)&&q.Due(1200,1210,k));}   // late: at once; in time: as its owner
        k=p.Kind(reload,1);assert(!k.look&&k.buttons&&!k.trigger&&!p.Due(1300,3049,k)&&p.Due(1300,3050,k));
        assert(!p.Kind(sprint,1).buttons&&!p.Kind(sprint,1).look&&!p.Kind(none,0).look);
        p.Applied(1300,3050,aim,1);k=p.Kind(fire,1);assert(k.buttons&&k.trigger&&!p.Due(1600,3349,k)&&p.Due(1600,3350,k));p.Applied(1600,3350,fire,1);
        k=p.Kind(none,1);assert(k.trigger&&k.buttons);k=p.Kind(fire,1);assert(k.buttons);   // the press bit is a press of its own
        uint8_t held[41];std::memcpy(held,fire,41);held[11]=2;k=p.Kind(held,1);assert(k.look&&!p.Due(1900,3649,k)&&p.Due(1900,3650,k));   // after the trigger: its owner's spacing
        p.Applied(1900,3850,held,1);assert(p.Due(1950,3851,p.Kind(held,1)));
        // [net] edge_catch_up_ms = 120: a press 150 ms late catches up, one 100 ms late keeps its owner's spacing, around the trigger both do.
        {full_player_remote::EdgePacer q;q.catchUpMs=120;q.Applied(1000,1150,none,1);auto r=q.Kind(reload,1);
         assert(!q.Due(1200,1319,r)&&!q.Due(1200,1199,r)&&q.Due(1200,1320,r));assert(!q.Due(1080,1199,r)&&q.Due(1080,1200,r));
         r=q.Kind(fire,1);assert(r.trigger&&!q.Due(1200,1349,r)&&q.Due(1200,1350,r));q.Reset();assert(q.catchUpMs==120&&!q.any);}
        using full_player_remote::LateTrigger;   // a trigger the copy has let go of is not pulled again by a late "held"
        assert(LateTrigger(11,2,0x10,500)==0x10&&LateTrigger(11,2,2,500)==2&&LateTrigger(11,3,0x10,500)==3&&LateTrigger(11,2,0x10,100)==2&&LateTrigger(10,2,0x10,500)==2);}
    {   // A long way off without a visible jump: granted after kDesyncMs of fresh samples, never under a lease.
        DesyncWatch w;
        assert(!w.Step(true,true,false,1000)&&!w.Step(true,true,false,1000+kDesyncMs-1)&&w.Step(true,true,false,1000+kDesyncMs));
        assert(!w.Step(true,true,false,5000)&&!w.Step(false,true,false,6000)&&!w.Step(true,true,false,8500));   // a stale gap starts over
        assert(!w.Step(true,false,false,9000)&&!w.Step(true,true,false,12000));                                   // back inside starts over
        assert(!w.Step(true,true,true,16000)&&!w.Step(true,true,false,16001)&&w.Step(true,true,false,16001+kDesyncMs));
    }
    float coherent[3]{.5f,0,0},diverged[3]{.501f,0,0};
    assert(PhysicsAgrees(origin,coherent));assert(!PhysicsAgrees(origin,diverged));
    // Even zero network error must not mask physical divergence after baseline.
    assert(Distance(origin,origin)==0&&!PhysicsAgrees(origin,diverged));
    NeutralFence fence;assert(!fence.Ready(7));
    fence.Queue(7);assert(!fence.Ready(7));assert(fence.Ready(8));
    fence.Clear();assert(!fence.Ready(8));
    fence.Queue(8);assert(!fence.Ready(8));assert(fence.Ready(9));
    fence.Queue(0xFFFFFFFFu);assert(!fence.Ready(0xFFFFFFFFu));assert(fence.Ready(0));
    // Shape pinning scans all eighteen slots, including slot zero. A body
    // replacement, disabled controller or auxiliary-shape replacement rejects.
    constexpr uintptr_t base=0x400000,body=0x100000,table=base+0x1307A48;
    std::map<uintptr_t,uint32_t> memory;
    for(unsigned i=0;i<18;++i)memory[table+i*0xB0]=i==0?body:0;
    memory[table+0xA8]=1;memory[table+12]=0x200000;memory[0x200010]=0x210000;
    memory[0x210000]=base+0x1013974;memory[table+0x44]=0x220000;
    for(unsigned i=0;i<12;++i)memory[table+0x14+i*4]=0;
    for(uint32_t shape:{0x210000,0x220000}){
        memory[shape+8]=1;memory[shape+0xE0]=0x300000;memory[0x300030]=1;memory[0x300040]=1;
    }
    auto read=[&](uintptr_t at,uint32_t* out){auto it=memory.find(at);if(it==memory.end())return false;*out=it->second;return true;};
    Controller pinned,current;assert(pinned.ReadCurrent(base,body,read));assert(current.ReadCurrent(base,body,read)&&current.Same(pinned));
    memory[table+0xA8]=0;assert(!current.ReadCurrent(base,body,read));memory[table+0xA8]=1;
    memory[table+0xB0]=body;assert(!current.ReadCurrent(base,body,read));memory[table+0xB0]=0;
    memory[table+0x44]=0x230000;memory[0x230008]=1;memory[0x2300E0]=0x300000;
    assert(current.ReadCurrent(base,body,read)&&!current.Same(pinned));
    memory.erase(0x300040);assert(!current.ReadCurrent(base,body,read));
    puts("full player remote: admission, clock mapping, stale neutral, one-shot retirement, correction envelope, native relocation lease and exact physics ownership passed");
}
