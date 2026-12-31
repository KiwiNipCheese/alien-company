#pragma once
#include "game/full_player_remote_policy.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

// [net] copy_drive = position: where the partner's walking body goes. The owner's samples say where it was and when; the horizontal
// velocity its native controller was about to take (785160, asked for by the legs' own animation) is replaced by the one that keeps
// the body on them. Height, gravity and collision stay native; the replayed input still picks the gait. Pure, tested offline.
namespace aimp::copy_drive {
constexpr float kPi2=6.2831853f;
// The owner's newest samples with their (mapped, local) capture times.
struct Owner {
    struct Sample {float at[3]{};uint32_t ms=0;bool pushes=false;};
    static constexpr unsigned kSamples=32;
    static constexpr uint32_t kHalfMs=60,kSpanMs=100;   // its speed: over this long before and after, and over at least so much
    Sample s[kSamples]{};unsigned count=0,newest=0;uint32_t lease=0;
    void Reset(){count=0;}
    const Sample& Back(unsigned i) const {return s[(newest+kSamples-i)%kSamples];}   // 0: the newest
    void Add(uint32_t from,const float root[3],uint32_t ms,bool pushes,bool jumped){
        if(!full_player_remote::Point(root))return;
        if(from!=lease||jumped){Reset();lease=from;}
        if(count&&int32_t(ms-Back(0).ms)<0){Reset();}                       // its clock was set back: a new start
        if(count&&ms==Back(0).ms){std::memcpy(s[newest].at,root,12);s[newest].pushes=pushes;return;}
        newest=count?(newest+1)%kSamples:0;std::memcpy(s[newest].at,root,12);s[newest].ms=ms;s[newest].pushes=pushes;if(count<kSamples)++count;
    }
    // Where it was at `ms` + `part`, within its samples: the ends hold.
    void Where(uint32_t ms,float part,float out[3]) const {
        const Sample* later=&Back(0);
        if(int32_t(ms-later->ms)>=0){std::memcpy(out,later->at,12);return;}
        for(unsigned i=1;i<count;++i){const Sample& a=Back(i);
            if(int32_t(ms-a.ms)>=0){const float t=(std::min)((float(ms-a.ms)+part)/float(later->ms-a.ms),1.f);
                for(unsigned k=0;k<3;++k)out[k]=a.at[k]+(later->at[k]-a.at[k])*t;return;}
            later=&a;}
        std::memcpy(out,later->at,12);
    }
    // Its horizontal speed around `ms`, from the samples there are on both sides.
    void Speed(uint32_t ms,float v[2]) const {
        v[0]=v[1]=0;if(count<2)return;
        uint32_t to=ms+kHalfMs;if(int32_t(to-Back(0).ms)>0)to=Back(0).ms;
        uint32_t from=(int32_t(ms-to)<0?ms:to)-kHalfMs;if(int32_t(to-from)<int32_t(kSpanMs))from=to-kSpanMs;if(int32_t(from-Back(count-1).ms)<0)from=Back(count-1).ms;
        const int32_t dt=int32_t(to-from);if(dt<20)return;
        float a[3],b[3];Where(from,0,a);Where(to,0,b);
        v[0]=(b[0]-a[0])*1000.f/float(dt);v[1]=(b[2]-a[2])*1000.f/float(dt);
    }
    // How fast it goes down (m/s, + is down) by its newest samples. False: too few of them.
    bool Sinks(float& down) const {
        if(count<2)return false;unsigned i=1;while(i+1<count&&Back(0).ms-Back(i).ms<kSpanMs)++i;
        const uint32_t dt=Back(0).ms-Back(i).ms;if(dt<20||dt>1000)return false;
        down=(Back(i).at[1]-Back(0).at[1])*1000.f/float(dt);return std::isfinite(down);
    }
    // How fast it goes as far as is known at `ms`. Nothing for a short while (its samples are late): less and less, and then nothing. Its replayed
    // stick stays pressed for kMovementLeaseMs, and a sprint would run on for a metre.
    static constexpr uint32_t kFadeMs=100;
    float Newest(uint32_t ms,uint32_t aheadMs) const {
        if(!count||!Back(0).pushes)return 0;
        const int32_t late=int32_t(ms-Back(0).ms)-int32_t(aheadMs);if(late>=int32_t(kFadeMs))return 0;
        float v[2];Speed(Back(0).ms,v);const float n=std::sqrt(v[0]*v[0]+v[1]*v[1]);return late>0?n*(1.f-float(late)/float(kFadeMs)):n;
    }
    // Where it is at `ms`. After its newest sample it goes on as it went, at most aheadMs, and only while it still pushes its stick:
    // a stop is never run through. False: nothing known.
    bool At(uint32_t ms,float part,uint32_t aheadMs,float at[3],float v[2]) const {
        if(!count)return false;
        const Sample& n=Back(0);const int32_t past=int32_t(ms-n.ms);
        Where(ms,part,at);Speed(ms,v);
        if(past<0)return true;
        if(!n.pushes||past>1000){v[0]=v[1]=0;return true;}
        const float t=(std::min)(float(past)+part,float(aheadMs))*.001f;
        at[0]+=v[0]*t;at[2]+=v[1]*t;
        if(uint32_t(past)>aheadMs)v[0]=v[1]=0;
        return true;
    }
};
// GetTickCount moves in steps of 15.6 ms, about one frame: read as it is, the target stands and leaps. QPC runs smoothly but not with the
// session clock (which stands still in a pause), so it only fills in between two of its steps.
struct FineClock {
    double anchor=0;uint32_t tick=0;bool any=false;
    void Step(uint32_t now,double qpcMs,uint32_t& ms,float& part){
        double at=qpcMs-anchor;const double coarse=any?double(int32_t(now-tick)):0;
        // The coarse clock is never ahead of the true one: behind it, or more than a step before it, the anchor is wrong.
        if(!any||at<coarse||at>coarse+20){anchor=qpcMs-coarse;at=coarse;if(!any){tick=now;any=true;}}
        const double whole=std::floor(at);ms=tick+uint32_t(int64_t(whole));part=float(at-whole);
        if(at>600000){tick=ms;anchor+=whole;}
    }
};
// A body in the falling action (EAC1C0) while its owner is not plunging: a scene carries the owner (LV-426's winch lets it 40 m down on a cable) or
// the copy has lost its floor. Left to gravity it fell 11 m, was put back, fell again; the landing of 7 m and more kills it (2588A0: what it has
// come down since action+98), and the host took the friend for dead. So it is moved to where its owner is, height too,
// and its fall counts from there. An owner who really falls does so faster than kPlunge within half a second: that fall stays the game's own.
constexpr uint32_t kFalling=0xEAC1C0;
inline bool Carries(bool on,uint32_t action){return on&&action==kFalling;}    // on: [spawn] copy_carry; 0 = every fall is the game's own, as up to 0.10.29
constexpr float kPlunge=5.f,kCarryM=4.f,kCarryTop=14.f;
constexpr uint32_t kCarryFreshMs=700;
// v: the whole velocity for one step of `dt`. False: this fall is the game's own.
inline bool Carry(const float root[3],const float at[3],float sinks,uint32_t ageMs,float dt,float v[3]){
    if(!(sinks<kPlunge)||ageMs>kCarryFreshMs||!(dt>.0005f)||!full_player_remote::Point(root)||!full_player_remote::Point(at))return false;
    float d=0;for(unsigned i=0;i<3;++i){v[i]=at[i]-root[i];d+=v[i]*v[i];}d=std::sqrt(d);if(!(d<=kCarryM))return false;
    const float speed=d/dt,k=(speed>kCarryTop?kCarryTop/speed:1.f)/dt;for(unsigned i=0;i<3;++i)v[i]*=k;return true;
}
constexpr float kPull=6.f;              // 1/s: how fast what is missing is closed
constexpr float kPullMin=.7f,kPullShare=.25f,kPullFar=1.5f;   // m/s at most: at rest, plus this share of its speed; further than kFarM away
constexpr float kFarM=.6f;
constexpr float kBackM=.25f;            // back from further than kFarM: near again
constexpr float kTopSpeed=6.f;          // a sprint is 4.2
// Beside its owner and yet far behind on the way: the owner wove back past it. The loop is left out. A square corner makes .5 m of it: never cut.
constexpr float kCutM=1.2f,kCutLoopM=.7f;
inline bool CutsLoop(const full_player_remote::Trail::Place& p,const full_player_remote::Trail& way,const float copy[3]){
    const float d=full_player_remote::Flat(copy,way.head);
    return p.any&&d<=kCutM&&p.behind>d+kCutLoopM&&full_player_remote::SameWalk(way.head,copy);
}
// After a second without samples a sprinter is 4 m ahead: its copy runs after it instead of being put there (twin film:
// placed 0.55 s after a cut of 1 s). From kFarM to kFastM the pull and the limit grow to these; further than kReturnM is the placement's work.
constexpr float kReturnM=8.f,kFastM=2.5f,kPullFast=2.5f,kTopFast=7.5f;
inline float Far(float d){return (std::min)((std::max)((d-kFarM)/(kFastM-kFarM),0.f),1.f);}
constexpr float kRestM=.05f;            // beside its standing owner: near enough
constexpr float kRoundM=.35f,kRoundAheadM=.5f;   // further behind than this it goes round the corners its owner went
// v: the velocity (x, z) for a body at `root`; at, speed: Owner::At. False: too far off its owner's way to be driven (the placement's work).
inline bool Velocity(const float root[3],const float at[3],const float speed[2],const full_player_remote::Trail& way,float v[2]){
    using namespace full_player_remote;
    v[0]=v[1]=0;if(!Point(root)||!Point(at))return false;
    float ex=at[0]-root[0],ez=at[2]-root[2];const float d=std::sqrt(ex*ex+ez*ez),own=std::sqrt(speed[0]*speed[0]+speed[1]*speed[1]);
    if(!std::isfinite(d)||!std::isfinite(own)||d>kReturnM||!SameWalk(at,root))return false;
    if(own<.05f&&d<kRestM)return true;
    float fx=speed[0],fz=speed[1];
    if(d>kRoundM){
        const auto p=way.Find(root);
        if(p.any&&p.off<=kFollowOffM&&p.behind>kRoundM&&SameWalk(p.spot,root)&&!CutsLoop(p,way,root)){
            float to[3];way.Ahead(p,kRoundAheadM,to);const float x=to[0]-root[0],z=to[2]-root[2],l=std::sqrt(x*x+z*z);
            if(l>.05f){ex=x/l*d;ez=z/l*d;fx=x/l*own;fz=z/l*own;}
        }
    }
    const float pull=(std::min)(d*kPull,(d>kFarM?kPullFar+(kPullFast-kPullFar)*Far(d):kPullMin)+kPullShare*own),top=kTopSpeed+(kTopFast-kTopSpeed)*Far(d);
    if(d>1e-4f){fx+=ex/d*pull;fz+=ez/d*pull;}
    const float n=std::sqrt(fx*fx+fz*fz),k=n>top?top/n:1.f;
    v[0]=fx*k;v[1]=fz*k;return true;
}
// The form in use: the legs' own speed stays, which is what keeps the feet on the ground, and only a bounded, smooth
// correction towards the owner's place is added. `legs`: (x, z) in the world's seconds. Far behind it is Velocity's work,
// which alone (twin-copy-drive:replace) let the feet slide more: 2.8 m/s against 2.4 at sprint stops.
constexpr float kFixMin=.35f,kFixShare=.2f,kFixFar=.9f,kFixEase=.25f,kSettleM=.12f;
// Legs that walk while their owner does not get on (its stick is held against a wall; what stops it there may not stop the copy, which slid along
// the wall): at most this much faster than the owner goes, now or at the moment shown. Legs that walk back to it are left alone.
constexpr float kLegsOver=.4f;
struct Legs {
    float fix[2]{};
    void Reset(){fix[0]=fix[1]=0;}
    bool Step(const float root[3],const float at[3],const float speed[2],const full_player_remote::Trail& way,const float walk[2],float v[2],float newest=0){
        if(!Velocity(root,at,speed,way,v)){Reset();return false;}
        const float ex=at[0]-root[0],ez=at[2]-root[2],d=std::sqrt(ex*ex+ez*ez),own=std::sqrt(speed[0]*speed[0]+speed[1]*speed[1]),
            pace=std::sqrt(walk[0]*walk[0]+walk[1]*walk[1]),most0=(std::max)(own,newest)+kLegsOver,
            k=pace>most0&&!(d>kBackM&&walk[0]*ex+walk[1]*ez>.8f*pace*d)?most0/pace:1.f,going=pace*k,legs[2]={walk[0]*k,walk[1]*k};
        float want[2]={0,0};
        if(d>kFarM){want[0]=v[0]-legs[0];want[1]=v[1]-legs[1];}
        else if(own>.05f||going>.05f||d>kSettleM){want[0]=ex*kPull;want[1]=ez*kPull;}
        const float n=std::sqrt(want[0]*want[0]+want[1]*want[1]),most=(d>kFarM?kFixFar+kPullFar+(kPullFast-kPullFar)*Far(d):kFixMin)+kFixShare*(std::max)(own,going);
        for(unsigned i=0;i<2;++i){if(n>most)want[i]*=most/n;fix[i]+=(want[i]-fix[i])*kFixEase;v[i]=legs[i]+fix[i];}
        const float all=std::sqrt(v[0]*v[0]+v[1]*v[1]),top=kTopSpeed+(kTopFast-kTopSpeed)*Far(d);if(all>top){v[0]*=top/all;v[1]*=top/all;}
        return true;
    }
};
// The controller moves the body by velocity * dt each step, and dt is the engine's own estimate (0.0176-0.0308 s at frames of 16.7 ms), not
// the time that passes, 1.00 of velocity * dt and 1.2-1.3 of velocity * frame. One step comes per frame, so
// a speed in the world is turned into the engine's by the frame's mean length (NativeMotionClockVelocity does it).
struct Frames {
    float mean=0;
    void Step(float ms){if(!(ms>1)||ms>250)return;mean=mean>0?mean+(ms-mean)*.1f:ms;}
};
// Its owner stands and the copy is on its way back: its legs run there too, or it would glide standing.
inline bool Walks(float& lateral,float& forward,float& magnitude,float heading,const full_player_remote::Trail& way,const float copy[3]){
    using namespace full_player_remote;
    if(lateral!=0||forward!=0||magnitude!=0||!way.any||!Point(copy)||!std::isfinite(heading))return false;
    const auto p=way.Find(copy);const float left=Flat(copy,way.head);if(left<kBackM||left>kReturnM||p.off>kFollowOffM||!SameWalk(p.spot,copy))return false;
    float at[3];if(CutsLoop(p,way,copy))std::memcpy(at,way.head,12);else way.Ahead(p,kFollowAheadM,at);
    const float x=at[0]-copy[0],z=at[2]-copy[2],d=std::sqrt(x*x+z*z);if(!(d>.02f))return false;
    magnitude=(std::min)(1.f,.4f+.6f*left);Stick(x/d*magnitude,z/d*magnitude,heading,lateral,forward);return true;
}
// Late by more than a placement's limit, or late with its owner already standing: the drive brings it back, as long as it gets nearer.
struct Return {
    static constexpr uint32_t kIdleMs=1000,kMostMs=6000;static constexpr float kNearerM=.3f;
    float best=0;uint32_t since=0,at=0;bool on=false,gaveUp=false;
    bool Owns(bool late,float left,uint32_t now){       // late: it would be placed now; left: metres to go
        if(!late){on=gaveUp=false;return false;}
        if(!on){on=true;gaveUp=false;best=left;since=at=now;}
        if(left<best-kNearerM){best=left;at=now;}
        if(!(left<=kReturnM)||uint32_t(now-at)>kIdleMs||uint32_t(now-since)>kMostMs)gaveUp=true;
        return !gaveUp;
    }
};
// This machine's own picture stood still (a level streams in, the PC is busy) while its partner ran on. In the next frame everybody looks somewhere
// else anyway, so the copy is where its owner is at once instead of running after it for a second. Still a step of the native controller, which stops at
// whatever is in between; round a corner it runs as always, and on stairs: up a slope that one step threw it .68 m into the air and it was placed
// (live_replay).
struct Froze {
    static constexpr float kFrozeMs=180.f,kLeastM=.3f,kMostM=3.f,kDetourM=.35f,kLevelM=.15f;
    static constexpr uint32_t kArmMs=250,kFreshMs=150;      // the samples of the freeze come in with one of the next frames
    uint32_t until=0;bool armed=false;
    void Frame(float wallMs,uint32_t now){if(wallMs>=kFrozeMs){armed=true;until=now+kArmMs;}}
    // sampleAge: of the newest sample. frameMs: the mean frame, the time this step stands for. True: v (x, z) takes it there.
    bool Step(const float root[3],const float at[3],const full_player_remote::Trail& way,uint32_t sampleAge,float frameMs,uint32_t now,float v[2]){
        if(!armed)return false;
        if(int32_t(now-until)>=0){armed=false;return false;}
        if(sampleAge>kFreshMs||!(frameMs>1)||!full_player_remote::Point(root)||!full_player_remote::Point(at))return false;
        const float x=at[0]-root[0],z=at[2]-root[2],d=std::sqrt(x*x+z*z);
        if(d<kLeastM||d>kMostM||std::fabs(at[1]-root[1])>kLevelM){armed=false;return false;}
        const auto p=way.Find(root);
        if(!p.any||p.off>kDetourM||p.behind>full_player_remote::Flat(root,way.head)+kDetourM){armed=false;return false;}
        v[0]=x*1000.f/frameMs;v[1]=z*1000.f/frameMs;return true;
    }
};
// Something is in the way (a door, a body, a corner): asked to go and hardly moving for kMs. Then the drive lets go for kLetGoMs and the
// body does what its own legs do, as with copy_drive = input; the placement decides about the rest. Beside an owner that stands (`still`) it is
// left alone for longer every time, until its owner goes: .14 m apart with a ladder between them it was pushed every 1.5 s.
struct Blocked {
    static constexpr uint32_t kMs=500,kLetGoMs=1000;
    static constexpr unsigned kDoublings=5;float from[3]{};uint32_t since=0,until=0,times=0,quietUntil=0;unsigned again=0;float asked=0;bool any=false,off=false;
    // asked: metres the drive meant to go since the last step
    bool Step(const float root[3],float metres,uint32_t now,bool still=false){
        if(!still)again=0;
        if(off){if(int32_t(now-until)<0||(still&&int32_t(now-quietUntil)<0))return true;off=any=false;}
        if(!any){std::memcpy(from,root,12);since=now;asked=0;any=true;return false;}
        asked+=metres;
        if(uint32_t(now-since)<kMs)return false;
        const float went=full_player_remote::Flat(from,root);const bool stuck=asked>.2f&&went<asked*.25f;
        any=false;if(!stuck){if(asked>.2f)again=0;return false;}
        off=true;until=now+kLetGoMs;quietUntil=now+(kLetGoMs<<again);if(again<kDoublings)++again;++times;return true;
    }
};
}
