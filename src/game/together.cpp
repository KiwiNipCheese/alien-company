#include "game/together.h"
#include "game/together_policy.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include "game/player_teleport.h"
#include "game/join_arrival.h"
#include "game/spectate_gate.h"
#include "game/own_interaction.h"
#include "game/full_player_equipment.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace tp=together_policy;
namespace bc=beat_catalog;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uintptr_t Base(){static const uintptr_t base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));return base;}

bool old=false;      // `scene` is from before this player came: it is taken out of its way, not into it
tp::Bring bring;tp::Late late;const bc::Together *scene=nullptr,*missed=nullptr;
// One placement of ours in player_teleport.cpp, known by the moment it was armed.
struct {uint64_t armed=0;uint32_t elapsed=0;float y=0;bool rest=false;} move;
struct {uint32_t begun=0,run=0,without=0,placed=0,refused=0,late=0,lateDone=0,shutOut=0;const char* hold="none";} stats;
std::atomic<uint64_t> lastAt{0};std::atomic<uint64_t> coverUntil{0};std::atomic<uint32_t> coverFrames{0};
tp::Ride ride;const bc::Together* platform=nullptr;std::atomic<uint64_t> alongAt{0};struct {uint32_t begun=0,steps=0;} rides;SRWLOCK rideLock=SRWLOCK_INIT;
uint32_t lookAt=0;unsigned before=0;constexpr uint32_t kLookMs=500;constexpr unsigned kLooks=3;      // it stands there, it does not pass
constexpr uint64_t kCoverMs=4000,kCoverAfterMs=250;     // dark for one try at most this long, and until the scene has taken the view

// Why this machine's player cannot be set down now (scene_relay.cpp GatherHold, and a grab).
tp::Hold Held(uintptr_t body,const char*& why){
    using H=tp::Hold;
    if(!body||Word(body)!=Base()+0xEF5D80){why="no_player";return H::Hard;}
    if(!(Word(body+0x33C)&0xFFFF)||Word(body+0x2F88)==3){why="dead";return H::Hard;}
    if(spectate_gate::InputHeld(body)){why="down";return H::Hard;}              // it comes back beside its partner (game/spectate.h)
    if(Byte(body+0x423C+31)&&Byte(body+0x423C+13)){why="hiding";return H::Hard;}
    if(Byte(body+0x297)){why="grabbed";return H::Hard;}
    const auto mode=Word(body+0x2CF0);
    if(mode==5||mode==9){why="scripted";return H::Soft;}
    // A terminal, a rewire box, a minigame: its screen stands open without an animation, and its Interaction keeps the controls (own_interaction.h).
    if(Word(body+own_interaction::kLeaf)||Word(body+0x3570)||Word(body+0x3574)){why="uses_something";return H::Soft;}
    why="none";return H::None;
}
// The spot behind a scene, or a place beside the partner who stands on it (copy: its body here, 0 none).
void FreeSpot(const float (&spot)[3],uintptr_t copy,const float (&mate)[3],float (&out)[3]){
    std::memcpy(out,spot,12);if(!copy||!tp::Taken(spot,mate))return;
    float side[3]{};if(!JoinArrivalBesideNow(Base(),copy,side)){AIMP_WARN("together: the partner stands on the spot %.2f %.2f %.2f and there is no place beside it",spot[0],spot[1],spot[2]);return;}
    std::memcpy(out,side,12);AIMP_INFO("together: the partner stands on the spot %.2f %.2f %.2f; beside it: %.2f %.2f %.2f",spot[0],spot[1],spot[2],side[0],side[1],side[2]);
}
bool Place(uintptr_t body,const float (&at)[3]){
    PlayerTeleportInstall();move={};
    const bool ok=PlayerTeleportQueuePoint(body,Word(body+0x50),at,CharacterSpawnGeneration(),1000);
    const auto t=PlayerTeleportRead();
    if(ok){move.armed=t.armedAtMs;lastAt=GetTickCount64();++stats.placed;coverUntil=GetTickCount64()+kCoverMs;}else ++stats.refused;
    AIMP_INFO("together: this player is set down at %.2f %.2f %.2f: %s",at[0],at[1],at[2],ok?"queued":t.reason);
    return ok;
}
// Placed: it came to rest on a floor. A part of the level that is not there yet lets it fall, and the teleport takes it back.
tp::Move Moving(){
    if(!move.armed)return tp::Move::Failed;
    const auto t=PlayerTeleportRead();
    if(t.armedAtMs!=move.armed||t.state==PlayerTeleportState::Failed)return tp::Move::Failed;
    if(t.state==PlayerTeleportState::Verified)return tp::Move::Placed;
    if(t.state==PlayerTeleportState::Verifying&&t.elapsedMs!=move.elapsed){
        move.rest=move.elapsed&&std::fabs(t.root[1]-move.y)<.03f;move.elapsed=t.elapsedMs;move.y=t.root[1];}
    return move.rest&&move.elapsed>=250?tp::Move::Placed:tp::Move::Busy;
}
void Finish(){move={};coverUntil=GetTickCount64()+kCoverAfterMs;PlayerTeleportCancel();}      // its proof would take the player back out of the scene
}

