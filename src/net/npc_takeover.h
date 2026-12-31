#pragma once
#include <algorithm>
#include <cstdint>

// Client: an NPC the host streams that has a body here, alive, and is still not the host's replica. Whatever the reason: the player sees a Joe
// standing or walking somewhere else and is struck by one that is not there. So a second is
// the limit. Then everything that speaks against this body is dropped and it is taken over (Force, twice); if that does not help, it is removed and
// made anew by the host-driven spawn (Rebuild); and so on, a Rebuild at most every 10 s, never given up. The channel (npc_position_channel.cpp
// PositionTakeover) does what the ladder says; no engine call here.
namespace aimp::npc_takeover {
constexpr uint32_t UnboundMs=1000,RetryMs=1000,RebuildMs=10000;
constexpr unsigned Forces=2;
// Further off than this from the host's place, an authored activity here is not the scene the host's NPC plays, and may be ended.
constexpr float SameSceneM=2.0f;
enum class Seen:uint8_t {
    Bound,      // the host's replica
    Unbound,    // a living body that is not
    Absent,     // no body, or one that is being removed: the host-driven spawn's affair
    Paused      // nothing can be said or done now: the world stands still, no fresh state, an admission under way
};
enum class Step:uint8_t {None,Force,Rebuild};
struct Ladder {
    uint32_t body=0,since=0,next=0,last=0,rebuiltAt=0;unsigned forced=0,forces=0,rebuilds=0;
    // id: the local character's. dead: what is here is a corpse, nothing to take over. busy: it plays an authored activity where the host's NPC is, so it is left in peace (Force ends nothing of it).
    Step Tick(Seen seen,uint32_t id,bool dead,bool busy,uint32_t now){
        const uint32_t passed=last?uint32_t(now-last):0;last=now?now:1;
        if(seen==Seen::Bound){const auto keep=last;*this={};last=keep;return Step::None;}
        if(seen==Seen::Paused){if(since){since+=passed;next+=passed;}return Step::None;}
        if(!since)since=last;
        if(seen==Seen::Absent){body=0;return Step::None;}
        if(id!=body){body=id;forced=0;next=now+UnboundMs;return Step::None;}
        if(int32_t(now-next)<0)return Step::None;
        if(!dead&&forced<Forces){++forced;++forces;next=now+RetryMs;return Step::Force;}
        if(busy){next=now+RetryMs;return Step::None;}
        if(rebuilds&&uint32_t(now-rebuiltAt)<RebuildMs){next=rebuiltAt+RebuildMs;return Step::None;}
        ++rebuilds;rebuiltAt=now;forced=0;next=now+RebuildMs;return Step::Rebuild;
    }
    uint32_t Waited(uint32_t now)const{return since?uint32_t(now-since):0;}
};
}
