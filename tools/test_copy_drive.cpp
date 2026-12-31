// Where the partner's body goes when its owner's positions move it (src/game/copy_drive_policy.h).
#include "game/copy_drive_policy.h"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <functional>
using namespace aimp;
using namespace aimp::copy_drive;
using full_player_remote::Trail;

struct Pose {float x,z;bool pushes;};
struct Result {float lagEnd=0,offMax=0,apartEnd=0,backwards=0,fastest=0,slowest=99,past=0;};
// An owner that goes as `way` says (s), sampled at 40 Hz with its coarse clock, over a link of 45 ms; the copy at 60 fps.
static Result Run(const std::function<Pose(float)>& way,float seconds,uint32_t delay,uint32_t ahead,float startX=0,uint32_t silentFrom=0){
    Owner o;Trail t;FineClock c;float root[3]={startX,0,0};Result r;double sent=0;Pose end=way(seconds);
    struct Late {double due;float at[3];uint32_t ms;bool pushes;};Late q[8];unsigned n=0;
    for(double at=0;at<seconds*1000;at+=1000./60){
        if(at>=sent){sent+=25;const Pose p=way(float(at/1000));q[n++]={at+45,{p.x,0,p.z},uint32_t(1000000+std::floor(at/15.625)*15.625),p.pushes};}
        while(n&&q[0].due<=at){if(!silentFrom||at<silentFrom){o.Add(1,q[0].at,q[0].ms,q[0].pushes,false);t.Add(1,q[0].at,false);}for(unsigned i=1;i<n;++i)q[i-1]=q[i];--n;}
        uint32_t ms=0;float part=0;c.Step(uint32_t(1000000+std::floor(at/15.625)*15.625),at,ms,part);
        float goal[3]{},s[2]{},v[2]{};
        if(!o.At(ms-delay,part,ahead,goal,s)||!Velocity(root,goal,s,t,v))continue;
        const float speed=std::sqrt(v[0]*v[0]+v[1]*v[1]);if(at>500){r.fastest=(std::max)(r.fastest,speed);r.slowest=(std::min)(r.slowest,speed);}
        if(at>200&&v[0]<-.05f)r.backwards+=-v[0]/60;
        root[0]+=v[0]/60;root[2]+=v[1]/60;
        const float now[3]={way(float(at/1000)).x,0,way(float(at/1000)).z};
        r.lagEnd=full_player_remote::Flat(root,now);const auto p=t.Find(root);if(p.any&&at>1000)r.offMax=(std::max)(r.offMax,p.off);
        r.past=(std::max)(r.past,root[0]-end.x);
    }
    const float e[3]={end.x,0,end.z};r.apartEnd=full_player_remote::Flat(root,e);return r;
}
int main(int argc,char**){
    std::setbuf(stdout,nullptr);
    // A steady jog: as far behind as asked for, and never faster than it must be.
    const auto jog=[](float s){return Pose{2.4f*s,0,true};};
    const auto now=Run(jog,4,0,100),late=Run(jog,4,80,100);
    if(argc>1)for(uint32_t d:{0u,30u,60u,80u,100u}){const auto j=Run(jog,4,d,100),s=Run([](float x){return Pose{4.2f*(std::min)(x,2.f),0,x<2};},4,d,100);
        std::printf("delay %u: jog lag %.3f speed %.2f-%.2f; sprint stop past %.3f backwards %.3f end %.3f\n",d,j.lagEnd,j.slowest,j.fastest,s.past,s.backwards,s.apartEnd);}
    assert(now.lagEnd<.12f);assert(late.lagEnd>.12f&&late.lagEnd<.32f);assert(now.fastest<2.4f*(1+kPullShare)+kPullMin+.1f);
    // A sprint that stops at once: it arrives, and what it ran past it does not take back with a jerk.
    const auto stop=[](float s){return Pose{4.2f*(std::min)(s,2.f),0,s<2};};
    const auto a=Run(stop,4,0,100),b=Run(stop,4,80,100);
    assert(a.apartEnd<.08f&&b.apartEnd<.08f);assert(b.past<.15f);assert(a.past<.45f);
    // A corner: on its owner's way, not across it, also when it starts 2 m behind.
    const auto corner=[](float s){const float m=3.f*s;return m<4?Pose{m,0,true}:Pose{4,m-4,true};};
    assert(Run(corner,4,0,100).offMax<.4f);assert(Run(corner,4,80,100,-2).offMax<.3f);
    // No samples any more: it comes to rest a little past the newest one.
    const auto silent=Run(jog,4,0,100,0,2000);
    assert(silent.lagEnd>4.f);
    // Too far away or on another floor: not its work.
    {float v[2],root[3]={0,0,0},far_[3]={9,0,0},up[3]={.5f,2.5f,0},s[2]={0,0};Trail t;assert(!Velocity(root,far_,s,t,v));assert(!Velocity(root,up,s,t,v));}
    // Beside its standing owner it stands.
    {float v[2]={1,1},root[3]={0,0,0},near_[3]={.03f,0,0},s[2]={0,0};Trail t;assert(Velocity(root,near_,s,t,v)&&v[0]==0&&v[1]==0);}
    // A jump, a new lease and a clock set back start over.
    {Owner o;float p[3]={1,0,0},out[3],v[2];o.Add(1,p,100,true,false);p[0]=9;o.Add(1,p,120,true,true);assert(o.count==1);o.Add(2,p,140,true,false);assert(o.count==1);
     o.Add(2,p,50,true,false);assert(o.count==1&&o.At(60,0,100,out,v)&&out[0]==9);}
    // The legs' own speed with a correction: legs as fast as the owner are hardly changed, and legs that stand are not dragged over a hand's breadth.
    {Legs l;Trail t;float v[2],root[3]={0,0,0},at[3]={.05f,0,0},s[2]={2.4f,0},legs[2]={2.4f,0},still[2]={0,0};
     for(int i=0;i<20;++i)assert(l.Step(root,at,s,t,legs,v));
     assert(v[0]>2.5f&&v[0]<2.8f);at[0]=.1f;l.Reset();assert(l.Step(root,at,still,t,still,v)&&v[0]==0);at[0]=.3f;for(int i=0;i<20;++i)l.Step(root,at,still,t,still,v);assert(v[0]>.3f&&v[0]<.4f);
     // Its owner's stick is held against a wall: the copy beside it hardly moves; and it starts with its owner's newest speed.
     at[0]=0;l.Reset();assert(l.Step(root,at,still,t,legs,v)&&v[0]<=kLegsOver+.01f);assert(l.Step(root,at,still,t,legs,v,2.4f)&&v[0]>2.3f);}
    // Its samples stop in the middle of a sprint: the legs may go on for as long as it is thought to, then fade out and stand.
    {Owner o;for(uint32_t i=0;i<10;++i){const float p[3]={4.2f*i*.025f,0,0};o.Add(1,p,1000+i*25,true,false);}const uint32_t last=1225;
     assert(o.Newest(last,80)>4.f&&o.Newest(last+80,80)>4.f);const float half=o.Newest(last+130,80);assert(half>1.9f&&half<2.3f);assert(o.Newest(last+180,80)==0);
     const float p[3]={1,0,0};o.Add(1,p,1250,false,false);assert(o.Newest(1250,80)==0);}      // it let go of its stick
    // A sprinter goes on through 1 s and 2 s of silence, or stands at the end of it: the copy runs after it, is never put there, and nothing leaps.
    for(const uint32_t gap:{1000u,1800u})for(const bool stands:{false,true}){
        Owner o;Trail way;Legs l;Return back;float root[3]={0,0,0},far_=0,fastest=0;uint32_t near_=0;const uint32_t from=2000,to=from+gap;
        const auto x=[&](uint32_t t){return 4.2f*(stands&&t>to?float(to-1000):float(t-1000))/1000.f;};
        for(uint32_t t=1000;t<9000;t+=17){
            const bool heard=t<from||t>=to;
            if(heard&&t/25!=(t-17)/25){const float p[3]={x(t),0,0};o.Add(1,p,t,!(stands&&t>to),false);way.Add(1,p,false);}
            float at[3],speed[2],v[2]={0,0};if(!o.At(t-40,0,80,at,speed))continue;
            if(t<from+250||t>=to){       // its input lease; then it stands until it hears again
                const bool runs=t<from+250||!stands;const float walk[2]={runs?4.2f:full_player_remote::Flat(root,at)>kFarM?2.2f:0.f,0};
                assert(l.Step(root,at,speed,way,walk,v,o.Newest(t-40,80)));}
            root[0]+=v[0]*.017f;fastest=(std::max)(fastest,std::fabs(v[0]));
            const float d=std::fabs(x(t)-root[0]);if(t>=to){far_=(std::max)(far_,d);assert(back.Owns(d>3,d,t)||d<=3);if(!near_&&d<.4f)near_=t-to;}
        }
        std::printf("silence %u, %s: %.2f m behind, near again after %u ms, fastest %.1f\n",gap,stands?"stands":"runs on",far_,near_,fastest);
        assert(near_&&near_<(gap>1500?4500u:3000u)&&fastest<=kTopFast+.01f&&std::fabs(root[0]-x(9000))<.4f);}
    // Its owner stands 5 m further: the legs run there, along the way, and stop beside it; an owner that walks keeps its stick.
    {Trail way;for(int i=0;i<=20;++i){const float p[3]={i*.25f,0,0};way.Add(1,p,false);}const float copy[3]={0,0,0},beside[3]={4.9f,0,0};float l=0,f=0,m=0;
     assert(Walks(l,f,m,0,way,copy)&&m==1&&std::fabs(std::sqrt(l*l+f*f)-1)<.01f);float l2=0,f2=0,m2=0;assert(!Walks(l2,f2,m2,0,way,beside)&&m2==0);
     float l3=0,f3=1,m3=1;assert(!Walks(l3,f3,m3,0,way,copy)&&f3==1);}
    {Return r;assert(!r.Owns(false,4,100));assert(r.Owns(true,4,1000)&&r.Owns(true,3.9f,1900)&&!r.Owns(true,3.9f,2100)&&!r.Owns(true,3.f,2200));     // no nearer: placed
     assert(!r.Owns(false,1,2300)&&r.Owns(true,4,2400)&&!r.Owns(true,9,2500));}
    // This picture stood still for 400 ms while its owner sprinted on: one step takes the copy there; not round a corner, not to another floor, not
    // before the samples of the freeze are in, not after an ordinary frame, and not once the moment is over.
    {Trail way;for(int i=0;i<=20;++i){const float p[3]={i*.1f,0,0};way.Add(1,p,false);}const float copy[3]={.3f,0,0},at[3]={2.f,0,0},up[3]={2.f,2.5f,0},far_[3]={4.f,0,0};float v[2]{};
     Froze f;f.Frame(30,1000);assert(!f.Step(copy,at,way,20,17,1000,v));
     f.Frame(400,1000);assert(!f.Step(copy,at,way,400,17,1000,v)&&f.armed);assert(f.Step(copy,at,way,20,17,1017,v)&&std::fabs(v[0]*.017f-1.7f)<.01f&&v[1]==0);
     assert(!f.Step(at,at,way,20,17,1034,v)&&!f.armed);                                  // there: over
     f.Frame(400,1000);assert(!f.Step(copy,at,way,20,17,1250,v)&&!f.armed);f.Frame(400,1000);assert(!f.Step(copy,up,way,20,17,1000,v)&&!f.armed);
     const float step_[3]={2.f,.5f,0};f.Frame(400,1000);assert(!f.Step(copy,step_,way,20,17,1000,v)&&!f.armed);      // stairs
     f.Frame(400,1000);assert(!f.Step(copy,far_,way,20,17,1000,v));
     Trail round_;for(int i=0;i<=10;++i){const float p[3]={i*.1f,0,0};round_.Add(1,p,false);}for(int i=1;i<=10;++i){const float p[3]={1.f,0,i*.1f};round_.Add(1,p,false);}
     const float start[3]={0,0,0},end[3]={1.f,0,1.f};f.Frame(400,1000);assert(!f.Step(start,end,round_,20,17,1000,v)&&!f.armed);}
    // Against a door: it lets go, and tries again later.
    {Blocked b2;float root[3]={0,0,0};uint32_t t=1000;bool off=false;for(int i=0;i<60&&!off;++i,t+=17)off=b2.Step(root,.04f,t);assert(off&&b2.times==1);
     assert(b2.Step(root,0,t+500));assert(!b2.Step(root,0,t+1100));}
    // Beside an owner that stands: a push of half a second, then a pause that gets longer; over as soon as its owner goes.
    {Blocked b2;float root[3]={0,0,0};uint32_t t=1000,pushed=0;for(;t<61000;t+=17)if(!b2.Step(root,.02f,t,true))++pushed;
     assert(b2.times>=4&&b2.times<=7&&pushed<250&&b2.Step(root,.02f,t,true));t+=1100;assert(!b2.Step(root,.02f,t,false));}
    {Blocked b2;float root[3]={0,0,0};for(uint32_t t=1000;t<4000;t+=17){root[0]+=.03f;assert(!b2.Step(root,.04f,t));}}      // going, if slower
    {Blocked b2;float root[3]={0,0,0};for(uint32_t t=1000;t<4000;t+=17)assert(!b2.Step(root,.0f,t));}                       // standing
    // The fine clock runs evenly and survives a pause of the session clock.
    {FineClock c;uint32_t ms=0;float part=0;double last=0;for(double at=0;at<3000;at+=16.7){c.Step(uint32_t(500+std::floor(at/15.625)*15.625),at+77,ms,part);
        const double x=ms+part;if(at>200)assert(x-last>10&&x-last<24);last=x;}
     c.Step(uint32_t(500+2990),9000,ms,part);assert(ms<3560);}
    // LV-426's winch: 40 m down on a cable at 1.2 m/s, samples 25 ms apart, this machine at 60 and at 30 fps. The body stays with its owner and
    // never comes down further than a step since its fall was counted anew (a fall of 7 m kills).
    for(const float dt:{1.f/60,1.f/30}){Owner o;float root[3]={-71.8f,3.8f,7.4f},from=root[1],worst=0,drop=0,vy=0;uint32_t sent=0;
        for(float t=0;t<30;t+=dt){const uint32_t ms=1000+uint32_t(t*1000);const float y=3.8f-1.2f*(t>1?t-1:0);
            if(ms-sent>=25){const float at[3]={-71.8f,y,7.4f};o.Add(1,at,ms,false,false);sent=ms;}
            float down=0,at[3],speed[2],v[3];if(!o.Sinks(down)||!o.At(ms-40,0,80,at,speed))continue;
            if(t>1){if(Carry(root,at,down,ms-o.Back(0).ms,dt,v)){for(unsigned i=0;i<3;++i)root[i]+=v[i]*dt;from=root[1];vy=0;}else{vy-=9.8f*dt;root[1]+=vy*dt;}}
            drop=(std::max)(drop,from-root[1]);worst=(std::max)(worst,std::fabs(root[1]-y));}
        assert(worst<.2f&&drop<.2f&&root[1]<-29);}
    // An owner who really falls: the first moment goes with it, then the fall is the game's own again and counts.
    {Owner o;float root[3]={0,20,0},from=20,vy=0;bool own=false;
        for(int i=0;i<90;++i){const float t=i*.0167f;const uint32_t ms=1000+uint32_t(i*16.7f);const float at0[3]={0,20-4.9f*t*t,0};o.Add(1,at0,ms,false,false);
            float down=0,at[3],speed[2],v[3];const bool goes=o.Sinks(down)&&o.At(ms-40,0,80,at,speed)&&Carry(root,at,down,0,.0167f,v);
            if(goes){assert(!own);for(unsigned k=0;k<3;++k)root[k]+=v[k]*.0167f;from=root[1];vy=v[1];}else if(i>10){own=true;vy-=9.8f*.0167f;root[1]+=vy*.0167f;}}
        assert(own&&from>17.f&&from-root[1]>7);}
    {float v[3];const float a[3]={0,0,0},far[3]={0,-5,0},near[3]={1,-1,0},bad[3]={NAN,0,0};
     assert(!Carry(a,far,0,0,.016f,v)&&!Carry(a,near,0,701,.016f,v)&&!Carry(a,near,0,0,0,v)&&!Carry(a,bad,0,0,.016f,v)&&!Carry(a,near,5.5f,0,.016f,v));   // far: the placement's work; silent; plunging
     assert(Carry(a,near,-1.f,0,.016f,v)&&std::sqrt(v[0]*v[0]+v[1]*v[1])<kCarryTop+.01f&&v[0]>0&&v[1]<0);}                                    // lifted: goes along, never faster than kCarryTop
    {Owner o;float down;const float at[3]={0,1,0};assert(!o.Sinks(down));o.Add(1,at,1000,false,false);assert(!o.Sinks(down));}
    assert(Carries(true,kFalling)&&!Carries(false,kFalling)&&!Carries(true,0xEADC18)&&!Carries(false,0xEADC18));   // [spawn] copy_carry: 0 leaves every fall to the game
    std::puts("copy drive: ok");return 0;
}
