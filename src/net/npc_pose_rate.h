#pragma once
#include "net/bone_pose.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

// Host cadence of each NPC's evaluated pose. The native capture runs at most
// every 50 ms; the channel sends a capture when it is due. Every pose carries
// the period the host promises for that actor's next one, and the client's
// freshness, gap and hold windows scale with it (npc_pose_wire::ReceiveWindowMs,
// HoldWindowMs), so a slower stream never drops a replica back to its native
// animation. The NPC movement State keeps its own 20 Hz stream regardless.
//
// Rate falls with the distance to the nearest remote player (what that player
// can see) and when the pose is static: idle means no bone moved more than the
// tier's angle/translation since the last pose actually sent, so the error a
// held idle pose can show is bounded by that threshold. Paired encounters, the
// first pose of a binding and an unknown distance always use the near rate.
namespace aimp::npc_pose_rate {
struct Tier {float maxDistanceM;uint32_t movingMs,idleMs;float idleRadians,idleM;};
constexpr Tier Tiers[3]={
    {12.f,50,200,0.0087f,0.004f},      // near: 20 Hz moving; 5 Hz below 0.5 deg / 4 mm
    {30.f,100,300,0.0175f,0.008f},     // mid: 10 Hz moving; ~3 Hz below 1 deg / 8 mm
    {1e30f,200,400,0.0349f,0.016f}};   // far or hidden: 5 Hz moving; 2.5 Hz below 2 deg / 16 mm
constexpr uint32_t MinPeriodMs=50,MaxPeriodMs=1000,MaxFrameMs=400,SlackMs=25;
struct Input {
    bool distanceKnown=false;float distanceM=0;
    bool urgent=false;            // paired/grab or a fresh binding: always near and moving
    bool hidden=false;            // the body is hidden (backstage travel): far
    float changeRadians=0,changeM=0; // largest bone change since the last pose sent
    uint32_t frameMs=0;           // the host's own frame time: no promise below it
};
inline unsigned TierOf(const Input& in){
    if(in.urgent||!in.distanceKnown||!std::isfinite(in.distanceM))return 0;
    if(in.hidden)return 2;
    unsigned t=0;while(t<2&&in.distanceM>Tiers[t].maxDistanceM)++t;return t;
}
inline bool Idle(const Input& in){
    const auto& t=Tiers[TierOf(in)];
    return !in.urgent&&in.changeRadians<t.idleRadians&&in.changeM<t.idleM;
}
inline uint32_t PeriodMs(const Input& in){
    const auto& t=Tiers[TierOf(in)];
    uint32_t p=Idle(in)?t.idleMs:t.movingMs;
    p=(std::max)(p,(std::min)(in.frameMs,MaxFrameMs));
    p=(p+9)/10*10;
    return (std::min)((std::max)(p,MinPeriodMs),MaxPeriodMs);
}
// Due when the interval promised with the last pose (or a shorter new period)
// has elapsed, less one half capture tick of slack.
inline bool Due(bool sentBefore,uint32_t now,uint32_t lastSentMs,uint32_t promisedMs,uint32_t periodMs){
    if(!sentBefore)return true;
    const uint32_t interval=(std::min)(promisedMs?promisedMs:MinPeriodMs,periodMs);
    return uint32_t(now-lastSentMs)+SlackMs>=interval;
}
// Largest change of any bone between two model-space poses of one rig.
inline void Change(const bones::Trs* a,const bones::Trs* b,unsigned count,float& radians,float& metres){
    radians=0;metres=0;if(!a||!b)return;
    for(unsigned i=0;i<count;++i){
        float dot=0,qa=0,qb=0,d2=0;
        for(unsigned j=0;j<4;++j){dot+=a[i].q[j]*b[i].q[j];qa+=a[i].q[j]*a[i].q[j];qb+=b[i].q[j]*b[i].q[j];}
        const float norm=std::sqrt(qa*qb);float c=norm>0?std::fabs(dot)/norm:0.f;c=c>1.f?1.f:c;
        radians=(std::max)(radians,2.f*std::acos(c));
        for(unsigned j=0;j<3;++j){const float d=a[i].t[j]-b[i].t[j];d2+=d*d;}
        metres=(std::max)(metres,std::sqrt(d2));
    }
}
}
