#pragma once
#include "game/full_player_remote_policy.h"
#include <cmath>
#include <cstdint>
#include <cstring>

// The partner's body is put right by a native reset (full_player_copy.cpp, "placed"): in one step from where it stood to where its
// owner is. The body has to be there at once (hits, collision, what NPCs see), the picture has not: it goes the same stretch in
// EaseMs, at the pace the body had, along its owner's way where that leads round something. Only the drawn pose is moved (copy_smooth.cpp).
namespace aimp::copy_smooth {
constexpr float kLeastM=.02f,kMostM=4.f;              // shorter: nothing to see; longer: a relocation, drawn as it is
constexpr float kRelocatedM=1.f;                      // a correction after a ladder, a vent, a lift: only a last step on the level
constexpr float kStraightM=1.2f;                      // up to here the straight line, if nothing stands in it
constexpr float kSidewaysM=2.f,kEndsM=.35f;           // to its owner's way; how near the way's end must be to the target
constexpr float kChordM=.5f;                           // its owner's way is asked in pieces of this: a door can have shut behind the owner
constexpr float kLongestMs=500,kUsualMs=280,kShortestMs=100;
inline float EaseMs(float metres){
    // The body stands for about 0.14 s after a reset and takes as long to its pace again. 0.5-1 m in 190-280 ms fills just that gap: a
    // sprinting partner is drawn at 5-6 m/s all along. Longer ones can only be spread: 2 m 400 ms, 2.9 m and more 500 ms.
    return metres<=1.f?kShortestMs+(kUsualMs-kShortestMs)*metres:(std::min)(kUsualMs+120.f*(metres-1.f),kLongestMs);
}
// From where the body was drawn to where it is: points in the world, the last one the target.
struct Path {
    static constexpr unsigned kPoints=full_player_remote::Trail::kPoints+4;
    float at[kPoints][3]{};unsigned count=0;float length=0;
    void Add(const float p[3]){
        if(count>=kPoints)return;
        if(count){const float d=full_player_remote::Distance(at[count-1],p);if(d<1e-4f)return;length+=d;}
        std::memcpy(at[count++],p,12);
    }
    void Before(float left,float out[3]) const {      // the point with `left` metres to go
        if(!count){out[0]=out[1]=out[2]=0;return;}
        std::memcpy(out,at[count-1],12);if(!(left>0))return;
        for(unsigned i=count-1;i>0;--i){
            const float d=full_player_remote::Distance(at[i],at[i-1]);
            if(d>=left){for(unsigned k=0;k<3;++k)out[k]=at[i][k]+(at[i-1][k]-at[i][k])*left/d;return;}
            left-=d;
        }
        std::memcpy(out,at[0],12);
    }
};
enum class Verdict : uint8_t { Eased, Small, First, Far, Height, Blocked, Unknown, Aims, Count };
// Its owner aims or pulls the trigger: the gun is drawn where the shots come from, no glide. Input slots: 10 and 37 the aim, 11 and 14 the trigger.
inline bool Aims(const uint8_t* actions){
    for(const unsigned i:{full_player_remote::kAimSlots[0],full_player_remote::kAimSlots[1],11u,14u})if(actions[i]&(full_player_remote::kHeldBit|full_player_remote::kPressBit))return true;
    return false;
}
inline const char* Name(Verdict v){
    switch(v){case Verdict::Eased:return "eased";case Verdict::Small:return "small";case Verdict::First:return "first";case Verdict::Far:return "far";
    case Verdict::Height:return "height";case Verdict::Blocked:return "blocked";case Verdict::Aims:return "aims";default:return "unknown";}
}
// clear(a,b): nothing solid between two standing bodies. first: its first place; relocated: outside the ordinary envelope.
template<class Clear> Verdict Plan(const float from[3],const float to[3],const full_player_remote::Trail& way,bool first,bool relocated,Clear clear,Path& path){
    namespace fr=full_player_remote;path={};
    if(first)return Verdict::First;
    if(!fr::Point(from)||!fr::Point(to))return Verdict::Unknown;
    const float d=fr::Distance(from,to);
    if(d<kLeastM)return Verdict::Small;
    if(d>(relocated?kRelocatedM:kMostM))return Verdict::Far;
    if(relocated&&std::fabs(from[1]-to[1])>.25f)return Verdict::Height;
    const auto straight=[&]{return fr::SameWalk(from,to)&&clear(from,to);};
    const auto line=[&]{path.Add(from);path.Add(to);return Verdict::Eased;};
    if(d<=kStraightM&&straight())return line();
    if(!relocated&&way.any&&fr::Distance(way.head,to)<=kEndsM){
        const auto p=way.Find(from);
        if(p.any&&p.off<=kSidewaysM&&p.off+p.behind<=kMostM*1.25f&&fr::SameWalk(from,p.spot)&&(p.off<.05f||clear(from,p.spot))){
            path.Add(from);path.Add(p.spot);
            if(p.after<way.count)for(unsigned i=p.after+1;i-->0;)path.Add(way.Back(i));
            path.Add(to);
            bool open=path.count>1&&path.length<=kMostM*1.4f;const float* last=path.at[0];
            for(unsigned i=1;open&&i<path.count;++i)if(i+1==path.count||fr::Distance(last,path.at[i])>=kChordM){open=clear(last,path.at[i]);last=path.at[i];}
            if(open)return Verdict::Eased;
            path={};
        }
    }
    if(d>kStraightM&&straight())return line();
    return fr::SameWalk(from,to)?Verdict::Blocked:Verdict::Height;
}
struct Ease {
    Path path;float ms=0,slope=0;double since=0;bool on=false;
    // speed: how fast the drawn body went when it was placed (m/s); it goes on like that and comes to its place without a stop.
    void Begin(const Path& p,float speed,double now){
        path=p;ms=EaseMs(p.length);since=now;on=p.count>1&&p.length>0;
        // 3 and more would overshoot. A long stretch starts off faster than the body went: that takes the most off its fastest part.
        slope=on?(std::min)((std::max)((std::max)(speed,0.f)*ms/1000.f/p.length,p.length>1.f?1.3f:0.f),2.5f):0;
    }
    float Left(double now) const {                     // the share of the way still to go
        if(!on)return 0;const float s=float((now-since)/ms);
        if(!(s>0))return 1;if(s>=1)return 0;
        return (2*s*s*s-3*s*s+1)-slope*(s*s*s-2*s*s+s);
    }
    // What to add to the body's place. False: over.
    bool Offset(double now,float out[3]){
        out[0]=out[1]=out[2]=0;if(!on)return false;
        const float left=Left(now);if(!(left>0)||!std::isfinite(left)){on=false;return false;}
        path.Before(left*path.length,out);const float* to=path.at[path.count-1];
        for(unsigned k=0;k<3;++k){out[k]-=to[k];if(!std::isfinite(out[k])||std::fabs(out[k])>kMostM*1.5f){out[0]=out[1]=out[2]=0;on=false;return false;}}
        return true;
    }
};
}
