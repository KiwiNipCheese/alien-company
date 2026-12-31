#include "game/coop_difficulty.h"
#include "game/crowd_test.h"
#include "game/second_alien.h"
#include "game/second_alien_gate.h"
#include "game/second_alien_hunt.h"
#include "game/second_alien_policy.h"
#include "game/lift_rides.h"
#include "game/movie_relay.h"
#include "game/npc_position_native.h"
#include "game/npc_unseen_gate.h"
#include "game/scene_relay.h"
#include "game/spectate_gate.h"
#include "game/together.h"
#include "game/character_spawn.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace sa=second_alien;
constexpr uint32_t kSaveGate=0x375DF0;   // mov eax,[12F0C88]; mov ecx,[eax+8]; mov al,[ecx+9D5D]; ret
using GateFn=bool(__cdecl*)();
GateFn originalGate=nullptr;bool attempted=false,installed=false;
std::atomic<bool> guest{false},playing{false},hosting{false},leaving{false};uintptr_t image=0;
SRWLOCK lock=SRWLOCK_INIT;   // everything below; never held across a native call
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
sa::SaveHold saveHold;sa::Leftover leftovers[sa::kSpareCount];
std::atomic<uint32_t> everywhere{0};      // alien_everywhere: the parent of the one that is ours in this world; it is kept out of saves like a spare
uint32_t mine[sa::kSpareCount]{};         // the world (generation) in which the mod asked for it
uint32_t removedAt[sa::kSpareCount]{};bool removing[sa::kSpareCount]{};
bool takenForSave=false,comeback=false,ventWaits=false;unsigned saveVents=0;uint32_t savedAt=0,comebackWorld=0;
unsigned holds=0,gaveUp=0,savesAfterHold=0,cleaned=0,calls=0;uint32_t lastHoldMs=0;const char* state="idle";

bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}

// --- the hunt (second_alien_hunt.h). Everything here runs in the frame's own pass, on the game thread. ---
namespace gate=second_alien_gate;
sa::Hunt hunt;uint32_t steppedAt=0,liftSeen=0;const char* calmNow="";bool wasOn=false;
struct Spots {uint32_t world=0;float at[32][3]{};unsigned count=0,next=0;} spots;   // where the story's Alien has been in the vents
float comeAt[3]{},cameAt[3]{};bool comeReady=false,came=false;const sa::Mission* mission=nullptr;
// What it did, for the status: where it came out of the vents, and how near both came to a player.
struct Exit {uint32_t at=0;float near_[2]{};uint8_t prey=0;};Exit exits[16];unsigned exitCount=0;bool ownHidden=true;
uint32_t stationMs=0,bothNearMs=0,sameTargetMs=0,insideMs[2]{},comes=0,leaves=0;
uintptr_t PairBody(uint32_t parent){
    for(unsigned i=0;i<18;++i){const uintptr_t b=Word(image+0x1307A48+i*0xB0);
        if(b&&Word(b)==image+0xEF5D80&&Word(b+0x54)==sa::kAlienLeaf&&Word(b+0x58)==parent&&(Word(b+0x33C)&0xffff))return b;}
    return 0;}
unsigned Aliens(){unsigned n=0;for(unsigned i=0;i<18;++i){const uintptr_t b=Word(image+0x1307A48+i*0xB0);
    if(b&&Word(b)==image+0xEF5D80&&(Word(b+0x33C)&0xffff)&&Word(Word(b+0x64)+4)==1)++n;}return n;}
sa::Alien See(uintptr_t b,uintptr_t own,uintptr_t partner){
    sa::Alien a;if(!b)return a;
    a.there=Copy(b+0x70,a.at,12);a.hidden=Byte(b+0x2D9)||Byte(b+0x2DA);
    const auto action=Word(b+0x36C);a.grabs=action&&Word(action+4)==b&&Word(action)==image+0xEAE5D0;
    const auto system=Word(b+0x34A8),record=system&&Word(system+4)==b+0x33E0?Word(system+0x10):0,t=record?Word(record+0x42C):0;
    if(t&&Word(t+0x50)==Word(record+0x430))a.target=t==own?1:t==partner?2:0;
    return a;}
sa::Player Look(uintptr_t b){
    sa::Player p;if(!b||Word(b)!=image+0xEF5D80)return p;
    p.there=Copy(b+0x70,p.at,12);p.down=spectate_gate::Shielded(b)||!(Word(b+0x33C)&0xffff);p.hides=Byte(b+0x423C+31)||Byte(b+0x423C+13);return p;}
