#pragma once
#include <cmath>
#include <cstdint>
#include <initializer_list>

// Downed players ([net] spectate; game/spectate.h): the decisions, without native calls.
//   Ledger  host only: which player is down. A lethal outcome downs a player only while the other one is
//           alive and up; the second lethal outcome is the normal death (both down = game over).
//   Own     each machine, its own player: falling -> watching the partner -> returning beside it.
//   Orbit   the spectator camera's yaw, distance and height around the partner.
namespace aimp::spectate {
constexpr uint32_t kGraceMs=3000;          // after the return: still shielded and no target
constexpr uint32_t kInsideAskMs=1000;     // host: the friend is back this long, then its place says whether it stood up inside
constexpr uint32_t kInsideGraceMs=10000;   // it stood up where it fell, behind a locked door: what downed it may still be in there
constexpr uint32_t kAloneGraceMs=10000;    // the partner left and the downed player stands up where it fell, perhaps beside what downed it: the same
constexpr uint32_t kFallMs=700;            // ordinary damage: the fall before the view moves
constexpr uint32_t kPairedBeginMs=3000;    // a kill inside a grab: the grab must show up on this machine within
constexpr uint32_t kPairedViewMs=17000;    // and end within: the host releases it after spectate_gate.h GrabPlayMs, AlienPlayMs (else the
constexpr uint32_t kPairedMaxMs=20000;     // view moves on without the body, which follows when the native pair has ended)
constexpr uint32_t kNever=0xFFFFFFFFu;    // [net] spectate_return_s = 0: nobody gets up by a timer, only by a save station or the help key Ctrl+F9
constexpr uint32_t ReturnMs(int seconds){return seconds<=0?kNever:uint32_t(seconds>600?600:seconds)*1000u;}
constexpr uint32_t kReturnAttempts=3;
constexpr uint32_t kReturnSlackMs=60000;   // host: a client that never reports its return is up again after this

// Which way a body falls, turned from "on its back": the first way with 1.9 m of room at knee height, else the one with the most.
// ray(from, to, fraction, hit): false when it could not be cast.
constexpr float kFallM=1.9f;
template<class Ray> float RoomToFall(const float root[3],float yaw,Ray ray){
    const float from[3]={root[0],root[1]+0.45f,root[2]};float best=0,room=-1;
    for(const float spin:{0.f,1.2f,-1.2f,2.4f,-2.4f,3.14159265f}){
        const float a=yaw+3.14159265f+spin,to[3]={from[0]+std::sin(a)*kFallM,from[1],from[2]+std::cos(a)*kFallM};
        float fraction=1;bool hit=false;if(!ray(from,to,fraction,hit))return 0;
        if(!hit)return spin;
        if(fraction>room){room=fraction;best=spin;}
    }
    return best;
}

// A lethal commit on a hidden player. A drag-out owns its victim to its last leaf: only that leaf's own blow (the animation
// has played, the sequence then drains by itself) may become a down. Any other death inside a cupboard stays retail's:
// nothing would let the victim out of it.
inline bool HidingAllows(bool killOwns,bool deathBlow,bool concealed){return killOwns?deathBlow:!concealed;}

struct Lane {bool down=false,paired=false,released=false;uint32_t serial=0,downAt=0,graceUntil=0,backAt=0;};
// A downed player that has been told to stand up (a save station, its time is up) is down until its own game reports it back, 1.4 to 1.6 s later. For the question
// "is anybody left" it counts as up from the order on: the other one struck in that moment goes down like at any other time. Until 0.10.27 it was a game over. It has this long to come back; then both are down, and that is a game over.
constexpr uint32_t kBackMs=8000;
// Host: a friend that comes in (after a game over, a crash, a level change) stands beside the host 1.6 s before it plays, and sees nothing yet: its picture is
// covered until then (net/arrival_cover.h). A blow in that time was no down either, the session is not in play yet: its body died and it had to come in once more.
// Its body is protected from the moment it is there, and kArrivalMs from the moment it plays ([net] arrival_protected).
constexpr uint32_t kArrivalMs=3000;
struct Arrival {
    uintptr_t met=0;
    // copy: the partner's body here, 0 for none. playing: the session is in play. True: the partner is still on its way in.
    bool Comes(uintptr_t copy,bool playing){
        if(!copy){met=0;return false;}
        if(playing){met=copy;return false;}
        return copy!=met;}                 // one that has played already: its session ended, it is on its way out
};
enum class Verdict : uint8_t {Refused,Downed,Absorbed};
struct Ledger {
    Lane lane[2];                          // 0 the host's player, 1 the client's
    bool Shielded(unsigned i,uint32_t now) const {
        return lane[i].down||(lane[i].graceUntil&&int32_t(lane[i].graceUntil-now)>0);}
    Verdict Lethal(unsigned i,bool otherAlive,bool paired,uint32_t now){
        auto& l=lane[i&1];
        if(Shielded(i&1,now))return Verdict::Absorbed;   // a second blow of the same kill
        if(!otherAlive||NobodyLeft((i&1)^1,now))return Verdict::Refused;
        l.down=true;l.paired=paired;l.released=false;++l.serial;if(!l.serial)++l.serial;l.downAt=now;l.graceUntil=l.backAt=0;
        return Verdict::Downed;
    }
    bool Returned(unsigned i,uint32_t serial,uint32_t now,uint32_t grace=kGraceMs){
        auto& l=lane[i&1];if(!l.down||serial!=l.serial)return false;
        l.down=false;l.backAt=0;l.graceUntil=now+grace;if(!l.graceUntil)l.graceUntil=1;return true;
    }
    void Arrived(unsigned i,uint32_t now){auto& l=lane[i&1];l.graceUntil=now+kArrivalMs;if(!l.graceUntil)l.graceUntil=1;}
    bool Longer(unsigned i,uint32_t until){auto& l=lane[i&1];if(l.down||!l.graceUntil)return false;l.graceUntil=until?until:1;return true;}
    // The partner used a save station ([net] spectate_station): the downed player may stand up beside it now.
    bool Release(unsigned i,uint32_t now=1){auto& l=lane[i&1];if(!l.down||l.released)return false;l.released=true;Back(i,now);return true;}
    // The downed player is being put back on its feet (its own game says "returning", or the order has just gone out).
    void Back(unsigned i,uint32_t now){auto& l=lane[i&1];if(l.down&&!l.backAt)l.backAt=now?now:1;}
    bool AboutUp(unsigned i,uint32_t now) const {const auto& l=lane[i&1];return l.down&&l.backAt&&uint32_t(now-l.backAt)<kBackMs;}
    bool NobodyLeft(unsigned i,uint32_t now) const {return lane[i&1].down&&!AboutUp(i,now);}   // player i cannot help the other one
    // The second one went down while the first was on its way back, and that one never came.
    bool Stranded(uint32_t now) const {return NobodyLeft(0,now)&&NobodyLeft(1,now);}
    // The wire says one player is down at most (spectate_wire.h Valid). With both down for that moment: whose down is left out of the host's notice, 0 the
    // host's, 1 the client's, 2 none. The client's only once it is on its way (it reads its release there).
    unsigned LeftOut(uint32_t now,bool clientReturns) const {
        if(!lane[0].down||!lane[1].down)return 2;
        return AboutUp(0,now)||!clientReturns?0:1;}
    // Host: the client's player never reported back.
    bool Overdue(unsigned i,uint32_t returnMs,uint32_t now) const {
        const auto& l=lane[i&1];if(!l.down)return false;
        if(returnMs==kNever)return l.backAt&&uint32_t(now-l.backAt)>kPairedMaxMs+kReturnSlackMs;      // told to stand up, and never seen up
        return uint32_t(now-l.downAt)>returnMs+kPairedMaxMs+kReturnSlackMs;}
};

// The partner is gone and this player is still in the grab that downed it: the row that would have ended that grab went with the session, the engine never ends the
// kill of a living victim by itself, and its black picture stays. Watched as long as the player is protected alone (kAloneGraceMs), which
// begins anew while the grab lasts: that also takes one that began just before.
// The same with the partner there, for a grab no encounter holds: a Joe finishes a player with little health (descriptor kind 2), which is not told to the friend, and in
// retail the player's death ends it. A player that goes down instead stayed in it for good: not hidden, and no save station or timer could stand it up
// From kUnheldMs after its view has moved on.
constexpr uint32_t kUnheldMs=1000;
struct LeftKill {
    enum class Do : uint8_t {None,Cut,Force};
    uint32_t at=0,next=0,tries=0,count=0;
    Do Step(bool alone,bool held,uint32_t now){
        if(!alone){at=next=tries=0;return Do::None;}
        if(!held){next=tries=0;return Do::None;}
        if(!next){at=now?now:1;next=now+400;if(!next)next=1;tries=0;++count;return Do::Cut;}
        if(int32_t(now-next)<0)return Do::None;
        next=now+1000;if(!next)next=1;++tries;return Do::Force;}
    // The kill's own fade to black goes on after its action: it is taken back for some seconds more.
    bool Clears(bool dark,uint32_t now) const {return dark&&at&&now-at<8000;}
};

enum class Phase : uint8_t {Up=0,Falling=1,Watching=2,Returning=3,Count=4};
inline const char* PhaseName(Phase p){
    switch(p){case Phase::Falling:return "falling";case Phase::Watching:return "watching";
    case Phase::Returning:return "returning";default:return "up";}}

// The partner goes in the very moment in which the level's script kills this player (a vent trap): the reaction to the deadly blow and the fade to black come
// 0.1 to 0.7 s after the blow. Up before that, nothing took them away any more: a player without hands in the dark. It stays down until the kill has let go of it.
constexpr uint32_t kKillBeginsMs=1000,kKillLetGoMs=6000;

struct Own {
    Phase phase=Phase::Up;uint32_t serial=0,done=0,since=0,attempts=0,goneAt=0;bool paired=false,pairSeen=false,expired=false;
    const char* reason="up";
    struct In {
        uint32_t now=0,downSerial=0,returnMs=10000;bool down=false,downPaired=false;
        bool fading=false;             // a fade to black runs (a drag-out's own, 0.1 s)
        bool dark=false;               // the kill's own fade has reached black: there is nothing more to see
        bool pairedNow=false;          // this machine's own player is inside a grab's native action or a cupboard drag-out
        bool released=false;           // the partner used a save station: no need to wait for the timer
        bool partner=false;            // the partner's copy is bound and alive
        bool scripted=false;           // the blow was one of the level's script, a moment ago
        bool killHeld=false;           // its command, the reaction to it or its fade still has this machine's own player
        enum class Inside : uint8_t {No,Looking,Yes} inside=Inside::No;   // a door has shut its partner out since: it stands up where it fell (stand_inside_policy.h)
        bool point=false;              // a standable point beside the partner is known
        enum class Move : uint8_t {Idle,Busy,Done,Failed} move=Move::Idle;
    };
    struct Out {bool teleport=false,finished=false;};
    void To(Phase p,uint32_t now,const char* why){phase=p;since=now;reason=why;}
    Out Step(const In& in){
        Out o;
        if(phase==Phase::Up){
            if(!in.down||in.downSerial==done)return o;
            serial=in.downSerial;paired=in.downPaired;pairSeen=expired=false;attempts=goneAt=0;
            To(Phase::Falling,in.now,paired?"inside_a_grab":"fell");
        }
        const uint32_t in_phase=in.now-since;
        const auto finish=[&](const char* why){done=serial;To(Phase::Up,in.now,why);o.finished=true;};
        const auto gone=[&]{
            if(!goneAt)goneAt=in.now?in.now:1;
            const uint32_t ago=in.now-goneAt;
            if(ago<kKillLetGoMs&&(in.killHeld||(in.scripted&&ago<kKillBeginsMs))){reason="partner_gone_the_kill_still_plays";return;}
            finish("partner_gone");};
        switch(phase){
        case Phase::Falling:
            pairSeen|=in.pairedNow;
            if(!in.partner){gone();break;}
            if(in.pairedNow&&!in.dark&&in_phase<kPairedViewMs)break;
            if(paired&&!pairSeen&&in_phase<kPairedBeginMs)break;
            if(!paired&&!pairSeen&&in_phase<kFallMs)break;
            if(in.fading&&!in.dark&&in_phase<kPairedViewMs)break;
            To(Phase::Watching,in.now,in.dark?"kill_shown":in.pairedNow?"grab_still_plays":pairSeen?"grab_ended":"fallen");break;
        case Phase::Watching:
            if(!in.partner){gone();break;}
            if(!in.released&&(in.returnMs==kNever||in_phase<in.returnMs))break;
            if(in.pairedNow){reason="waiting_for_the_grab_to_end";break;}   // its body cannot be moved yet
            if(in.inside==In::Inside::Looking){reason="looking_for_the_way_to_the_partner";break;}
            if(in.inside==In::Inside::Yes){finish("returned_inside");break;}
            if(!in.point){reason="waiting_for_a_point_beside_the_partner";break;}
            ++attempts;o.teleport=true;To(Phase::Returning,in.now,"returning");break;
        case Phase::Returning:
            if(in.move==In::Move::Done){finish("returned_beside_the_partner");break;}
            if(in.move==In::Move::Failed||in_phase>15000){
                if(in.partner&&in.point&&attempts<kReturnAttempts){++attempts;o.teleport=true;To(Phase::Returning,in.now,"returning_again");}
                else finish("returned_where_it_fell");
            }
            break;
        default:break;
        }
        return o;
    }
};

// The own view while it is not shown. The game hands mouse and stick to every camera it has (31CF0), so whatever a downed player turned the view round its partner
// turned its own camera too, and it got up looking at the ceiling or at its feet. Until it is up its own view stays as it was, and level.
struct KeptView {
    bool have=false;float yaw=0;
    // away: watching, or on its way back; rises: up again with this step. True: set `yaw`, pitch 0.
    bool Step(bool away,bool rises,float now){
        if(!have&&(away||rises))yaw=std::isfinite(now)?now:0;
        have=away;return away||rises;}
};

// Host: a save the friend's station asks for. It waits until nobody is down or just back (the save holds the host's player as
// it stands, beside the station) and is dropped when that takes too long or the world changed.
constexpr uint32_t kStationSaveWaitMs=60000;
struct StationSave {
    uint32_t parent=0,at=0,generation=0;bool pending=false;
    void Ask(uint32_t instance,uint32_t load,uint32_t now){parent=instance;generation=load;at=now;pending=true;}
    bool Due(bool calm,uint32_t load,uint32_t now){
        if(!pending)return false;
        if(load!=generation||uint32_t(now-at)>kStationSaveWaitMs){pending=false;return false;}
        if(!calm)return false;
        pending=false;return true;}
};

// Host, [net] host_death_rejoin: both players are down, or the host's player dies where nothing could let it stand up again. Nobody
// dies natively (a dead body cannot be retired beside the partner's copy): the body is kept, the blow is shown, then the game is
// asked for its last save, as its own game-over menu would. The load waits for the copy (own_load.h) and brings a new world.
constexpr uint32_t kGameOverShowMs=2500;
constexpr uint32_t kGameOverAskMs=30000;      // no save the game would load by then: nothing to go back to, both play on
constexpr uint32_t kGameOverLoadMs=60000;     // asked, and neither held, nor read, nor a new world for this long
struct GameOver {
    bool active=false,asked=false;uint32_t at=0,retry=0,quiet=0,generation=0,count=0,ends=0;const char* reason="none";
    bool scripted=false;           // the level's own GameOver entity, not a blow: an innocent was killed (Scripted)
    // Which lethal outcomes: the second player's in either order, and the host's own inside a cupboard. Not while a drag-out's
    // sequence owns the victim, before its last leaf's blow; not when the partner is dead already (its own rejoin is under way).
    static bool Takes(bool allowed,bool host,bool otherAlive,bool killOwns,bool deathBlow,bool concealed,bool otherDown){
        if(!allowed||!otherAlive||(killOwns&&!deathBlow))return false;
        return otherDown||(host&&!HidingAllows(killOwns,deathBlow,concealed));}
    void Begin(uint32_t load,uint32_t now,bool byScript=false){if(active)return;active=true;scripted=byScript;asked=false;at=retry=quiet=now;generation=load;++count;reason="shown";}
    // dark: a lone host's kill has faded to black, there is nothing more to see and no partner in the same grab. loading: the request is held or the save is read.
    struct In {uint32_t now=0,generation=0;bool paired=false,dark=false,loading=false;};
    // True: ask the game for its last save now (Answer says whether it took the request).
    bool Step(const In& in){
        if(!active)return false;
        const auto end=[&](const char* why){active=false;reason=why;++ends;return false;};
        if(in.generation!=generation)return end("loaded");
        const uint32_t spent=in.now-at;
        if(asked){
            if(in.loading){quiet=in.now;return false;}
            return uint32_t(in.now-quiet)>kGameOverLoadMs?end("the_save_never_came"):false;}
        if(spent<kGameOverShowMs||(in.paired&&!in.dark&&spent<kPairedViewMs))return false;
        if(spent>kGameOverAskMs)return end("no_save_to_load");
        if(int32_t(in.now-retry)<0)return false;
        retry=in.now+1000;return true;}
    void Answer(bool taken,uint32_t now){if(active&&taken){asked=true;quiet=now;reason="asked_for_the_last_save";}}
};

// A save whose world kills both again and again (seen: five game overs, 16 s each; the host got out by loading the other slot by
// hand). Two game overs in a row, each soon after its load: the next one loads the checkpoint slot written before that one, once. Which slot may be used is
// own_load.h OwnLoadOlderSlot's word: only one this game wrote itself since it last left the title.
constexpr uint32_t kLoopMs=25000;             // from the loaded world to the next game over; the friend's way in takes 6 s of it
struct SaveLoop {
    uint32_t loadedAt=0,quick=0,times=0;bool tried=false;
    void Loaded(uint32_t now){loadedAt=now?now:1;}
    void Over(bool scripted,uint32_t now){quick=!scripted&&loadedAt&&uint32_t(now-loadedAt)<kLoopMs?quick+1:0;loadedAt=0;if(!quick)tried=false;}   // a world that lets them live ends the row
    bool Wants()const{return quick>=2&&!tried;}
    void Took(){tried=true;++times;}
};

// The level's own game over (3A1460, asked for by a GameOver entity: Global/PlayerKilledAllyMonitor_1 -> GameOver_1 in all 17 levels, NPC_Logic/GameOver_1). It
// changes nobody's health: it sets the game's session to "over", the world stands still behind the menu, and a session of two hangs in it
// (the host had to restart its game). In a session it is never let through: the host makes its ordinary game over of it, the friend's
// game leaves the decision to the host and tells it of an innocent its own player killed.
constexpr uint32_t kOwnKillMs=20000;         // PlayerKilledAllyMonitor -> holster the weapon -> GameOver_1: a few seconds
enum class Scripted : uint8_t {Native,Host,Alone,Drop,TellHost};
struct ScriptedView {bool host=false,client=false;   // a session with a partner in play
    bool allowed=false;        // host: a game over may become a load of the last save here
    bool alone=false;          // host whose partner is away
    bool ownKill=false;};      // this machine's player killed the innocent a moment ago
inline Scripted ScriptedAnswer(const ScriptedView& v){
    if(v.host&&v.allowed)return Scripted::Host;
    if(v.client)return v.ownKill?Scripted::TellHost:Scripted::Drop;
    return v.alone?Scripted::Alone:Scripted::Native;}
// Client: what it tells is said for a while, then no more (an older host refuses the notice, and only that one).
constexpr uint32_t kTellMs=3000;

// Host whose player is dead for the engine, whatever let that happen (no [net] spectate, a death the ledger refused): its game asks
// for the last save by itself, again and again until the player lives. Its game is never restarted for it (core/relaunch_model.h).
constexpr uint32_t kDeadShowMs=3000,kDeadAgainMs=10000;
struct DeadHost {
    uint32_t next=0,asks=0;bool waiting=false;
    // True: ask now. loading: the request is held, or the save is being read.
    bool Step(bool dead,bool loading,uint32_t now){
        if(!dead||loading){waiting=false;return false;}
        if(!waiting){waiting=true;next=now+kDeadShowMs;return false;}
        if(int32_t(now-next)<0)return false;
        next=now+kDeadAgainMs;++asks;return true;}
};

inline float Wrap(float a){const float tau=6.28318531f;a=std::fmod(a+3.14159265f,tau);if(a<0)a+=tau;return a-3.14159265f;}
// The orbit camera of FreeCamera's selected-actor mode: offset = (sin yaw cos pitch, -sin pitch, cos yaw cos pitch) x distance.
struct Orbit {
    float yaw=0,pitch=-0.22f,distance=2.0f,height=1.5f,idle=0;bool started=false;
    static constexpr float Far=2.1f,Near=0.35f,Skin=0.22f,MinPitch=-1.1f,MaxPitch=0.7f;
    void Start(float partnerYaw,bool front){yaw=Wrap(partnerYaw+(front?0.f:3.14159265f));pitch=-0.22f;distance=Far;idle=0;started=true;}
    // nativeYaw/nativePitch: FreeCamera's own after its input step; looked: the player moved the view.
    void Follow(float nativeYaw,float nativePitch,bool looked,float partnerYaw,bool front,float wantedHeight,float dt,bool stays=false){
        if(std::isfinite(nativeYaw))yaw=Wrap(nativeYaw);
        if(std::isfinite(nativePitch))pitch=nativePitch<MinPitch?MinPitch:nativePitch>MaxPitch?MaxPitch:nativePitch;
        if(!std::isfinite(dt)||dt<0||dt>0.25f)dt=0.033f;
        idle=looked?0:idle+dt;
        if(!stays&&idle>1.5f&&std::isfinite(partnerYaw)){
            const float target=partnerYaw+(front?0.f:3.14159265f),k=dt*1.8f>1?1:dt*1.8f;yaw=Wrap(yaw+Wrap(target-yaw)*k);}
        const float h=dt*5.f>1?1:dt*5.f;height+=(wantedHeight-height)*h;
    }
    void Offset(float d,float out[3]) const {
        const float c=std::cos(pitch);out[0]=std::sin(yaw)*c*d;out[1]=-std::sin(pitch)*d;out[2]=std::cos(yaw)*c*d;}
    // hit: the ray from the pivot hit something at `free` metres. In at once, out at 2 m/s.
    void Collide(bool hit,float free,float dt){
        float target=Far;if(hit&&std::isfinite(free)){target=free-Skin;if(target<Near)target=Near;if(target>Far)target=Far;}
        if(!std::isfinite(dt)||dt<0||dt>0.25f)dt=0.033f;
        distance=target<distance?target:(distance+2.f*dt<target?distance+2.f*dt:target);
    }
};
}