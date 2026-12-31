#pragma once
#include <cmath>
#include <cstdint>

// When the second Alien ([spawn] second_alien) comes, whom it hunts, when it goes. Pure rules: no engine, no clock of its own.
// tools\test_second_alien_hunt.cpp plays whole hours of it; game/second_alien.cpp reads the world and does what Out says.
//
// It is to frighten two players, not to double the odds against one. So: it lives in the vents, hunts for a while, and goes back; it takes the
// player the story's own Alien is not after; after any catch, and while a player is down, it stays away. Measured (two standing
// players, no rules): 4 catches in 4 minutes against 2 by one Alien, and side by side both players were down within 5 s.
namespace aimp::second_alien {
// --- numbers, each with its reason ---
constexpr uint32_t kFirstMs=90000;       // after a load, a friend's arrival or the story Alien's own: the first minute and a half belong to the story
constexpr uint32_t kAgainMs=120000;      // after it had to leave the world: long enough that its coming is news again
constexpr uint32_t kSettleInMs=15000;    // new in the vents: the friend's copy of it takes 3 to 4 s to bind; the rest is suspense
constexpr uint32_t kSettleMoveMs=6000;   // the same after a move to another vent: only what the friend's copy needs
constexpr uint32_t kMoveMs=8000;         // in the vents and too near to come out: it goes to a vent farther away (nobody sees it go)
constexpr uint32_t kOutMs=40000;         // let out and still in the vents: the same (it found no way out here)
constexpr unsigned kMoves=3;             // so often in a row, then it rests
constexpr uint32_t kHuntMinMs=20000;     // back in a vent by itself after this long in the open: that was the hunt
constexpr uint32_t kRestMs=60000;        // between two hunts: the director's own back-off (30 s) twice, one for each player
constexpr uint32_t kHuntMs=100000;       // one hunt: one approach of the game's own director (60 s at MEDIUM) and its "deemed" time (35 s)
constexpr uint32_t kCatchRestMs=60000;   // after a catch by either Alien
constexpr uint32_t kUpAgainMs=20000;     // both on their feet again: time to leave the place
constexpr uint32_t kOtherGrabMs=10000;   // the other Alien begins no attack this long after a catch: the catch itself plays about 6 s
constexpr uint32_t kStickMs=5000;        // whom the story's Alien hunted a moment ago it still hunts: its selection flickers at corners
constexpr uint32_t kCrowdMs=4000;        // both Aliens at one player for this long: ours goes
constexpr uint32_t kLockerMs=20000;      // near an occupied cupboard, all in all per hide: one Alien alone was within 6 m for 30 s
constexpr uint32_t kStoryGoneMs=5000;    // the story's Alien is not there: between two lives, or over
constexpr uint32_t kOutCapMs=10000;      // it must go and is seen: it runs for a vent this long at most
constexpr uint32_t kLeaveCapMs=45000;    // found no way into a vent: taken out as soon as nobody can see it
constexpr uint32_t kArriveCapMs=20000;   // asked for and not there
constexpr float kNearM=15.0f;            // it never comes out nearer to either player
constexpr float kSpareM=3.0f;            // ... and it is let out only with this much more, for the way to the exit
constexpr float kComeM=25.0f;            // it appears (in a vent) at least this far away
constexpr float kCrowdM=8.0f;            // the director's own "up close" (2CEC00)
constexpr float kLockerM=6.0f;
constexpr float kSeenM=35.0f,kSeenFloorM=4.0f,kSeenAnyM=12.0f;   // may be seen: on this floor within 35 m, or anywhere within 12 m

enum class Phase : uint8_t {Away,Arriving,Vents,Hunting,Leaving};
inline const char* Name(Phase p){switch(p){case Phase::Arriving:return "arriving";case Phase::Vents:return "vents";
    case Phase::Hunting:return "hunting";case Phase::Leaving:return "leaving";default:return "away";}}
struct Player {bool there=false,down=false,hides=false;float at[3]{};};
struct Alien {bool there=false,hidden=false,grabs=false;uint8_t target=0;float at[3]{};};   // target: 0 nobody, 1 the host's player, 2 the friend's
struct In {
    uint32_t now=0,world=0;            // world: changes with every load
    bool on=false;                     // the option, a host, a friend that plays, a mission with a spare
    const char* gone=nullptr;          // it must not be in the world at all (a film, a scene, a level change)
    const char* calm=nullptr;          // it stays in the vents, or leaves for them (a lift, a save station, a scripted Alien, no room)
    bool scene=false;                  // `gone` cannot wait for a vent
    bool alone=false;                  // [spawn] alien_everywhere: the story has none here, `story` stays empty
    bool spot=false;                   // a place in the vents is known, far enough from both
    Player players[2];Alien story,own;
};
// prey: whom it hunts. toward: whose direction its search takes. harmless: it may begin no attack. In the vents of a hunt it has its prey but may
// not attack: the search that brings an Alien out of the vents (STALK, ALIEN_BEHAVE.XML) runs only with a target that is an enemy and a player;
// without one it sat in its vent for ten minutes. That search keeps 20 m from its target at first.
struct Out {bool come=false,remove=false,harmless=true,withdraw=true;uint8_t prey=0,toward=0;};

inline float Dist(const float a[3],const float b[3]){const float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return std::sqrt(x*x+y*y+z*z);}
inline bool MaySee(const Player& p,const Alien& a){
    if(!p.there||!a.there||a.hidden)return false;
    const float d=Dist(p.at,a.at);return d<kSeenAnyM||(d<kSeenM&&std::fabs(p.at[1]-a.at[1])<kSeenFloorM);}

struct Hunt {
    Phase phase=Phase::Away;uint32_t since=0,world=0,readyAt=0,quietUntil=0,upSince=0,storyLost=0,outSince=0;
    uint32_t preyLost=0,crowdSince=0,lockerMs=0,last=0;uint32_t nearSince=0,openMs=0;unsigned moves=0;bool moving=false;uint8_t prey=0,hunted=0;bool began=false,wasDown=false,wasGrab[2]{};
    // for the table
    uint32_t arrivals=0,hunts[3]{},huntMs[3]{},catches[2]{},switches=0,moved=0;const char* why="off";

