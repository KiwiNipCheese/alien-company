#pragma once
#include "net/npc_position_wire.h"
#include <algorithm>

namespace aimp::npc_timeline {
// One clock per admitted authority/epoch, shared by every actor. This estimates
// the source clock from the least delayed arrivals; it does not measure RTT or
// remove a constant one-way transit delay. Serial arithmetic supports tick wrap.
struct Clock {
    // One arrival this far ahead of the estimate is a discontinuity: it never
    // moves the shared clock by itself (no forward teleport).
    static constexpr int32_t MaxStepMs=1000;
    // The same far-ahead offset, seen ConfirmCount times across ConfirmMs of
    // local time (within ConfirmToleranceMs of each other), proves the ANCHOR
    // was the late arrival and re-anchors. The usual case: the first state per
    // actor rides the reliable stream (health outcome) and can trail the
    // unreliable ones by seconds during admission; anchored on it, every later
    // sample read as >1 s ahead and was refused for the whole session.
    static constexpr uint32_t ConfirmCount=3,ConfirmMs=100,ConfirmToleranceMs=250,CandidateWindowMs=1000;
    // Two PCs never share a clock. The anchor above only moves to an EARLIER
    // arrival, so when the source clock runs slower than ours (crystals differ
    // by 10-100 ppm) or the path gets slower (direct P2P falling back to a
    // Steam relay), every arrival lands later than the anchor; the estimate runs
    // ahead of the newest sample and playback extrapolates, then holds
    // (stutter after 9-17 min at 50-100 ppm, a +80 ms route
    // change degraded for the rest of the session). So arrivals are min-filtered
    // over a sliding window: after WindowMs of local time with at least
    // WindowSamples arrivals, if even the least delayed one was more than
    // DeadbandMs later than the anchor, the anchor moves later by the excess
    // (at most MaxSlewMs). The deadband is jitter and frame-quantized receipt,
    // which keep a window's best a few ms behind the all-time best; chasing that
    // would only be taken back by the next early arrival, so the anchor keeps
    // that much headroom and drift lags by no more. The move is slewed, not
    // stepped: playback runs at (SlewDivisor-1)/SlewDivisor speed until it is
    // absorbed (a +80 ms change in under 300 ms), so a replica never runs
    // backwards. An arrival ahead of the anchor (the forward re-anchor above) or
    // a confirmed jump cancels the slew and restarts the window; the far-ahead
    // confirmation is unchanged and refused arrivals never count.
    static constexpr uint32_t WindowMs=2000,WindowSamples=10,MaxSlewMs=1000,SlewDivisor=4,DeadbandMs=10;
    bool ready=false;
    npc_position::Epoch epoch{};
    uint32_t source=0,local=0;
    uint32_t candidateSource=0,candidateLocal=0,candidateSince=0,candidateCount=0;
    // The open window and the pending later re-anchor (slewRemaining ms, paid
    // at 1 ms per SlewDivisor ms of local time from slewSince).
    uint32_t windowStart=0,windowCount=0;int32_t windowBest=0;
    uint32_t slewRemaining=0,slewSince=0;
    // Diagnostics: last arrival's offset from the estimate, re-anchors, refusals,
    // later re-anchors (window decisions) and the total they slewed.
    int32_t lastAhead=0;uint32_t jumps=0,refused=0,slews=0,slewedMs=0;
    // Part of the pending later re-anchor already applied at local time now.
    uint32_t Paid(uint32_t now)const{
        if(!slewRemaining)return 0;const int32_t elapsed=static_cast<int32_t>(now-slewSince);
        return elapsed<=0?0:(std::min)(slewRemaining,uint32_t(elapsed)/SlewDivisor);
    }
    // Fold the paid part into the anchor; At() is unchanged by this.
    void Settle(uint32_t now){
        const auto paid=Paid(now);if(!paid)return;
        source-=paid;slewRemaining-=paid;slewedMs+=paid;slewSince+=paid*SlewDivisor;
    }
    void Restart(){windowCount=0;slewRemaining=0;}
    void Window(int32_t ahead,uint32_t received){
        if(!windowCount){windowStart=received;windowBest=ahead;}else if(ahead>windowBest)windowBest=ahead;
        if(++windowCount<WindowSamples||uint32_t(received-windowStart)<WindowMs)return;
        windowCount=0;const int64_t beyond=-int64_t(windowBest)-int64_t(DeadbandMs);if(beyond<=0)return;
        // Lateness measured during an unfinished slew already contains what
        // remains of it: extend to the larger, never add.
        const auto late=uint32_t((std::min)(beyond,int64_t(MaxSlewMs)));
        if(!slewRemaining)slewSince=received;
        if(late>slewRemaining){slewRemaining=late;++slews;}
    }
    bool Observe(const npc_position::Epoch& e,uint32_t tick,uint32_t received) {
        if(!e.Valid())return false;
        if(!ready||!(epoch==e)){
            const auto keepJumps=jumps,keepRefused=refused,keepSlews=slews,keepSlewed=slewedMs;*this=Clock{};
            jumps=keepJumps;refused=keepRefused;slews=keepSlews;slewedMs=keepSlewed;
            ready=true;epoch=e;source=tick;local=received;return true;
        }
        Settle(received);
        const auto estimated=source+uint32_t(received-local)-Paid(received);
        const int32_t ahead=static_cast<int32_t>(tick-estimated);lastAhead=ahead;
        if(ahead<=MaxStepMs){
            if(ahead>0){source=tick;local=received;Restart();}
            Window(ahead>0?0:ahead,received);
            return true;
        }
        if(candidateCount&&uint32_t(received-candidateSince)>CandidateWindowMs)candidateCount=0;
        const int32_t drift=candidateCount?static_cast<int32_t>((tick-candidateSource)-(received-candidateLocal)):0;
        if(!candidateCount||drift>int32_t(ConfirmToleranceMs)||drift<-int32_t(ConfirmToleranceMs)){
            candidateSource=tick;candidateLocal=received;candidateSince=received;candidateCount=1;++refused;return false;
        }
        if(drift>0){candidateSource=tick;candidateLocal=received;} // keep the least delayed arrival
        if(++candidateCount<ConfirmCount||uint32_t(received-candidateSince)<ConfirmMs){++refused;return false;}
        source=candidateSource;local=candidateLocal;candidateCount=0;++jumps;Restart();
        return true;
    }
    uint32_t At(uint32_t now,uint32_t delay)const{return source+uint32_t(now-local)-Paid(now)-delay;}
};
struct Sample {
    npc_position::State state{};
    bool valid=false,interpolated=false,velocityValid=false;
    uint32_t extrapolationMs=0;
    float velocity[3]{};
    uint32_t sourceTime=0;
};
class Buffer {
    static constexpr unsigned Capacity=32;
    static constexpr float JumpMetres=2.f;
    npc_position::State frames_[Capacity]{};
    unsigned count_=0;
public:
    void Clear(){count_=0;}
    // Used only after a separately authenticated native relocation receipt.
    // Keep already received post-event samples, but never interpolate across
    // an explicit discontinuity back to a pre-relocation root.
    void DiscardBefore(uint32_t tick){
        unsigned first=0;while(first<count_&&int32_t(frames_[first].sampleTimeMs-tick)<0)++first;
        for(unsigned i=first;i<count_;++i)frames_[i-first]=frames_[i];count_-=first;
    }
    bool Push(const npc_position::State& s) {
        if(!npc_position::Valid(s))return false;
        if(count_){const auto& last=frames_[count_-1];
            if(!(last.epoch==s.epoch)||last.incarnation!=s.incarnation)count_=0;
            else if(!npc_position::Newer(s.sequence,last.sequence)||
                    !npc_position::Newer(s.sampleTimeMs,last.sampleTimeMs))return false;
        }
        if(count_==Capacity){for(unsigned i=1;i<count_;++i)frames_[i-1]=frames_[i];--count_;}
        frames_[count_++]=s;return true;
    }
    Sample At(uint32_t tick,float maxHorizontal=4.f,float maxVertical=3.f)const {
        Sample out;if(!count_)return out;
        const auto& first=frames_[0];const auto& last=frames_[count_-1];
        out.state=last;out.sourceTime=tick;
        if(static_cast<int32_t>(tick-first.sampleTimeMs)<0){
            // Acquisition waits at the baseline until the delayed clock catches up.
            out.state=first;out.sourceTime=first.sampleTimeMs;out.valid=true;return out;
        }
        if(static_cast<int32_t>(tick-last.sampleTimeMs)>=0){
            out.sourceTime=last.sampleTimeMs;
            out.valid=uint32_t(tick-last.sampleTimeMs)<=250;
            // A single lost sample is not a host stop. Continue a measured
            // trajectory for at most 100ms beyond the newest sample; otherwise
            // the native request repeatedly stops and waits for deceleration.
            const auto age=uint32_t(tick-last.sampleTimeMs);
            if(count_>=2&&out.valid){const auto& previous=frames_[count_-2];
                const auto dt=uint32_t(last.sampleTimeMs-previous.sampleTimeMs);
                if(dt&&dt<=250){
                    for(unsigned axis=0;axis<3;++axis)out.velocity[axis]=(last.root[axis]-previous.root[axis])*(1000.f/float(dt));
                    out.velocityValid=std::hypot(out.velocity[0],out.velocity[2])<=maxHorizontal&&std::fabs(out.velocity[1])<=maxVertical;
                    if(out.velocityValid){
                        out.extrapolationMs=(std::min)(age,100u);
                        out.sourceTime=last.sampleTimeMs+out.extrapolationMs;out.state.sampleTimeMs=out.sourceTime;
                        for(unsigned axis=0;axis<3;++axis){
                            out.state.root[axis]+=out.velocity[axis]*(out.extrapolationMs*.001f);
                            out.state.physics[axis]+=out.velocity[axis]*(out.extrapolationMs*.001f);
                        }
                        // Freeze at the predicted endpoint after the horizon;
                        // never pull the target back to the last packet's root.
                        if(age>100){out.velocityValid=false;for(float& v:out.velocity)v=0;}
                    }
                }
            }
            return out;
        }
        for(unsigned i=1;i<count_;++i){const auto& a=frames_[i-1];const auto& b=frames_[i];
            if(static_cast<int32_t>(tick-b.sampleTimeMs)>0)continue;
            const auto dt=uint32_t(b.sampleTimeMs-a.sampleTimeMs);
            if(!dt||dt>250)return out; // Never blend through an outage/action gap.
            out.state=a;out.state.sampleTimeMs=tick;
            // Set down somewhere else between the two: it was never in between (a replica went through the walls after such points).
            if(npc_position::Distance(a.root,b.root)>=JumpMetres&&
               (std::hypot(b.root[0]-a.root[0],b.root[2]-a.root[2])*1000.f>maxHorizontal*float(dt)||std::fabs(b.root[1]-a.root[1])*1000.f>maxVertical*float(dt))){
                out.valid=true;return out;}
            const float alpha=float(uint32_t(tick-a.sampleTimeMs))/float(dt);
            for(unsigned axis=0;axis<3;++axis){
                out.state.root[axis]=a.root[axis]+alpha*(b.root[axis]-a.root[axis]);
                out.state.physics[axis]=a.physics[axis]+alpha*(b.physics[axis]-a.physics[axis]);
                out.velocity[axis]=(b.root[axis]-a.root[axis])*(1000.f/float(dt));
            }
            out.state.yawValid=a.yawValid&&b.yawValid;
            out.state.yaw=out.state.yawValid?std::remainder(a.yaw+alpha*std::remainder(b.yaw-a.yaw,6.283185307f),6.283185307f):0;
            out.velocityValid=std::hypot(out.velocity[0],out.velocity[2])<=maxHorizontal&&std::fabs(out.velocity[1])<=maxVertical;
            out.valid=out.interpolated=true;return out;
        }
        return out;
    }
};
}