void Learn(uint32_t world,const sa::Alien& story){
    if(spots.world!=world){spots={};spots.world=world;}
    if(!story.there||!story.hidden)return;
    for(unsigned i=0;i<spots.count;++i)if(sa::Dist(spots.at[i],story.at)<4.0f)return;
    std::memcpy(spots.at[spots.next],story.at,12);spots.next=(spots.next+1)%32;if(spots.count<32)++spots.count;}
// The nearest known place in the vents that is far enough from both players, away from the story's own Alien.
bool Spot(const sa::In& in,float (&out)[3],float away){
    // Not the same vent again (nor one beside it), if there is another.
    float best=1e9f;bool found=false;
    for(unsigned pass=0;pass<2&&!found;++pass)
    for(unsigned i=0;i<spots.count;++i){float d=1e9f;
        for(const auto& p:in.players)if(p.there)d=(std::min)(d,sa::Dist(p.at,spots.at[i]));
        if(d<away||d>=best||(in.story.there&&sa::Dist(in.story.at,spots.at[i])<sa::kCrowdM)||(!pass&&came&&sa::Dist(cameAt,spots.at[i])<12.0f))continue;
        best=d;found=true;std::memcpy(out,spots.at[i],12);}
    return found;}
// character_spawn.cpp: the create request of our own spawn.
bool PlaceIt(uint32_t leaf,uint32_t parent,float (&at)[3]){
    if(!comeReady||!mission||leaf!=sa::kAlienLeaf||parent!=mission->spare||!NpcLifecycleNativeSpawnPending(leaf,parent))return false;
    std::memcpy(at,comeAt,12);comeReady=false;return true;}
// 32FC20: thiscall(withdraw state, 0 not | 1 needs to | 2 withdrawing), the setter of the game's own scripts and behaviour tree.
int SetWithdraw(uintptr_t state,uint32_t value){__try{reinterpret_cast<void(__thiscall*)(void*,uint32_t)>(image+0x32FC20)(reinterpret_cast<void*>(state),value);return 0;}__except(EXCEPTION_EXECUTE_HANDLER){return 1;}}
void AiStep(uintptr_t alien){   // inside its own AI step (2FBEB0)
    const auto want=gate::withdraw.load(std::memory_order_relaxed);if(!want)return;
    const uintptr_t state=Word(Word(alien+0x34F0)+0x18);if(!state||Word(state+0x14)!=alien)return;
    const auto now=Word(state);
    if(want==1){if(!now)SetWithdraw(state,1);}
    else{if(now)SetWithdraw(state,0);int two=2;gate::withdraw.compare_exchange_strong(two,0);}}
void GateOff(){gate::body=0;gate::prey=0;gate::attacks=false;gate::friendBody=0;gate::withdraw=0;gate::holder=0;gate::aliens[0]=0;gate::aliens[1]=0;}
// alien_everywhere: this level's sleeping one, looked for once per world (a walk through the level's script tree).
uint32_t everyWorld=0,everyLook=0;const sa::Everywhere* every=nullptr;int everyMission=0;sa::Mission everyAs;
int MissionTenths(){float n=0;const auto m=Word(Word(image+0x12F0C88)+0x78);return m&&Copy(m+0xC3C,&n,4)&&n>0&&n<100?int(n*10.0f+0.5f):0;}
const sa::Mission* Elsewhere(uint32_t world,uint32_t now,uintptr_t& own){
    if(everyWorld!=world){everyWorld=world;every=nullptr;everyLook=now;everyMission=0;everywhere=0;}
    if(!every&&int32_t(now-everyLook)>=0){everyLook=now+5000;
        for(const auto& e:sa::kEverywhere)if(NpcLifecycleNativeSuspended(sa::kAlienLeaf,e.parent)){every=&e;break;}}
    if(!every)return nullptr;
    own=PairBody(every->parent);
    // Its script runs now, or the story has one of its own in this mission: the level's own business.
    const bool ours=own&&everywhere.load()==every->parent;
    if(!ours&&(own||!sa::EverywhereMission(MissionTenths())||!NpcLifecycleNativeSuspended(sa::kAlienLeaf,every->parent)))
        if(!NpcLifecycleNativeWoken(sa::kAlienLeaf,every->parent))return nullptr;
    everyAs={every->parent,0,every->level};return &everyAs;}