void TogetherNewLoad(){AcquireSRWLockExclusive(&rideLock);ride={};platform=nullptr;ReleaseSRWLockExclusive(&rideLock);Lock l;old=false;bring={};late={};scene=missed=nullptr;move={};before=0;coverUntil=0;}
void TogetherBegin(const bc::Together& row){Lock l;lastAt=GetTickCount64();old=false;scene=&row;bring.Begin(GetTickCount());late={};missed=nullptr;move={};++stats.begun;}
bool TogetherMissed(const bc::Together& row){
    Lock l;lastAt=GetTickCount64();scene=nullptr;old=false;bring={};move={};++stats.begun;late={};missed=nullptr;
    const uintptr_t body=npc_position_native::NativePlayer(Base(),Read);float root[3]{};
    if(body&&Copy(body+0x70,root,12)&&tp::InDanger(row,root)){
        old=true;scene=&row;bring.Begin(GetTickCount());
        AIMP_INFO("together: this player stands at %.2f %.2f %.2f, in the middle of a scene from before it came: it is set down behind it first",root[0],root[1],root[2]);
        return false;}
    ++stats.without;if(row.hasLate){missed=&row;late.Begin(GetTickCount(),tp::kJoinedMs);++stats.late;}
    return true;
}
void TogetherOwn(){Lock l;lastAt=GetTickCount64();late={};missed=nullptr;}
TogetherSay TogetherStep(){
    {Lock l;if(!bring.live&&!late.live)return TogetherSay::Nothing;}
    FullPlayerNativeContext c;float mate[3]{};const bool partner=FullPlayerCopyContext(c,true)&&Copy(c.body+0x70,mate,12);
    Lock l;if(!bring.live&&!late.live)return TogetherSay::Nothing;
    const uintptr_t body=npc_position_native::NativePlayer(Base(),Read);float root[3]{};
    tp::In in;in.now=GetTickCount();const bool seen=Copy(body?body+0x70:0,root,12);const char* why="none";
    in.hold=Held(body,why);if(bring.live||late.live)stats.hold=why;
    if(bring.live){
        in.here=seen&&tp::Inside(scene->here,root);in.past=seen&&tp::Inside(scene->there,root);in.with=seen&&partner&&tp::With(*scene,root,mate);in.mate=partner&&tp::Inside(scene->there,mate);in.move=bring.moving?Moving():tp::Move::Idle;
        if(old)in.here=in.past=in.with=false;
        const bool carried=bring.moving;
        switch(bring.Step(in)){
        case tp::Do::Place:{float to[3];if(old)FreeSpot(scene->late,partner?c.body:0,mate,to);else std::memcpy(to,scene->at,12);if(!Place(body,to))coverUntil=0;break;}
        case tp::Do::Run:
            if(old){if(carried)Finish();old=false;scene=nullptr;++stats.without;++stats.lateDone;
                AIMP_INFO("together: this player is behind the scene (%u tries, %u ms); its script runs now, without it",bring.tries,in.now-bring.since);return TogetherSay::RunWithout;}
            if(carried)Finish();++stats.run;AIMP_INFO("together: this player is in the scene (%u tries, %u ms)",bring.tries,in.now-bring.since);scene=nullptr;return TogetherSay::Run;
        case tp::Do::RunWithout:{
            const bool besideIt=bring.beside||in.with,beyond=besideIt&&in.hold!=tp::Hold::Hard;     // a held one may only seem to be: its partner's new place is still on its way
            old=false;++stats.without;AIMP_INFO("together: the scene goes on without this player: %s, %u tries",beyond?"it is beside its partner, beyond the scene":why,bring.tries);
            if(scene->hasLate&&!beyond){missed=scene;late.Begin(in.now,besideIt?tp::kWithMs:0);++stats.late;}
            if(carried)Finish();scene=nullptr;return TogetherSay::RunWithout;}
        default:break;}
        return TogetherSay::Nothing;
    }
    in.here=seen&&tp::Inside(missed->past,root);in.with=seen&&partner&&tp::With(*missed,root,mate);in.move=late.moving?Moving():tp::Move::Idle;
    const bool carried=late.moving;
    if(late.Step(in)==tp::Do::Place){float to[3];FreeSpot(missed->late,partner?c.body:0,mate,to);if(!Place(body,to))coverUntil=0;}
    if(!late.live){if(carried)Finish();++stats.lateDone;missed=nullptr;AIMP_INFO("together: this player is past the scene it missed (%s)",carried?"set down there":"it was there");}
    return TogetherSay::Nothing;
}
void TogetherShutOut(const bc::Together* const* been,unsigned count){
    Lock l;const auto now=GetTickCount();if(bring.live||late.live||!count){before=0;return;}
    if(now-lookAt<kLookMs)return;lookAt=now;
    const uintptr_t body=npc_position_native::NativePlayer(Base(),Read);float root[3]{};if(!body||!Copy(body+0x70,root,12)){before=0;return;}
    bool shut=false;const bc::Together* last=nullptr;
    for(unsigned i=0;i<count;++i)if(been[i]->hasLate){shut|=tp::Inside(been[i]->behind,root);last=been[i];}
    if(!shut||tp::Inside(last->past,root)){before=0;return;}
    const char* why="none";if(Held(body,why)!=tp::Hold::None||++before<kLooks)return;
    before=0;++stats.shutOut;missed=last;late.Begin();
    AIMP_INFO("together: this player stands at %.2f %.2f %.2f, where nobody gets on any more: it is set down with its partner",root[0],root[1],root[2]);
}
void TogetherRideBegins(const bc::Together& row){
    if(!row.rideMs||!Config::Get().copyRides)return;
    AcquireSRWLockExclusive(&rideLock);ride.Begin(GetTickCount());platform=&row;++rides.begun;ReleaseSRWLockExclusive(&rideLock);
    AIMP_INFO("together: a platform moves here for %u ms; the partner's body is carried by it if it stands on it",unsigned(row.rideMs));
}
bool TogetherRides(const float (&copy)[3],const float (&owner)[3],bool& along){
    AcquireSRWLockExclusive(&rideLock);
    const bool was=ride.on,on=platform&&ride.Step(*platform,copy,owner,GetTickCount());along=on&&platform->along;
    if(on)++rides.steps;if(along)alongAt=GetTickCount64();
    ReleaseSRWLockExclusive(&rideLock);
    if(was!=on)AIMP_INFO("together: the partner's body %s at %.2f %.2f %.2f, its owner is at %.2f %.2f %.2f",on?"is on the platform":"is left to its owner's place again",copy[0],copy[1],copy[2],owner[0],owner[1],owner[2]);
    return on;
}
bool TogetherPlatformMoves(){AcquireSRWLockShared(&rideLock);const bool moves=platform&&ride.since&&GetTickCount()-ride.since<platform->rideMs;ReleaseSRWLockShared(&rideLock);return moves;}
bool TogetherRidesAlong(){const auto at=alongAt.load(std::memory_order_relaxed);return at&&GetTickCount64()-at<200;}
bool TogetherLately(uint32_t ms){const auto at=lastAt.load();return at&&GetTickCount64()-at<ms;}
bool TogetherCoverShown(){
    const auto until=coverUntil.load(std::memory_order_relaxed);if(!until||GetTickCount64()>=until)return false;
    ++coverFrames;return true;
}
std::string TogetherJson(){
    char out[520];Lock l;
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"waiting\":%s,\"late\":%s,\"tries\":%u,\"lateTries\":%u,\"hold\":\"%s\",\"begun\":%u,\"run\":%u,\"without\":%u,\"placed\":%u,\"refused\":%u,"
        "\"lateBegun\":%u,\"lateDone\":%u,\"shutOut\":%u,\"coverFrames\":%u,\"rides\":%u,\"rideSteps\":%u}",bring.live?"true":"false",late.live?"true":"false",bring.tries,late.tries,stats.hold,stats.begun,stats.run,stats.without,
        stats.placed,stats.refused,stats.late,stats.lateDone,stats.shutOut,coverFrames.load(),rides.begun,rides.steps);
    return out;
}
}