    static bool Past(uint32_t now,uint32_t at){return int32_t(now-at)>=0;}
    void Go(Phase p,uint32_t now,const char* reason){phase=p;since=now;why=reason;crowdSince=nearSince=0;if(p!=Phase::Hunting)prey=0;}
    // To another vent: out of the world here, and in again as soon as a place is known.
    void Move(uint32_t now,const char* reason,Out& out){moving=true;++moved;out.remove=true;Go(Phase::Away,now,reason);readyAt=now+2000;}
    void Quiet(uint32_t until){if(int32_t(until-quietUntil)>0)quietUntil=until;}
    // Whom it may hunt now: up, not in a cupboard already, not the story Alien's. With two to choose from, the one it has hunted less.
    uint8_t Choose(const In& in)const{
        uint8_t best=0;
        for(uint8_t p=1;p<=2;++p){const auto& x=in.players[p-1];
            if(!x.there||x.down||x.hides||p==hunted)continue;
            if(!best||huntMs[p]<huntMs[best])best=p;}
        return best;}
    Out Step(const In& in){
        const uint32_t now=in.now,dt=last&&uint32_t(now-last)<1000?now-last:0;last=now;
        if(!began||in.world!=world){const auto keep=*this;*this={};world=in.world;began=true;arrivals=keep.arrivals;switches=keep.switches;moved=keep.moved;
            for(unsigned i=0;i<3;++i){hunts[i]=keep.hunts[i];huntMs[i]=keep.huntMs[i];}for(unsigned i=0;i<2;++i)catches[i]=keep.catches[i];
            readyAt=now+kFirstMs;quietUntil=now;upSince=now;since=now;last=now;}
        // Whom the story's Alien hunts, for a moment longer than it says so.
        if(in.story.target){hunted=in.story.target;preyLost=now;}else if(hunted&&uint32_t(now-preyLost)>=kStickMs)hunted=0;
        const bool grab[2]={in.story.there&&in.story.grabs,in.own.there&&in.own.grabs};
        for(unsigned i=0;i<2;++i){if(grab[i]&&!wasGrab[i]){++catches[i];Quiet(now+kCatchRestMs);}wasGrab[i]=grab[i];}
        const bool down=in.players[0].down||in.players[1].down;
        if(down)wasDown=true;else if(wasDown){wasDown=false;Quiet(now+kUpAgainMs);}
        if(in.story.there)storyLost=0;else if(!storyLost)storyLost=now?now:1;
        const char* gone=!in.on?"off":in.gone?in.gone:!in.alone&&storyLost&&uint32_t(now-storyLost)>=kStoryGoneMs?"the_story_has_no_alien_here":nullptr;
        const char* calm=in.calm?in.calm:down?"a_player_is_down":!Past(now,quietUntil)?"after_a_catch":nullptr;
        const bool seen=MaySee(in.players[0],in.own)||MaySee(in.players[1],in.own);
        float nearest=1e9f;for(const auto& p:in.players)if(p.there&&in.own.there)nearest=std::fmin(nearest,Dist(p.at,in.own.at));
        Out out;
        if(phase!=Phase::Away&&phase!=Phase::Arriving&&!in.own.there){Go(Phase::Away,now,"it_is_gone");readyAt=now+kAgainMs;moving=false;}
        // It has moved, and its body is not gone yet.
        if(phase==Phase::Away&&in.own.there){out.remove=true;if(gone&&!moving)readyAt=now+kAgainMs;return out;}
        if(gone){
            if(phase==Phase::Away){if(!in.on||(!in.story.there&&!in.alone))readyAt=now+kFirstMs;why=gone;return out;}
            if(!outSince)outSince=now?now:1;
            // Not before anybody's eyes, unless there is no time.
            if(in.own.there&&!in.own.grabs&&(in.scene||in.own.hidden||!seen||uint32_t(now-outSince)>=kOutCapMs))out.remove=true;
            moving=false;
            if(!in.own.there){Go(Phase::Away,now,gone);readyAt=now+kAgainMs;}
            else if(phase!=Phase::Leaving)Go(Phase::Leaving,now,gone);
            return out;}
        outSince=0;
        switch(phase){
        case Phase::Away:
            if(!Past(now,readyAt)){why="its_time_has_not_come";break;}
            if(calm){why=calm;break;}
            if(!in.spot){why="no_place_in_the_vents_yet";break;}
            out.come=true;++arrivals;Go(Phase::Arriving,now,"comes");break;
        case Phase::Arriving:
            if(in.own.there)Go(Phase::Vents,now,"arrived");
            else if(uint32_t(now-since)>=kArriveCapMs){Go(Phase::Away,now,"did_not_come");readyAt=now+kAgainMs;}
            break;
        case Phase::Vents:{
            const uint32_t rest=moving?kSettleMoveMs:hunts[1]+hunts[2]?kRestMs:kSettleInMs;
            if(uint32_t(now-since)<rest){why="rests";break;}
            if(calm){why=calm;break;}
            if(!in.own.hidden){why="not_in_a_vent";break;}
            if(nearest<kNearM+kSpareM){why="too_near_to_come_out";if(!nearSince)nearSince=now?now:1;
                if(uint32_t(now-nearSince)>=kMoveMs&&in.spot)Move(now,"to_a_vent_farther_away",out);
                break;}
            nearSince=0;
            const auto p=Choose(in);if(!p){why="nobody_to_hunt";break;}
            Go(Phase::Hunting,now,"hunts");prey=p;++hunts[p];lockerMs=openMs=0;moving=false;break;}
        case Phase::Hunting:{
            if(!in.own.hidden){huntMs[prey]+=dt;openMs+=dt;}
            const auto& p=in.players[prey-1];
            if(in.own.hidden&&openMs>=kHuntMinMs){Go(Phase::Leaving,now,"back_in_a_vent");break;}
            // Still in the vents: too near, or no way out here.
            if(in.own.hidden&&nearest<kNearM){if(!nearSince)nearSince=now?now:1;}else nearSince=0;
            if(in.own.hidden&&!calm&&((nearSince&&uint32_t(now-nearSince)>=kMoveMs)||(!openMs&&uint32_t(now-since)>=kOutMs))){
                if(++moves<=kMoves&&in.spot){--hunts[prey];Move(now,nearSince?"to_a_vent_farther_away":"found_no_way_out_here",out);}
                else{moves=0;Go(Phase::Leaving,now,"found_no_way_out");}
                break;}
            if(!in.own.hidden)moves=0;
            if(calm){Go(Phase::Leaving,now,calm);break;}
            if(uint32_t(now-since)>=kHuntMs){Go(Phase::Leaving,now,"hunted_long_enough");break;}
            if(prey==hunted){const auto other=Choose(in);
                if(!other){Go(Phase::Leaving,now,"the_story_alien_hunts_this_player");break;}
                prey=other;++switches;++hunts[other];lockerMs=0;break;}
            if(!p.there){Go(Phase::Leaving,now,"its_prey_is_gone");break;}
            // Both at one player, whoever hunts whom.
            bool crowd=false;for(const auto& x:in.players)crowd=crowd||(x.there&&!in.story.hidden&&!in.own.hidden&&Dist(x.at,in.story.at)<kCrowdM&&Dist(x.at,in.own.at)<kCrowdM);
            if(!crowd)crowdSince=0;else if(!crowdSince)crowdSince=now?now:1;
            if(crowdSince&&uint32_t(now-crowdSince)>=kCrowdMs){Go(Phase::Leaving,now,"both_at_one_player");break;}
            if(!p.hides)lockerMs=0;
            else if(!in.own.hidden&&Dist(p.at,in.own.at)<kLockerM&&(lockerMs+=dt)>=kLockerMs){Go(Phase::Leaving,now,"searched_a_cupboard_long_enough");break;}
            break;}
        case Phase::Leaving:
            if(in.own.hidden){Go(Phase::Vents,now,"back_in_the_vents");break;}
            if(uint32_t(now-since)>=kLeaveCapMs&&!seen&&!in.own.grabs)out.remove=true;
            break;
        }
        // Hunting, it is as dangerous as any; else it does nothing to anybody. A catch that holds already is never broken off.
        if(phase==Phase::Hunting){out.withdraw=false;out.toward=prey;
            // A player has come near its vent: it waits there, it does not drop out before them.
            if(!in.own.hidden)out.harmless=false;
            if(in.own.hidden&&nearest<kNearM)out.withdraw=true;else out.prey=prey;}
        return out;
    }
};
}