// The one the mission of this world would take: its own Alien lives, or ours is still here.
const sa::Mission* Which(uintptr_t& story,uintptr_t& own){
    for(const auto& m:sa::kMissions){const auto s=PairBody(m.story),o=PairBody(m.spare);if(s||o){story=s;own=o;return &m;}}
    story=own=0;return nullptr;}
void HuntStep(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback){
    const bool two=Config::Get().secondAlien,anywhere=Config::Get().alienEverywhere,on=(two||anywhere)&&hosting.load()&&!guest.load();
    if(!on){if(wasOn){wasOn=false;GateOff();hunt.why="off";}return;}
    wasOn=true;const auto now=GetTickCount();if(steppedAt&&uint32_t(now-steppedAt)<100)return;
    const uint32_t dt=steppedAt?(std::min)(uint32_t(now-steppedAt),1000u):0;steppedAt=now;
    const auto world=CharacterSpawnGeneration();uintptr_t story=0,own=0;const auto* m=two?Which(story,own):nullptr;
    bool alone=false;if(!m&&anywhere&&world){m=Elsewhere(world,now,own);alone=m!=nullptr;}
    if(m)mission=m;
    const uintptr_t me=npc_position_native::NativePlayer(image,Read),partner=npc_unseen_gate::friendBody.load();
    sa::In in;in.now=now;in.world=world;in.players[0]=Look(me);in.players[1]=Look(partner);in.story=See(story,me,partner);in.own=See(own,me,partner);
    in.alone=alone;in.on=playing.load()&&m&&world&&in.players[0].there&&in.players[1].there;
    Learn(world,alone?in.own:in.story);
    // Nobody has shown it a place here yet: those the level's scripts name.
    if(alone&&!spots.count){const auto add=[&](const float (&p)[3]){std::memcpy(spots.at[spots.count++],p,12);spots.next=spots.count%32;};
        add(every->at);for(const auto& p:sa::kVentPlaces)if(p.parent==every->parent)add(p.at);}
    if(leaving.load()){in.gone="a_level_change";in.scene=true;}
    else if(MovieRelayHoldsImage()||MovieRelayHoldsClock()){in.gone="a_film";in.scene=true;}
    else if(const char* scene=SceneRelayRunning()){in.gone=scene;in.scene=true;}
    else if(TogetherLately(20000)){in.gone="a_scene_for_both";in.scene=true;}   // it sets the other player down at a place of its own
    if(alone&&!in.gone){const int tenths=MissionTenths();
        if(own&&everyMission&&tenths!=everyMission){in.gone="another_mission";in.scene=true;}   // its script may want it for itself now
        else if(!sa::EverywhereMission(tenths))in.gone="not_in_this_mission";
        else if(Aliens()>(own?1u:0u))in.gone="the_story_has_one";}
    if(LiftRidesLately(15000))in.calm="a_lift";
    else if(Aliens()>(story?1u:0u)+(own?1u:0u))in.calm="another_alien";
    else if(Word(image+0x12F3358)<Word(image+0x12F3354)+(own?0u:2u))in.calm="no_room_for_a_character";
    else if(story&&(Word(story+0x3570)||Word(story+0x3574)))in.calm="the_story_alien_is_scripted";
    bool atStation=false;for(const auto& s:sa::kStations)if(m&&s.story==(alone?m->spare:m->story))for(const auto& p:in.players)
        atStation=atStation||(p.there&&!p.down&&std::fabs(p.at[1]-s.at[1])<1.5f&&std::hypot(p.at[0]-s.at[0],p.at[2]-s.at[2])<sa::kStationM);
    stationMs=atStation?stationMs+dt:0;if(!in.calm&&stationMs>=sa::kStationUseMs)in.calm="a_save_station";
    calmNow=in.calm?in.calm:"";
    if(SecondAlienMayReturn()&&hunt.phase==sa::Phase::Away)hunt.readyAt=now;   // a save took it out: no reason to stay away
    float at[3]{};const bool known=in.spot=Spot(in,at,sa::kComeM)||(alone&&Spot(in,at,sa::kNearM));   // it comes in the vents: rather near than never
    const auto before=hunt.phase;const auto preyBefore=hunt.prey;const auto caught=hunt.catches[0]+hunt.catches[1];
    const auto out=hunt.Step(in);
    if(hunt.phase!=before||hunt.prey!=preyBefore)
        AIMP_INFO("second Alien: %s -> %s (%s), prey %u; it is at %.1f,%.1f,%.1f%s, %.1f m from this player, %.1f m from the friend",sa::Name(before),sa::Name(hunt.phase),hunt.why,
            unsigned(hunt.prey),in.own.at[0],in.own.at[1],in.own.at[2],in.own.hidden?" (vent)":"",in.own.there?sa::Dist(in.own.at,in.players[0].at):-1.f,in.own.there?sa::Dist(in.own.at,in.players[1].at):-1.f);
    if(out.come&&m){if(alone){everywhere=every->parent;everyMission=MissionTenths();}
        std::memcpy(comeAt,at,12);std::memcpy(cameAt,at,12);came=comeReady=known;++comes;ownHidden=true;
        if(!NpcLifecycleNativeRequestSpawn(1,sa::kAlienLeaf,m->spare))comeReady=false;}
    if(out.remove&&own){const char* why=NpcLifecycleNativeDespawnOwn(manager,entityAssign,triggerAssign,callback,sa::kAlienLeaf,m->spare);if(!why)++leaves;}
    if(alone&&!own&&hunt.phase==sa::Phase::Away)NpcLifecycleNativeSleep(manager,entityAssign,triggerAssign,callback,sa::kAlienLeaf,every->parent);
    // For the hooks. The body last, so that nobody asks before the rest stands.
    gate::aliens[0]=story;gate::aliens[1]=own;
    if(hunt.catches[0]+hunt.catches[1]>caught){gate::othersUntil=now+sa::kOtherGrabMs;gate::holder=in.own.grabs?own:story;}
    const uintptr_t prey=!own?0:out.prey==1?me:out.prey==2?partner:0;gate::attacks=own&&!out.harmless;
    gate::friendBody=own&&out.toward==2?partner:0;gate::prey=prey;
    if(own){if(out.withdraw)gate::withdraw=1;else if(gate::withdraw.load()==1)gate::withdraw=2;}else gate::withdraw=0;
    gate::body=own;
    // The table.
    if(own&&(in.story.there||alone)){
        for(unsigned i=0;i<2;++i){const auto& p=in.players[i];if(!p.there)continue;
            if(!in.own.hidden&&sa::Dist(p.at,in.own.at)<sa::kNearM)insideMs[i]+=dt;
            if(in.story.there&&!in.own.hidden&&!in.story.hidden&&sa::Dist(p.at,in.own.at)<sa::kCrowdM&&sa::Dist(p.at,in.story.at)<sa::kCrowdM)bothNearMs+=dt;}
        if(in.own.target&&in.own.target==in.story.target)sameTargetMs+=dt;}
    if(own&&ownHidden&&!in.own.hidden){auto& e=exits[exitCount++%16];e.at=now;e.prey=hunt.prey;for(unsigned i=0;i<2;++i)e.near_[i]=in.players[i].there?sa::Dist(in.players[i].at,in.own.at):-1;
        AIMP_INFO("second Alien: out of the vents at %.1f,%.1f,%.1f: %.1f m from this player, %.1f m from the friend (%s, prey %u)",in.own.at[0],in.own.at[1],in.own.at[2],e.near_[0],e.near_[1],sa::Name(hunt.phase),unsigned(hunt.prey));}
    if(own)ownHidden=in.own.hidden;
}
// The game asks before it writes its world. Runs under the CATHODE section, in the frame's own pass.
bool __cdecl SaveGate(){
    if(!originalGate())return false;
    if(guest.load()||!Config::Get().debugSecondAlienGuard)return true;
    bool present=false;for(const auto& s:sa::kSpares)present=present||NpcLifecycleNativeOwnPairThere(s.leaf,s.parent);
    if(const auto e=everywhere.load())present=present||NpcLifecycleNativeOwnPairThere(sa::kAlienLeaf,e)||NpcLifecycleNativeWoken(sa::kAlienLeaf,e);
    const auto now=GetTickCount();Lock l;
    const bool was=saveHold.holding;const auto since=saveHold.since;
    const auto answer=saveHold.Ask(now,present);
    if(answer==sa::Save::Wait){
        if(!was){++holds;state="a_save_waits";AIMP_INFO("second Alien: the game saves; the save waits until the second Alien is out of the world");}
        return false;
    }
    if(answer==sa::Save::GaveUp){++gaveUp;lastHoldMs=now-since;state="gave_up";
        AIMP_WARN("second Alien: it does not leave after %u ms; the save is made with it, and the next load of it takes it out",lastHoldMs);return true;}
    if(was){++savesAfterHold;lastHoldMs=now-since;state="saved_without_it";
        if(takenForSave){takenForSave=false;comeback=true;savedAt=now;comebackWorld=CharacterSpawnGeneration();}
        AIMP_INFO("second Alien: out of the world after %u ms; the save is made without it",lastHoldMs);}
    return true;
}
}
void SecondAlienInstall(uintptr_t base){
    if(attempted)return;attempted=true;image=base;
    uint8_t got[15]{};const uint8_t tail[]={0x8B,0x48,0x08,0x8A,0x81,0x5D,0x9D,0,0,0xC3};
    __try{std::memcpy(got,reinterpret_cast<const void*>(base+kSaveGate),sizeof(got));}__except(EXCEPTION_EXECUTE_HANDLER){return;}
    installed=got[0]==0xA1&&!std::memcmp(got+5,tail,sizeof(tail))&&
        HookFunction(reinterpret_cast<void*>(base+kSaveGate),reinterpret_cast<void*>(&SaveGate),reinterpret_cast<void**>(&originalGate));
    // Without the gate a save could hold it: then there is none.
    const uint8_t setter[]={0x8B,0x44,0x24,0x04,0x53,0x56,0x8B,0xF1,0x33,0xDB,0x89,0x06};uint8_t code[sizeof(setter)]{};
    if(installed&&Copy(base+0x32FC20,code,sizeof(code))&&!std::memcmp(code,setter,sizeof(setter))){gate::ai=&AiStep;gate::place=&PlaceIt;}
    if(installed)AIMP_INFO("second Alien: save gate hook (375DF0)=1, withdraw setter (32FC20)=%d",int(gate::ai.load()!=nullptr));
    else AIMP_WARN("second Alien: save gate hook (375DF0)=0; no second Alien in this game");
}
void SecondAlienSession(bool visits,bool plays,bool hosts,bool leaves){guest=visits;playing=plays;hosting=hosts;leaving=leaves;}
void SecondAlienSpawned(uint32_t leaf,uint32_t parent){
    const int i=sa::SpareIndex(leaf,parent);if(i<0||guest.load())return;
    Lock l;mine[i]=CharacterSpawnGeneration();
}
bool SecondAlienMayReturn(){
    Lock l;if(!comeback)return false;
    if(comebackWorld!=CharacterSpawnGeneration()){comeback=false;return false;}
    if(uint32_t(GetTickCount()-savedAt)<sa::kComebackMs)return false;
    comeback=false;return true;
}
void SecondAlienPhase(void* manager,NpcLifecycleAssign entityAssign,NpcLifecycleAssign triggerAssign,NpcLifecycleCallback callback){
    CoopDifficultyPhase(image,hosting.load()&&playing.load()&&!guest.load());
    crowd_test::Phase(manager,reinterpret_cast<void*>(entityAssign),reinterpret_cast<void*>(triggerAssign),reinterpret_cast<void*>(callback));      // twin only
    if(gate::ai.load())HuntStep(manager,entityAssign,triggerAssign,callback);
    if(!Config::Get().debugSecondAlienGuard)return;
    const bool visits=guest.load(),plays=playing.load();
    const auto now=GetTickCount();const auto world=CharacterSpawnGeneration();
    // The one of alien_everywhere leaves for a save like a spare, and its script's bits are back before the save is made.
    if(const auto e=everywhere.load();e&&!guest.load()){bool holding;{Lock l;holding=saveHold.holding;}
        if(holding){if(NpcLifecycleNativeOwnPairThere(sa::kAlienLeaf,e)){if(!NpcLifecycleNativeDespawnOwn(manager,entityAssign,triggerAssign,callback,sa::kAlienLeaf,e)){Lock l;takenForSave=true;}}
            else NpcLifecycleNativeSleep(manager,entityAssign,triggerAssign,callback,sa::kAlienLeaf,e);}}
    const bool asked=Word(Word(image+0x134EF40)+0x80)==sa::kStationLeaf;uint32_t holdSince=0;bool holds=false;
    {Lock l;holdSince=saveHold.since;holds=saveHold.holding;if(!holds)ventWaits=false;}
    // The gate was lent to a save (the option is off): an address of a body that is gone must not stay in it, the engine gives it to the next character.
    if(!wasOn&&!holds&&gate::body.load())GateOff();
    for(unsigned i=0;i<sa::kSpareCount;++i){
        const auto& s=sa::kSpares[i];const bool body=NpcLifecycleNativeOwnPairBody(s.leaf,s.parent);
        bool forSave,due;
        const bool hosts=visits&&(!plays||(body&&NpcLifecycleNativeOwnPairHosts(s.leaf,s.parent)));
        {Lock l;
            forSave=saveHold.holding&&!visits;
            due=leftovers[i].Due(now,world,body,world&&mine[i]==world,hosts,visits?sa::kGuestSettleMs:sa::kSettleMs);
            if(removing[i]&&!body&&!forSave)removing[i]=false;
            if(!forSave&&!due)continue;
            if(removing[i]&&uint32_t(now-removedAt[i])<sa::kRetryMs)continue;
        }
        if(!body&&!NpcLifecycleNativeOwnPairThere(s.leaf,s.parent))continue;
        // A save the player asked for, and somebody may be looking at it: a moment to reach a vent.
        if(forSave&&body&&asked&&uint32_t(now-holdSince)<sa::kSaveVentMs){
            const uintptr_t me=npc_position_native::NativePlayer(image,Read),partner=npc_unseen_gate::friendBody.load(),b=PairBody(s.parent);
            const auto it=See(b,me,partner);
            if(sa::MaySee(Look(me),it)||sa::MaySee(Look(partner),it)){Lock l;if(!ventWaits)++saveVents;ventWaits=true;gate::prey=0;gate::attacks=false;gate::withdraw=1;gate::body=b;state="runs_for_a_vent_before_a_save";continue;}}
        const char* why=NpcLifecycleNativeDespawnOwn(manager,entityAssign,triggerAssign,callback,s.leaf,s.parent);
        Lock l;
        if(why){state=why;continue;}   // in a grab, not complete yet: the next frame asks again
        ++calls;removing[i]=true;removedAt[i]=now?now:1;
        if(forSave){if(mine[i]==world)takenForSave=true;AIMP_INFO("second Alien: %s's %08X leaves the world for the save",s.level,s.parent);}
        else{++cleaned;state="cleaned";AIMP_INFO("second Alien: this save holds %s's %08X, which the game itself never spawns; taken out of the world%s",s.level,s.parent,visits?" (the host has none)":"");}
    }
}
std::string SecondAlienJson(){
    unsigned there=0;for(const auto& s:sa::kSpares)there+=NpcLifecycleNativeOwnPairBody(s.leaf,s.parent)?1u:0u;
    std::string table;
    {char row[900];std::snprintf(row,sizeof(row),"\"on\":%s,\"mission\":\"%s\",\"phase\":\"%s\",\"why\":\"%s\",\"calm\":\"%s\",\"prey\":%u,\"storyHunts\":%u,\"spots\":%u,\"comes\":%u,\"leaves\":%u,"
        "\"hunts\":[%u,%u],\"huntMs\":[%u,%u],\"switches\":%u,\"moved\":%u,\"catches\":{\"story\":%u,\"second\":%u},\"bothNearMs\":%u,\"sameTargetMs\":%u,\"insideMs\":[%u,%u],"
        "\"spared\":%u,\"attacksRefused\":%u,\"withdraw\":%d,\"saveVents\":%u,\"exitCount\":%u,\"exits\":[",
        wasOn?"true":"false",mission?mission->name:"",sa::Name(hunt.phase),hunt.why,calmNow,unsigned(hunt.prey),unsigned(hunt.hunted),spots.count,comes,leaves,
        hunt.hunts[1],hunt.hunts[2],hunt.huntMs[1],hunt.huntMs[2],hunt.switches,hunt.moved,hunt.catches[0],hunt.catches[1],bothNearMs,sameTargetMs,insideMs[0],insideMs[1],
        gate::spared.load(),gate::attacksRefused.load(),gate::withdraw.load(),saveVents,exitCount);table=row;
     for(unsigned i=0;i<(std::min)(exitCount,16u);++i){std::snprintf(row,sizeof(row),"%s[%.1f,%.1f,%u]",i?",":"",exits[i].near_[0],exits[i].near_[1],unsigned(exits[i].prey));table+=row;}table+="]";}
    Lock l;char out[420];
    std::snprintf(out,sizeof(out),"{\"installed\":%s,\"guest\":%s,\"inWorld\":%u,\"state\":\"%s\",\"holding\":%s,\"holds\":%u,\"savedWithout\":%u,\"gaveUp\":%u,"
        "\"lastHoldMs\":%u,\"despawns\":%u,\"cleaned\":%u,\"comeback\":%s,\"hunt\":{",installed?"true":"false",guest.load()?"true":"false",there,state,
        saveHold.holding?"true":"false",holds,savesAfterHold,gaveUp,lastHoldMs,calls,cleaned,comeback?"true":"false");
    return out+table+"}}";
}
}
