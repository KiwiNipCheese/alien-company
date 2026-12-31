#pragma once
#include "game/full_player_copy.h"
#include "net/frame_window.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace aimp::full_player_remote {
// A copy held by an animation (a terminal, a lever), a grab or death plays no input edge. After kMs those it has are retired, in
// order, so that their owner stops waiting for them; shorter holds keep them for when the copy is free again.
struct HeldInputs;
// ACT_PLAYER_ACTIVATE_READY_ITEM (vtable EACD30): the body uses the item in its hand. It is over with its animation's
// FINISHED_ACTIVATE (2696B0 then marks it, +8 |= 6) and keeps the body busy (+297) until then. When the copy's item changes under it,
// which its owner's game does not allow but a late selection does, that event never comes: the copy stood frozen for good
// (heal_twice_held_client). A medkit, the longest, takes 3.7 s.
struct UseOfItem {
    static constexpr unsigned kMs=5000;
    // Its owner's hand has had no item in it for this long: it uses nothing, or has broken it off. A use that ends by itself does so within the link's
    // jitter of that. (A press meant for a device reaches the copy too, which has no prompt there and lights what it holds.)
    static constexpr unsigned kPutAwayMs=1000;
    unsigned action=0,since=0,awayAt=0;bool away=false;
    // True: this one will not end by itself any more. put: its owner has no item in its hand.
    bool Stuck(unsigned running,unsigned now,bool put=false){
        if(running!=action){action=running;since=now;away=false;}
        if(!action||!put)away=false;else if(!away){away=true;awayAt=now;}
        return action&&(now-since>kMs||(away&&now-awayAt>=kPutAwayMs));
    }
};
struct HeldInputs {
    static constexpr unsigned kMs=2000;
    unsigned since=0;bool held=false;
    bool Retire(unsigned now){if(!held){held=true;since=now;}return now-since>kMs;}
    void Free(){held=false;}
};
// A partner that left: when its living body may be destroyed natively. The ordinary way is an idle body whose input service has
// acknowledged neutral input. A body in a scripted command (mode 5: a keypad, a lever, a save terminal) is in no such state, its
// service does not run, and nobody is left to end the command: for a while the host then waited 75 s and gave up its session.
// The game's own DespawnPlayer destroys a player in the middle of such a command (every suit locker), so after ScriptedMs, with
// its command asked to stop, the body goes too. LongMs: a fall or a pair whose end never came.
struct Departure {
    static constexpr uint32_t ScriptedMs=3000,LongMs=10000,ParkMs=5000;
    uintptr_t body=0;uint32_t since=0;
    void Reset(){*this={};}
    // ordinary: living, not falling, not scripted. True: destroy it now (forced: its input is neutralized here, not by its service).
    bool Due(uintptr_t b,bool ordinary,bool neutral,bool scriptedOnly,uint32_t now,bool& forced){
        if(b!=body){body=b;since=now;}
        forced=false;if(ordinary&&neutral)return true;
        forced=uint32_t(now-since)>=(ordinary||scriptedOnly?ScriptedMs:LongMs);return forced;}
    bool Park(uint32_t now)const{return body&&uint32_t(now-since)>=ParkMs;}
};
inline bool Point(const float p[3]) {
    for(unsigned i=0;i<3;++i)if(!std::isfinite(p[i])||std::abs(p[i])>100000.f)return false;
    return true;
}
inline float Distance(const float a[3],const float b[3]) {
    float square=0;for(unsigned i=0;i<3;++i){const float d=a[i]-b[i];square+=d*d;}
    return std::sqrt(square);
}
// Only the admitted local ingress may normalize the clock and generation. A
// duplicate cannot refresh the age of accepted input, even with a new timestamp.
struct Inbox {
    uint64_t peer=0,epoch=0;
    uint32_t generation=0,lease=1,sequence=0,received=0;
    // Movement lease of latest (ms from its mapped capture): the receiver's
    // frame-derived window (net/frame_window.h), never below 250 ms.
    uint32_t leaseMs=full_player_input::kMovementLeaseMs;
    bool active=false,consumed=false,restartRequired=false;
    FullPlayerRemoteState latest{};
    bool Begin(uint64_t p,uint64_t e,uint32_t g) {
        if(!p||!e||!g||restartRequired)return false;
        if(active)return peer==p&&epoch==e&&generation==g;
        if(consumed){restartRequired=true;return false;}
        peer=p;epoch=e;generation=g;sequence=0;received=0;latest={};active=true;
        leaseMs=full_player_input::kMovementLeaseMs;
        if(!++lease)++lease;
        return true;
    }
    bool Same(uint64_t p,uint64_t e,uint32_t g) const {
        return active&&!restartRequired&&p==peer&&e==epoch&&g==generation;
    }
    void Retire() {
        restartRequired=restartRequired||consumed;
        active=false;latest={};leaseMs=full_player_input::kMovementLeaseMs;if(!++lease)++lease;
    }
    // Called only after the full native retirement receipt is consumed. Exact
    // old identity/lease prevents a late receipt from reopening another peer.
    bool CompleteNativeRetirement(uint64_t p,uint64_t e,uint32_t g,uint32_t retiredLease) {
        if(active||!consumed||peer!=p||epoch!=e||generation!=g||lease!=retiredLease)return false;
        consumed=false;restartRequired=false;sequence=received=0;latest={};leaseMs=full_player_input::kMovementLeaseMs;
        if(!++lease)++lease;
        return true;
    }
    // now: the sample's mapped local capture time. sampleLeaseMs: how long it
    // may drive the copy (clamped to [250 ms, frame_window::kLeaseMaxMs]).
    bool Receive(uint64_t p,uint64_t e,uint32_t g,const FullPlayerRemoteState& in,uint32_t now,
                 uint32_t sampleLeaseMs=full_player_input::kMovementLeaseMs) {
        if(!Same(p,e,g)||!in.rootValid||!Point(in.root)||!in.input.sequence)return false;
        const auto window=(std::clamp)(sampleLeaseMs,full_player_input::kMovementLeaseMs,frame_window::kLeaseMaxMs);
        auto state=in;
        state.input.generation=g;state.input.lease=lease;state.input.capturedMs=now;
        if(!full_player_input::Valid(state.input,g,now,window)||
           (sequence&&static_cast<int32_t>(state.input.sequence-sequence)<=0))return false;
        // Paired mash belongs to BOTH native action incarnations. The movement
        // channel has no such identity and cannot inject it into a later grab.
        state.input.actions[15]=0x10;
        latest=state;leaseMs=window;sequence=state.input.sequence;++received;return true;
    }
    bool Fresh(uint32_t g,uint32_t now) const {
        return active&&!restartRequired&&g==generation&&full_player_input::CurrentLease(latest.input,lease)&&
            full_player_input::Valid(latest.input,g,now,leaseMs)&&latest.rootValid;
    }
    // At most late: without a fresh sample the copy keeps its held buttons (full_player_input::kStallAimMs), standing still.
    bool Recent(uint32_t g,uint32_t now) const {
        return active&&!restartRequired&&g==generation&&full_player_input::CurrentLease(latest.input,lease)&&
            latest.input.enabled&&full_player_input::Valid(latest.input,g,now,full_player_input::kStallAimMs)&&latest.rootValid;
    }
};
// How far apart in height two points of one walk can be: .75 m on the level, more along stairs and ramps. The flat .75 m of
// before cut both the steering and every correction on stairs: once the copy missed a flight nothing was allowed to help it for
// 3 s, and it came back over 6-8.6 m at once (HAB_AIRPORT).
constexpr float kLevelM=.75f,kSlope=.8f,kSlopeMaxM=3.f;
inline float Flat(const float a[3],const float b[3]){const float x=a[0]-b[0],z=a[2]-b[2];return std::sqrt(x*x+z*z);}
inline bool SameWalk(const float a[3],const float b[3]){
    return std::abs(a[1]-b[1])<=(std::min)(kLevelM+kSlope*Flat(a,b),kSlopeMaxM);
}
inline bool CanCorrect(const float root[3],const float desired[3],bool baseline) {
    return Point(root)&&Point(desired)&&Distance(root,desired)<=(baseline?8.f:16.f)&&
        (baseline?SameWalk(root,desired):std::abs(root[1]-desired[1])<=kLevelM);
}
// A copy that stopped beside its owner's spot. Steering follows the owner's stick, so at low fps a walk can end 0.4-0.75 m
// off, under the 0.75 m that corrects a moving copy, and stay there for as long as the owner stands (twin
// level_exit_lift_client: 0.74 m). Once the owner has stood still with nothing pressed
// (a correction lets go of held buttons), ONE correction closes it. One per rest: a copy that something keeps out of
// that spot (a door, another body) is not pulled at again until its owner moves.
constexpr float kRestDriftM=.35f,kRestMoveM=.05f;
constexpr uint32_t kRestMs=1500;   // the copy walks up to its owner meanwhile (WalkIn)
// Crouched is a stance, not something held: it rests too (it did not since the flag came into `peek`, and a crouched host's copy
// stayed 0.6 m off).
inline bool AtRest(const full_player_input::Frame& f){
    if(!f.enabled||f.lateral!=0||f.forward!=0||f.magnitude!=0||(f.peek&~(full_player_input::Frame::kCrouched|full_player_input::Frame::kNoRoom)))return false;
    for(unsigned i=0;i<41;++i)if(i!=15&&f.actions[i]!=0x10)return false;
    return true;
}
// The copy follows crouch presses. Its owner may be down or up without one (a vent's entrance, Chr_PlayerCrouch): what still differs after
// every press has arrived, for kStanceMs, is asked of the copy. An owner that is down in a vent was put there by the vent's script: at
// once then, or the copy got up inside the pipe for 0.7 s after the climb (partner_ways). Asked again only
// after the full wait.
constexpr uint32_t kStanceMs=700;
struct StanceAsk {
    uint32_t since=0;bool waiting=false,asked=false;
    bool Step(bool differs,uint8_t ownerPeek,uint32_t now){
        if(!differs){*this={};return false;}
        if(!waiting){waiting=true;since=now;}
        constexpr uint8_t kVent=full_player_input::Frame::kCrouched|full_player_input::Frame::kInVent;
        if(uint32_t(now-since)<((ownerPeek&kVent)==kVent&&!asked?0u:kStanceMs))return false;
        since=now;asked=true;return true;
    }
};
// Something about the copy's native controller reads wrong. It must last kLastingMs over at least kLastingSteps steps to count:
// "ten steps in a row", the rule for a while, was 0.07 s at 144 fps, and one slow step is no evidence either.
constexpr uint32_t kLastingMs=5000,kLastingSteps=10;
// A free copy this far from its owner's newest sample for this long hangs somewhere, also when it is on the way and less than kBehindMaxM late: placed.
// The sample is what it follows, so the link's own delay is not in this distance (map_open_host: 2.7 m for 1.2 s).
constexpr float kHangsM=1.5f;constexpr uint32_t kHangsMs=1000;
constexpr uint32_t kControllerLostMs=30000;   // a body without its controller for this long has lost it: only a new copy helps
struct Lasting {
    uint32_t since=0,steps=0;
    bool Step(bool wrong,uint32_t now,uint32_t ms=kLastingMs){
        if(!wrong){steps=0;return false;}
        if(!steps)since=now;
        if(steps<kLastingSteps)++steps;
        return steps>=kLastingSteps&&uint32_t(now-since)>=ms;
    }
};
// After corrections that did not hold, how long until the next one: each stops the copy's input for a moment.
inline uint32_t CorrectionPauseMs(uint32_t gaveUp){return gaveUp?gaveUp<4?3000u:10000u:1000u;}
struct RestDrift {
    float at[3]{};uint32_t since=0;bool any=false,spent=false;
    void Step(const float owner[3],bool still,uint32_t now){
        if(any&&still&&Distance(at,owner)<=kRestMoveM)return;
        std::memcpy(at,owner,12);since=now;any=still;spent=false;
    }
    bool Due(float error,uint32_t now) const {return any&&!spent&&error>kRestDriftM&&uint32_t(now-since)>=kRestMs;}
    void Spend(){spent=true;}
};
// A walking copy drifts off its owner's path (frame times, starts and stops differ) and nothing closed that under 0.75 m, where
// it is put back with a jerk. While its owner walks, its stick is turned a little towards where the owner was when it made the
// sample: at most kSteerPush of a full stick, the speed within kSteerSlow..kSteerFast of the owner's, so the gait stays the
// owner's. Yaw 0 looks along +z, +x is at +90 degrees; lateral + is right. False: the stick is left as it is.
constexpr float kSteerDeadM=.06f,kSteerPerM=.7f,kSteerPush=.35f,kSteerSlow=.75f,kSteerFast=1.2f,kSteerMaxM=4.f;
inline bool Steer(float& lateral,float& forward,float& magnitude,float heading,const float owner[3],const float copy[3]){
    const float m=std::sqrt(lateral*lateral+forward*forward);
    if(!(m>.1f)||!(magnitude>.1f)||!std::isfinite(heading)||!Point(owner)||!Point(copy)||!SameWalk(owner,copy))return false;
    const float ex=owner[0]-copy[0],ez=owner[2]-copy[2],d=std::sqrt(ex*ex+ez*ez);
    if(d<=kSteerDeadM||d>kSteerMaxM)return false;
    const float push=(std::min)(kSteerPush,(d-kSteerDeadM)*kSteerPerM)/d,s=std::sin(heading),c=std::cos(heading);
    const float x=lateral*c+forward*s+ex*push,z=-lateral*s+forward*c+ez*push,n=std::sqrt(x*x+z*z);
    if(!(n>.05f))return false;
    const float want=(std::min)((std::max)(n,m*kSteerSlow),(std::max)(m,(std::min)(m*kSteerFast,1.f))),k=want/n;
    lateral=(x*c-z*s)*k;forward=(x*s+z*c)*k;magnitude=(std::min)(magnitude*want/m,(std::max)(magnitude,1.f));
    return true;
}
// The owner's way: where its samples said it was, the newest 64 points at least kTrailStepM apart. The copy comes after its owner
// (the link, the packet's wait, every stop a correction makes), so while the owner walks its spot is always a stretch ahead. Judged
// by the distance to that spot a sprinting owner's copy is wrong again and again: put on the spot, it has stood still for that, is
// behind once more and cannot catch up (a full stick is as fast as its owner's). Judged by the way, a copy that is on it is only
// late, and lateness ends by itself when the owner stops.
constexpr float kTrailStepM=.08f;
// A way that crosses itself (an owner that weaves, sidesteps or circles): the pass it made 5-11 m ago can lie a few cm nearer than the one
// the copy is on. It was then steered along the old pass and put back as "too far behind" (twin sprint_ways).
// So every metre of lateness counts as this much distance.
constexpr float kLatePerM=.15f;
struct Trail {
    static constexpr unsigned kPoints=64;
    float at[kPoints][3]{},head[3]{};unsigned count=0,newest=0;uint32_t lease=0;bool any=false;
    void Reset(){count=0;any=false;}
    // jumped: a lift, a scene: no way leads there.
    void Add(uint32_t from,const float root[3],bool jumped){
        if(!Point(root))return;
        if(from!=lease||jumped){Reset();lease=from;}
        std::memcpy(head,root,12);any=true;
        if(count&&Distance(at[newest],root)<kTrailStepM)return;
        newest=count?(newest+1)%kPoints:0;std::memcpy(at[newest],root,12);if(count<kPoints)++count;
    }
    const float* Back(unsigned i) const {return at[(newest+kPoints-i)%kPoints];}   // 0: the newest
    // after: Back(after) comes next on the way (count: the head)
    struct Place {bool any=false;float off=0,behind=0;unsigned after=0;float spot[3]{};float past=0;bool joined=true;};   // past: beyond the end, along the last of the way; joined: SameWalk with it
    // The nearest place of the way, the later one of two about as near (an owner that turned back).
    Place Find(const float copy[3]) const {
        Place best;if(!any||!Point(copy))return best;
        best.any=true;best.off=Distance(copy,head);float score=best.off;std::memcpy(best.spot,head,12);best.after=count;
        float behind=0;const float* next=head;
        for(unsigned i=0;i<count;++i){
            const float* prev=Back(i);float d[3],dot=0,len=0;
            for(unsigned k=0;k<3;++k){d[k]=next[k]-prev[k];dot+=(copy[k]-prev[k])*d[k];len+=d[k]*d[k];}
            const float whole=std::sqrt(len),t=len>1e-8f?(std::min)((std::max)(dot/len,0.f),1.f):1.f;
            float spot[3];for(unsigned k=0;k<3;++k)spot[k]=prev[k]+d[k]*t;
            const float off=Distance(copy,spot),late=behind+whole*(1-t);
            if(off+late*kLatePerM<score-.05f){score=off+late*kLatePerM;best.off=off;best.behind=late;best.after=i?i-1:count;std::memcpy(best.spot,spot,12);}
            behind+=whole;next=prev;
        }
        if(best.after==count&&best.behind<=0)best.past=Beyond(copy);
        best.joined=SameWalk(copy,head);
        return best;
    }
    // How far `at` lies beyond the head, in the direction of the last kEndM of the way.
    static constexpr float kEndM=.3f;
    float Beyond(const float at_[3]) const {
        for(unsigned i=0;i<count;++i){
            const float* p=Back(i);const float x=head[0]-p[0],z=head[2]-p[2],d=std::sqrt(x*x+z*z);
            if(d<kEndM&&i+1<count)continue;
            return d>.05f?(std::max)(0.f,((at_[0]-head[0])*x+(at_[2]-head[2])*z)/d):0.f;
        }
        return 0;
    }
    // The point `metres` further along the way, at most its end.
    void Ahead(const Place& p,float metres,float out[3]) const {
        std::memcpy(out,p.spot,12);
        for(unsigned i=p.after;;--i){
            const float* next=i>=count?head:Back(i);const float d=Distance(out,next);
            if(d>=metres&&d>1e-6f){for(unsigned k=0;k<3;++k)out[k]+=(next[k]-out[k])*metres/d;return;}
            std::memcpy(out,next,12);metres-=d;
            if(i>=count)return;
            if(!i)i=count+1;
        }
    }
};
// When the walking copy is put beside its owner. `still`: how long the owner's root has not moved.
constexpr float kOffM=.75f,kBehindMaxM=3.f;
constexpr uint32_t kStoodMs=1500;
// Past the end of the way is not off it: its owner stopped from a sprint and the copy, which hears of it a sample and the link later, ran
// on. It walks back (WalkIn). Put back for it for a while (twin sprint_ways: .76 m, owner stopped 62 ms ago).
constexpr float kPastMaxM=1.5f;
// Far behind on the way and yet beside its owner: the owner wove back past it. No reason to put it there (twin sprint_ways:
// 3.25 m of way, 0.80 m apart; 5.90 and 1.13 m; after an outage 3.02 and 1.55 m, on its way back). Not from
// another floor (SameWalk knows heights only, no walls).
constexpr float kNearM=2.5f;
inline bool RanPast(const Trail::Place& p){return p.past>0&&p.past<=kPastMaxM&&p.off*p.off-p.past*p.past<=kOffM*kOffM;}
enum class Why : uint8_t { No, First, OffPath, Behind, Stands, Rest, Moved, Count };
static_assert(unsigned(Why::Count)==7);   // FullPlayerRemoteSnapshot::why
inline const char* WhyName(Why w){
    switch(w){case Why::First:return "first";case Why::OffPath:return "off its owner's path";case Why::Behind:return "too far behind";
    case Why::Stands:return "apart, its owner stands";case Why::Rest:return "beside its resting owner";
    case Why::Moved:return "its owner is elsewhere";default:return "none";}
}
inline Why Wrong(const Trail::Place& p,float error,uint32_t still){
    if(!(error>kOffM))return Why::No;
    if(!p.any||(p.off>kOffM&&!RanPast(p)))return Why::OffPath;
    if(p.behind>kBehindMaxM&&(error>kNearM||!p.joined))return Why::Behind;
    return still>=kStoodMs?Why::Stands:Why::No;
}
// `lease`: the copy was allowed one correction outside the envelope (its owner took a lift, or stood 0.8 s after an animation). Only while the
// ordinary corrections cannot reach (`inside`: CanCorrect) is that a reason of its own. It lives for 10 s, and for as long a copy that was only
// late was put on its owner's spot by the old 0.75 m rule: after every lever and save terminal (28 of 30 needless).
// A recovery goes back to where the copy stood, which is not on its owner's way.
inline Why Judge(bool lease,bool recovery,bool inside,bool climbs,const Trail::Place& p,float error,uint32_t still){
    if(lease&&(recovery||!inside))return error>kOffM?Why::Moved:Why::No;
    return climbs?Why::No:Wrong(p,error,still);
}
// Owner or copy: how fast it goes, and since when it stands (within kStandsM of one point; steps of a slow walk are under any limit
// set from one sample to the next).
constexpr float kStandsM=.1f;
struct Mover {
    float last[3]{},from[3]{},speed=0;uint32_t lastMs=0,stoodAt=0;bool any=false;
    void Step(const float root[3],uint32_t atMs,uint32_t now){
        if(!any){std::memcpy(last,root,12);std::memcpy(from,root,12);lastMs=atMs;stoodAt=now;any=true;return;}
        if(Distance(from,root)>kStandsM){std::memcpy(from,root,12);stoodAt=now;}
        const uint32_t dt=atMs-lastMs;if(int32_t(dt)<100)return;
        speed=dt>1000?0:Distance(last,root)*1000.f/float(dt);std::memcpy(last,root,12);lastMs=atMs;
    }
    uint32_t Still(uint32_t now) const {return any?now-stoodAt:0;}
};
// What the log says about corrections: one line each, at most one in kSayMs, and the counts once a minute while there are any.
constexpr uint32_t kSayMs=3000,kSumMs=60000;
struct Tally {
    uint32_t counts[unsigned(Why::Count)]{},unsaid=0,saidAt=0,sumAt=0,since=0;bool said=false;float worst=0;
    void Add(Why w,float metres){++counts[unsigned(w)];++since;if(metres>worst)worst=metres;}
    bool Say(uint32_t now){if(said&&uint32_t(now-saidAt)<kSayMs){++unsaid;return false;}said=true;saidAt=now;return true;}
    bool Sum(uint32_t now){if(!sumAt)sumAt=now?now:1;if(uint32_t(now-sumAt)<kSumMs)return false;sumAt=now?now:1;return since!=0;}
    void Summed(){since=0;worst=0;}
    uint32_t Of(Why w) const {return counts[unsigned(w)];}
};
// A late copy goes the way its owner went, not the way its owner goes now: with its owner's own stick it turns a corner as far
// before the corner as it is behind, into the wall or past the stairs. The body keeps looking where its owner looks.
// From Steer into Follow bit by bit up to kFollowFullM: a sprinter 75 ms late is .3 m behind, right at the limit, and where its owner slid along
// a wall its copy's body turned 20 degrees and back on every other sample (twin move_seen_swapped, after_device). Wider than this it cuts corners.
constexpr float kFollowM=.35f,kFollowFullM=.55f,kFollowOffM=1.5f,kFollowAheadM=.5f;
// (x, z): a direction in the world, its length the speed. Into a stick for a body that looks along `heading`.
inline void Stick(float x,float z,float heading,float& lateral,float& forward){
    const float s=std::sin(heading),c=std::cos(heading);lateral=x*c-z*s;forward=x*s+z*c;
}
// Past its owner: it goes on with its owner's stick while the owner itself is slower than that stick (the end of a ladder's exit, a
// wall only the owner touches). Slower the further ahead it is; for a while never under three quarters (0.77 m past the top of
// a ladder, then put back; twin ladder_both).
constexpr float kAheadM=.2f,kAheadStopM=.4f,kAheadSlowest=.1f;
inline float AheadScale(float lateral,float forward,float heading,const float owner[3],const float copy[3]){
    const float m=std::sqrt(lateral*lateral+forward*forward);if(!(m>.05f))return 1;
    const float s=std::sin(heading),c=std::cos(heading),x=(lateral*c+forward*s)/m,z=(-lateral*s+forward*c)/m;
    const float ahead=(copy[0]-owner[0])*x+(copy[2]-owner[2])*z;
    return ahead<=kAheadM?1.f:(std::max)(kAheadSlowest,1-(ahead-kAheadM)/kAheadStopM);
}
inline bool Follow(float& lateral,float& forward,float& magnitude,float heading,const Trail& trail,const float copy[3]){
    const float m=std::sqrt(lateral*lateral+forward*forward);
    if(!trail.any||!(m>.1f)||!(magnitude>.1f)||!std::isfinite(heading))return false;
    const auto p=trail.Find(copy);
    if(!p.any||p.off>kFollowOffM||p.behind<=kFollowM||!SameWalk(p.spot,copy)){
        const float slow=p.behind<=kFollowM&&SameWalk(trail.head,copy)?AheadScale(lateral,forward,heading,trail.head,copy):1.f;
        const bool steered=Steer(lateral,forward,magnitude,heading,trail.head,copy);
        if(slow>=1)return steered;
        lateral*=slow;forward*=slow;magnitude*=slow;return true;
    }
    float to[3];trail.Ahead(p,kFollowAheadM,to);
    const float x=to[0]-copy[0],z=to[2]-copy[2],d=std::sqrt(x*x+z*z);
    if(!(d>.05f))return false;
    const float want=(std::max)(m,(std::min)(m*kSteerFast,1.f));
    float side=lateral,ahead=forward,size=magnitude;
    Stick(x/d*want,z/d*want,heading,lateral,forward);
    if(p.behind<kFollowFullM){
        Steer(side,ahead,size,heading,trail.head,copy);
        const float w=(p.behind-kFollowM)/(kFollowFullM-kFollowM),l=side+(lateral-side)*w,a=ahead+(forward-ahead)*w,n=std::sqrt(l*l+a*a);
        if(n>.05f){lateral=l/n*want;forward=a/n*want;}      // opposite ways: the way's
    }
    magnitude=(std::min)(magnitude*want/m,(std::max)(magnitude,1.f));
    return true;
}
// The engine sprints only while the body runs within 67.5 degrees of where its player looks (24BB10; for the copy that is its
// owner's view, full_player_ownership.cpp CameraFacing). A copy that follows the way round a corner would leave that cone with its
// stick turned, so while it sprints it keeps its owner's stick and is turned itself by the same angle: the direction in the world is
// the same. Returned: what to add to its heading and body yaw.
inline float TurnInstead(float& lateral,float& forward,float ownerLateral,float ownerForward){
    const float m=std::sqrt(lateral*lateral+forward*forward),o=std::sqrt(ownerLateral*ownerLateral+ownerForward*ownerForward);
    if(!(m>.05f)||!(o>.05f))return 0;
    const float turn=std::remainder(std::atan2(lateral,forward)-std::atan2(ownerLateral,ownerForward),6.2831853f);
    lateral=ownerLateral/o*m;forward=ownerForward/o*m;return turn;
}
// The owner stopped and its copy has a last stretch to go: it walks it, once per stop. What it cannot walk in kRestMs, RestDrift does.
constexpr float kWalkInFromM=.3f,kWalkInToM=.12f;
struct WalkIn {
    float to[3]{};bool on=false,done=false,any=false;uint32_t since=0,walks=0;
    bool Step(float& lateral,float& forward,float& magnitude,float heading,const Trail& trail,const float copy[3],uint32_t now){
        if(lateral!=0||forward!=0||magnitude!=0||!trail.any){on=done=any=false;return false;}
        if(!any||Distance(to,trail.head)>kRestMoveM){std::memcpy(to,trail.head,12);any=true;on=done=false;since=now;}
        if(done||!Point(copy)||!std::isfinite(heading))return false;
        const auto p=trail.Find(copy);const float left=Flat(copy,trail.head);const bool late=uint32_t(now-since)>=kRestMs;
        if(late||p.off>kFollowOffM||!SameWalk(p.spot,copy)||left<(on?kWalkInToM:kWalkInFromM)||left>kBehindMaxM){
            if(on||late)done=true;
            on=false;return false;}
        float at[3];trail.Ahead(p,kFollowAheadM,at);
        const float x=at[0]-copy[0],z=at[2]-copy[2],d=std::sqrt(x*x+z*z);if(!(d>.02f))return false;
        if(!on){on=true;++walks;}
        const float speed=(std::min)(1.f,.35f+.5f*left);
        magnitude=speed;Stick(x/d*speed,z/d*speed,heading,lateral,forward);
        return true;
    }
};
// The owner's button edges reach the copy in order, one per native update. Queued behind a late packet or an equipment
// change they arrive together, and "raise the gun" and "fire" one frame apart is a trigger pulled with the gun down: the
// native action ignores it and the shot never happens on the host, where hits are decided (twin shots_client_steamlike: 4 of 6 lost). So each edge waits as long after the previous one as its owner did, up to
// kEdgeSpacingMaxMs: a longer pause changes nothing for the native action, and lets the copy catch up.
constexpr uint32_t kEdgeSpacingMaxMs=450;
// The last thing consumed was retired, not applied, nothing is queued, and the owner's movement sample is not ahead of it.
inline bool LetsGo(unsigned queued,uint32_t retired,uint32_t applied,uint32_t sampleRevision){
    return !queued&&static_cast<int32_t>(retired-applied)>0&&static_cast<int32_t>(retired-sampleRevision)>=0;
}
// A correction (or a second without samples) lets go of every button of the copy, and its owner's presses travel only once: a sprint
// held through it was over on the copy, which walked behind its running owner until it was put back again, and lost it again. So once every edge up to this sample is behind the copy, it holds again what its owner still holds: the level,
// never a press. Slot 15 (mash) has its own owner.
constexpr uint8_t kReleased=0x10,kHeldBit=2,kPressBit=1;
constexpr unsigned kSprintSlot=8;                    // 279DC5 tests its held bit, no press
// The aim (pad LT) holds these two; without them the gun stayed down after 1.5 s without samples and the owner's next shot never
// happened on the host (twin aim_held, 3 of 3). The trigger (11, 14) is not here: nothing fires by itself.
constexpr unsigned kAimSlots[2]={10,37};
constexpr uint64_t kHoldsAgain=1ull<<kSprintSlot|1ull<<kAimSlots[0]|1ull<<kAimSlots[1];    // the others wait for their owner's next press
// The motion tracker is out only while its button is held (27A590 tests +73C bit 1), so after a correction the copy put it away for good
// (after a device, down for good). [spawn] remote_hand.
constexpr unsigned kTrackerSlot=28;constexpr uint64_t kTrackerAgain=1ull<<kTrackerSlot;
inline bool HoldsAgain(unsigned slot,uint8_t owner,uint8_t copy,unsigned queued,uint32_t consumed,uint32_t sampleRevision,uint64_t slots){
    return slot!=15&&(slots>>slot&1)&&(owner&kHeldBit)&&copy==kReleased&&!queued&&static_cast<int32_t>(consumed-sampleRevision)>=0;
}
// With its owner's spacing kept, a copy that was held once (its own animation, a late link) stayed that much behind for as long as its
// owner did anything: half the presses of a minute came 550 ms late, looks 2 to 8 s. So an edge that is late already keeps only kEdgeSpacingLateMs, except around the trigger
// (Quiet): what the trigger does depends on how long the gun has been up, and a throw needs the aim until it has left the hand.
constexpr uint32_t kEdgeLateMs=400,kEdgeSpacingLateMs=50;
using full_player_input::kTriggerSlots;
// A copy without samples for a second lets go of the trigger. The edges that come late then still say "held" for a trigger its owner may
// long have let go of: the copy fired a second burst 1.6 s after its owner had stopped (twin weapon_flamethrower_client; 0.10.15 too, 1.2 s). A late edge pulls the trigger only with a press.
inline uint8_t LateTrigger(unsigned slot,uint8_t owner,uint8_t copy,uint32_t lateMs){
    return (slot==kTriggerSlots[0]||slot==kTriggerSlots[1])&&lateMs>=kEdgeLateMs&&lateMs<0x7FFFFFFFu&&!(owner&kPressBit)&&!(copy&kHeldBit)?kReleased:owner;
}
// What an edge changes of the buttons the copy last took. look: nothing at all, its owner's item changed. buttons: one that may act on
// the item in the hand goes down or up, so it waits for its owner's look to be on the copy; a look or sprint does not. The release
// too: the look with one round less waits for the copy's own shot, and a trigger let go before that lost the bolt gun's shot after a
// silent link (twin weapons_client).
struct EdgeKind {bool look=false,buttons=true,trigger=true;};
// While its hands reload or use an item (copy_hands.h) the copy takes its owner's looks only afterwards, but its buttons go on in their owner's time:
// the X whose release waited for a look stayed down, and the copy loaded round after round its owner had not (twin busy_walk_client: 2 and 5 rounds for 1 and 3, the next shot missing). Only the trigger waits a moment for hands that are nearly done: its
// owner's were done when it pulled it, or it pulled for nothing, as here.
struct BusyHands {
    static constexpr uint32_t kTriggerMs=250;
    uint32_t since=0;bool waits=false;
    // An edge that would wait for its owner's look: may it go now?
    bool Goes(EdgeKind kind,uint32_t now){
        if(!kind.trigger)return true;
        if(!waits){waits=true;since=now;}
        return uint32_t(now-since)>=kTriggerMs;
    }
    void Applied(){waits=false;}
};
struct EdgePacer {
    uint32_t catchUpMs=kEdgeLateMs;     // [net] edge_catch_up_ms: this late, an edge away from the trigger keeps only kEdgeSpacingLateMs
    uint32_t captured=0,applied=0,triggerAt=0;bool any=false,fired=false,known=false;
    uint8_t last[41]{};uint8_t enabled=0;
    EdgeKind Kind(const uint8_t (&actions)[41],uint8_t on) const {
        EdgeKind k{true,false,false};
        for(unsigned i=0;i<41;++i){if(i==15)continue;
            const bool down=(actions[i]&(kPressBit|kHeldBit))!=0,was=known&&(last[i]&(kPressBit|kHeldBit))!=0,pressed=(actions[i]&kPressBit)!=0||(down&&!was);
            const bool trigger=i==kTriggerSlots[0]||i==kTriggerSlots[1];
            if(pressed||down!=was){k.look=false;k.trigger|=trigger;k.buttons|=i!=kSprintSlot;}}
        if(!known||on!=enabled)k.look=false;
        return k;
    }
    bool Due(uint32_t capturedMs,uint32_t now,EdgeKind kind={}) const {
        if(!any)return true;
        const uint32_t apart=capturedMs-captured,since=now-applied,late=now-capturedMs;
        if(apart>0x7FFFFFFFu)return true;   // not after the previous one: a new epoch, or a re-stamped packet
        const bool quiet=kind.trigger||(fired&&uint32_t(now-triggerAt)<kEdgeSpacingMaxMs);
        uint32_t wait=apart<kEdgeSpacingMaxMs?apart:kEdgeSpacingMaxMs;
        if(!quiet&&late<0x7FFFFFFFu&&late>=catchUpMs){if(kind.look)return true;if(wait>kEdgeSpacingLateMs)wait=kEdgeSpacingLateMs;}
        return since>=wait;
    }
    void Applied(uint32_t capturedMs,uint32_t now){captured=capturedMs;applied=now;any=true;}
    void Applied(uint32_t capturedMs,uint32_t now,const uint8_t (&actions)[41],uint8_t on){
        if(Kind(actions,on).trigger){triggerAt=now;fired=true;}
        std::memcpy(last,actions,41);enabled=on;known=true;Applied(capturedMs,now);}
    void Reset(){const auto keep=catchUpMs;*this={};catchUpMs=keep;}
};
// --- Native relocations (lift rides, scripted teleports) ---------------------
// A Lift_logic_Large ride teleports its occupants 10-13 m (two fake cars, the
// player by SetPosition, NPCs by ApplyRelativeTransform), only on the machine
// whose player used the lift. Its owner then reports a root that jumped farther
// between two samples than any locomotion can, or this machine's own lift moved
// the copy without its owner. Either way the ordinary envelope above (8 m, and
// 0.75 m vertical) would leave the copy "alive, desynced" on the wrong floor.
// A relocation grants ONE bounded correction outside the envelope, to the
// owner's reported root, under a short lease. If that correction cannot be
// verified (the destination's zone may not be streamed in here), the copy is
// put back where it stood, once, and the lease ends: never worse than before.
constexpr float kRelocationJumpM=3.f;        // at least this far in one step
constexpr float kRelocationSpeedMps=12.f;    // and faster than this over the sample interval (sprint ~6 m/s)
// Never re-place farther than this: a sanity cap on the owner's reported root, not a gameplay limit. A whole level is
// under 300 m across; at 64 m a friend pulled into a scene from its far end (scene_gather) left its copy behind for
// good (twin ladder_hub: 72 m, both leases expired unused).
constexpr float kRelocationMaxM=400.f;
// A copy that fell out of the world is not far away, it is below: 461 m after 8 s, and the cap then kept it there.
constexpr float kFellM=30.f;                 // lower than any lift or ladder goes at once
inline bool Reaches(const float root[3],const float desired[3]){
    return Point(root)&&Point(desired)&&(Distance(root,desired)<=kRelocationMaxM||(root[1]<desired[1]-kFellM&&Flat(root,desired)<=kRelocationMaxM));
}
constexpr uint32_t kRelocationLeaseMs=10000; // a granted relocation must be applied within this
constexpr uint32_t kRelocationOwnCorrectionMs=1500; // the copy's own reset is not a relocation
constexpr uint32_t kRelocationOwnerGraceMs=1000;    // this machine moved the copy first (its lift): the owner's own move is on its way
constexpr uint32_t kRelocationCooldownMs=15000;     // after a recovered (failed) relocation
inline bool IsRelocation(const float from[3],const float to[3],uint32_t dtMs){
    if(!Point(from)||!Point(to))return false;
    const float d=Distance(from,to);
    return d>=kRelocationJumpM&&d<=kRelocationMaxM&&d>kRelocationSpeedMps*float(dtMs)/1000.f;
}
struct RelocationLease {
    enum class Cause : uint8_t { None, Owner, Copy, Recovery };
    Cause cause=Cause::None;
    bool active=false;
    uint32_t grantedAt=0,cooldownUntil=0;
    uint32_t granted=0,applied=0,verified=0,recovered=0,expired=0;
    float jump=0;
    float origin[3]{};  // where the copy stood when the relaxed reset was issued
    bool hasOrigin=false;
    bool inFlight=false;   // a relaxed reset is issued and not verified yet
    bool regranted=false;  // ... and a newer relocation was granted meanwhile: verifying that reset must not spend it
    static const char* Name(Cause c){
        switch(c){case Cause::Owner:return "owner";case Cause::Copy:return "copy";case Cause::Recovery:return "recovery";default:return "none";}
    }
    bool CoolingDown(uint32_t now) const {return cooldownUntil&&static_cast<int32_t>(cooldownUntil-now)>0;}
    bool Grant(Cause c,float distance,uint32_t now){
        if(c==Cause::None||CoolingDown(now))return false;
        // A second jump while a relaxed reset is in flight keeps that reset's
        // origin: it is still the last point the copy is known to stand on.
        const bool keepOrigin=active&&hasOrigin&&cause!=Cause::Recovery;
        if(inFlight)regranted=true;
        cause=c;active=true;grantedAt=now;jump=distance;hasOrigin=keepOrigin;++granted;return true;
    }
    bool Live(uint32_t now) const {return active&&uint32_t(now-grantedAt)<=kRelocationLeaseMs;}
    // Outside the ordinary envelope: only under a live lease, bounded. A copy this machine moved itself first
    // waits kRelocationOwnerGraceMs: its owner normally follows, and pulling it back would undo the ride.
    bool Allows(const float root[3],const float desired[3],uint32_t now) const {
        if(cause==Cause::Copy&&uint32_t(now-grantedAt)<kRelocationOwnerGraceMs)return false;
        return Live(now)&&Reaches(root,desired);
    }
    void Expire(uint32_t now){if(active&&!Live(now)){active=false;++expired;}}
    // The relaxed native reset was issued from `from` (the copy's root then).
    void Applied(const float from[3]){if(!hasOrigin){std::memcpy(origin,from,12);hasOrigin=true;}inFlight=true;regranted=false;++applied;}
    // Verified at the destination: the lease is spent, unless the owner relocated again while this reset was in
    // flight (lift ride by the friend): that grant still needs its own reset.
    void Verified(){
        inFlight=false;if(!active)return;++verified;
        if(regranted){regranted=false;hasOrigin=false;return;}
        active=false;
    }
    // Its owner is on a ladder now: a lease nobody used yet would put the copy between two rungs, and it falls to the foot
    // (HAB_AIRPORT, twice).
    void Unspent(){if(active&&!inFlight&&!hasOrigin&&cause==Cause::Owner){active=false;++expired;}}
    // Its owner's next step on a ladder began while a reset was under way: from here on the animation puts the copy where it belongs. Checked
    // against the old destination that "did not hold", and the recovery threw the copy to the foot (twice).
    void Overtaken(){if(active)++expired;active=inFlight=regranted=hasOrigin=false;}
    // The body has another native controller now: whatever was under way was the old one's, and it may have to come from anywhere.
    void Again(float distance,uint32_t now){active=inFlight=regranted=hasOrigin=false;cooldownUntil=0;Grant(Cause::Owner,distance,now);}
    // The destination did not hold: aim one recovery reset at the origin, then stop. Not at a point it was falling through.
    bool BeginRecovery(uint32_t now,const float* desired=nullptr){
        if(!active||!hasOrigin||cause==Cause::Recovery||(desired&&origin[1]<desired[1]-kFellM))return false;
        cause=Cause::Recovery;grantedAt=now;inFlight=regranted=false;return true;
    }
    void Recovered(uint32_t now){active=inFlight=regranted=false;++recovered;cooldownUntil=now+kRelocationCooldownMs;if(!cooldownUntil)cooldownUntil=1;}
    // Not even the recovery held: the copy stays where it is, and nothing is tried for the cooldown.
    void Drop(uint32_t now){if(active)++expired;active=inFlight=regranted=hasOrigin=false;cooldownUntil=now+kRelocationCooldownMs;if(!cooldownUntil)cooldownUntil=1;}
    // Where a relaxed correction goes: the owner's root, or the origin while recovering.
    const float* Destination(const float owner[3]) const {return cause==Cause::Recovery&&hasOrigin?origin:owner;}
};
// A relocation the jump test cannot see: no samples while it happened (a story scene stops the owner's action service
// for 38 s and walks it 40 m), so the first sample after the gap reads as walking speed.
// The copy would stay where it was for good. Once fresh samples have put the owner outside the ordinary envelope for
// kDesyncMs without a lease doing anything about it, that is a relocation too.
constexpr uint32_t kDesyncMs=3000;
constexpr uint32_t kDesyncWalkMs=500;     // no ladder, vent or animation of its owner lately: nothing else will bring the copy there (1200 until 0.10.19)
// This machine's world stood still for kStoodStillMs, its owner's did not (12 s in the host's map, the friend 8.6 m on, 2 s more
// until its copy stood at the door it wanted open): what is outside the envelope in the first kResumedMs is placed after kDesyncResumedMs.
constexpr uint32_t kStoodStillMs=500,kResumedMs=2000,kDesyncResumedMs=100;
constexpr uint32_t kTraversalLatelyMs=5000,kClimbingMs=2500;   // since its owner's newest cue; a ladder's come every 0.8 s, its exit takes 2 s
// ... and it may rest there as long as it likes, or take 2.6 s to get on: it is on the ladder until its cue says that is over (WorldEnd). Unless it is seen
// somewhere else, this far beside the place of the cue: then the end was never told.
constexpr float kOffLadderM=1.5f;
inline bool StillClimbs(const float at[3],const float root[3],uint32_t sinceCue){
    const float x=root[0]-at[0],z=root[2]-at[2];return sinceCue<kClimbingMs||x*x+z*z<kOffLadderM*kOffLadderM;
}
struct DesyncWatch {
    uint32_t since=0;bool outside=false;
    // Every physics pass. True: grant a relocation now (and start over).
    bool Step(bool fresh,bool outsideEnvelope,bool leaseLive,uint32_t now,uint32_t after=kDesyncMs){
        if(!fresh||!outsideEnvelope||leaseLive){outside=false;return false;}
        if(!outside){outside=true;since=now;return false;}
        if(uint32_t(now-since)<after)return false;
        outside=false;return true;
    }
};
inline bool PhysicsAgrees(const float root[3],const float physical[3]) {
    return Point(root)&&Point(physical)&&Distance(root,physical)<=.5f;
}
struct NeutralFence {
    uint32_t observed=0;
    bool pending=false;
    void Queue(uint32_t completed){observed=completed;pending=true;}
    bool Ready(uint32_t completed) const {return pending&&completed!=observed;}
    void Clear(){pending=false;}
};
// Pin every shape touched by the real 3ECCA0 reset, including the optional
// shapes. Replacement with another apparently compatible object revokes it.
struct Controller {
    uint32_t entry=0,wrapper=0,physical=0;
    uint32_t shapes[14]{},vtables[14]{};
    template<class Read> bool ReadCurrent(uintptr_t base,uintptr_t body,Read read) {
        *this={};bool ok=true;
        auto word=[&](uintptr_t at){uint32_t v=0;if(!at||!read(at,&v))ok=false;return v;};
        unsigned count=0;
        for(unsigned i=0;i<18;++i){const auto slot=base+0x1307A48+i*0xB0;if(word(slot)==body){entry=static_cast<uint32_t>(slot);++count;}}
        if(count!=1||!entry||!(word(entry+0xA8)&0xFF))return false;
        wrapper=word(entry+12);physical=wrapper?word(wrapper+16):0;
        if(!physical||word(physical)!=base+0x1013974)return false;
        for(unsigned i=0;i<14;++i){
            const auto shape=i==0?physical:(i==1?word(entry+0x44):word(entry+0x14+(i-2)*4));
            shapes[i]=shape;
            if(!shape){if(i<2)return false;continue;}
            vtables[i]=word(shape+0xE0);
            if(!word(shape+8)||!vtables[i]||!word(vtables[i]+0x30)||!word(vtables[i]+0x40))return false;
        }
        return ok;
    }
    // The very same objects. Their motions (vtables: the word at +E0) may differ: a body that leaves the physics world is set to "keyframed" in place.
    bool SameObjects(const Controller& o) const {
        return entry==o.entry&&wrapper==o.wrapper&&physical==o.physical&&!std::memcmp(shapes,o.shapes,sizeof(shapes));
    }
    bool Same(const Controller& o) const {
        return entry==o.entry&&wrapper==o.wrapper&&physical==o.physical&&
            !std::memcmp(shapes,o.shapes,sizeof(shapes))&&!std::memcmp(vtables,o.vtables,sizeof(vtables));
    }
};
}
