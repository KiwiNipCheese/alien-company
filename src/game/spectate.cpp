#include "game/spectate.h"
#include "game/spectate_gate.h"
#include "game/spectate_policy.h"
#include "game/after_kill.h"
#include "game/spectate_watch.h"
#include "game/copy_sight.h"
#include "game/full_player_copy.h"
#include "game/full_player_traversal.h"
#include "game/beat_relay.h"
#include "game/checkpoint_control.h"
#include "game/ending.h"
#include "game/own_load.h"
#include "game/own_interaction.h"
#include "game/character_spawn.h"
#include "game/entity_path.h"
#include "game/copy_pose.h"
#include "game/full_player_equipment.h"
#include "game/join_arrival.h"
#include "game/native_health_sync.h"
#include "game/npc_position_native.h"
#include "game/npc_paired_native.h"
#include "game/stand_inside.h"
#include "game/player_hiding_kill_native.h"
#include "game/player_teleport.h"
#include "game/trigger_policy.h"
#include "game/world_animation.h"
#include "net/spectate_wire.h"
#include "net/share_channel.h"
#include "net/transport.h"
#include "render/hud_notice_policy.h"
#include "core/code_signature.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <Xinput.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aimp { namespace {
namespace sp=spectate;namespace sw=spectate_wire;
// Retail dde66521..., RVAs.
constexpr uintptr_t kWorld=0x12F0C88,kManager=0x134EF40,kCathode=0x134EF48,kCharacterVt=0xEF5D80,kFreeCameraVt=0xDC6914;
constexpr uintptr_t kCameraUpdate=0x36730;   // FreeCamera slot 1, thiscall(float dt): orbit of +20C, RET 4
constexpr uintptr_t kRay=0x3EBAB0;           // cdecl(from, to, &fraction, normal, filter): closest Havok ray hit
constexpr uintptr_t kVisible=0x38B140,kEnterHidden=0x3C0070,kLeaveHidden=0x3C0220,kSetFlag=0x385B10,
    kDrawn=0x291B00;   // ecx = body+3F0, one byte: its meshes and nothing else (what 38B140 does besides setting +2D9/+2DA)
// The screen fade (object 15D0970): +1B44 0 clear, 1 black, 2 fading in, 3 fading out. An Alien's kill (249FA0) fades out and
// its end (5F2390) leaves 1: in retail the reload that follows a death fades in again.
constexpr uintptr_t kFadeState=0x15D0970+0x1B44;
// A save station (Archetypes\\Gameplay\\Save_Terminal): its Checkpoint_1, whose finished_saving fires on the host's real save and
// on the client's no-save path alike (session_guards.cpp). The save request 3A90B0(type,1,0,0) raises +AC0 and, for a manual
// save (type 1), +AC1: the modal "Overwrite save data?" that 3C7A50 then opens.
constexpr uint32_t kStationLeaf=0x7FD2B983,kFinishedSaving=0x5BACEF5D,kTriggerPin=0xD9D0CA29;
constexpr uintptr_t kSaveRequest=0x3A90B0,kSaveAsks=0xAC1;
// The player's own camera ([world+58]+1DC) and its FollowBehavior: +1FC yaw / pi against the body, +200 pitch / (pi/2). Both setters are thiscall(float, at once), RET 8;
// 33540 calls them with 0 when an animated camera ends.
constexpr uintptr_t kFollowVt=0xDC65F0,kSetPitch=0x2C730,kSetYaw=0x2DF30;
constexpr uint32_t kRayFilter=0xA;           // the line-of-sight filter of 3744A0
constexpr uint32_t kNoGrapples=30,kNoAttacks=31;

uintptr_t image=0;bool attempted=false,ready=false;const char* installReason="not_installed";
SRWLOCK mutex=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&mutex);}~Lock(){ReleaseSRWLockExclusive(&mutex);}};
enum class Side : uint8_t {Off,Host,Client};

// Under `mutex`.
Side side=Side::Off;uint64_t authority=0,peer=0,stream=0;
sp::Ledger ledger;sp::Own own;sw::Receiver receiver;sw::Notice heard;bool haveHeard=false;
uint32_t sequence=0,lastSent=0,quietSends=0;sw::Notice lastNotice;bool sentAny=false;
struct Stats {
    uint32_t downs[2]{},returns[2]{},absorbed=0,refusedBothDown=0,refusedHiding=0,overdue=0,teleports=0,teleportFailures=0;
    uint32_t sent=0,sendFailed=0,received=0,rejected=0,hides=0,shows=0,copyHides=0,copyShows=0,faults=0,partnerGone=0;
    uint32_t cameraOn=0,cameraOff=0,cameraUpdates=0,rays=0,rayHits=0,looks=0;
    const char* lastRefusal="none";const char* lastReturn="none";uint32_t lastWatchMs=0;
} stats;
bool leverCamera=false;
sp::GameOver gameOver;sp::SaveLoop saveLoop;bool gameOverOlder=false;bool gameOverAllowed=false,gameOverAlone=false;std::atomic<uintptr_t> gameOverBody{0};   // the host's own body it keeps
// Host without a partner (it left, or is on its way back): its own body, whose death is a game over too; 0 otherwise.
std::atomic<uintptr_t> aloneBody{0};sp::DeadHost deadHost;
std::atomic<uint32_t> aloneGrace{0};             // the partner left while this player was down: protected until this tick (|1)
sp::Arrival arrival;std::atomic<uintptr_t> arriving{0};std::atomic<bool> hostsNow{false};uint32_t arrivals=0,arrivedUntil=0;      // host: the body of a friend that does not play yet (frame pass)
bool AloneGrace(uint32_t now){const auto until=aloneGrace.load(std::memory_order_relaxed);return until&&int32_t(until-now)>0;}
// Save stations. `usedSerial/usedParent`: this machine's own player's last use. Host: what it has answered of the friend's.
uint32_t usedSerial=0,usedParent=0,friendSerial=0;bool friendSerialKnown=false;sp::StationSave stationSave;
// The level's own game over (spectate_policy.h Scripted). `tell*`: client, what it tells the host; `friendTold`: host, what it heard last.
constexpr uintptr_t kScriptedGameOver=0x3A1460;  // thiscall(game session, bool, bool), RET 8: +8 := 5, the menu, a world that stands still
constexpr uint32_t kAllyMonitor=0xD6D1A908u,kAllyKilled=0xFD5F9875u;   // Global/PlayerKilledAllyMonitor_1.ally_killed
using GameOverFn=void(__thiscall*)(void*,uint32_t,uint32_t);GameOverFn originalGameOver=nullptr;
std::atomic<uint32_t> ownAllyKillAt{0};std::atomic<bool> follows{false};
uint32_t tellSerial=0,tellAt=0,friendTold=0,friendToldAt=0;
struct {uint32_t begun=0,alone=0,dropped=0,told=0,heard=0,native=0;} scripted;
uint32_t leverStation=0;                         // twin: the station (instance hash) this player "uses"
// Free look, the partner's eyes, the medkit (spectate_watch.h). Frame pass; what the notice and the status read is under `mutex`.
namespace wt=spectate_watch;
constexpr uint32_t kMedkit=0x4B44454D;           // stationParent of a client that helped its partner up: no station, nothing to save
struct WatchState {
    std::atomic<bool> eyes{false};bool eyesShown=false;wt::Eye eye;wt::Near close;wt::Press key;uint32_t padAgain=0,toggles=0;std::atomic<bool> leverKey{false},leverHelp{false};
    float stations[16][3]{};unsigned count=0;uint32_t scanned=0,scanAt=0;float stationM=-1;
    wt::Revive revive;uint32_t leftMs=0,done=0;int medkits=0;bool offered=false;const char* reason="off";
} watch;
uint32_t stationUses=0,stationReleases=0,stationSaves=0;const char* stationReason="none";
std::atomic<uint32_t> silentSaveUntil{0};       // the save the friend's station asked for goes in without the question
// What the frame pass applied, frame pass only.
struct Applied {
    uint32_t generation=0;uintptr_t local=0,copy=0;bool localHidden=false,copyHidden=false;
    uint32_t copyFellAt=0;                     // the partner went down by an ordinary blow: its body falls first (copy_pose.h)
    uint8_t localFlags=0,copyFlags=0;          // logic flags this module set (bit 0: 30, bit 1: 31)
    bool camera=false;uintptr_t manager=0,freeCamera=0,target=0;uint8_t saved[0x150]{};
} applied;
// Frame pass writes, the camera hook (same thread) reads and writes.
sp::Orbit orbit;std::atomic<bool> cameraActive{false};
float lastDistance=0,lastPivot[3]{},lastCamera[3]{};
uint32_t watchStarted=0;sp::LeftKill leftKill,unheldKill,dyingCopy;std::atomic<bool> dyingCopyOff{false},dyingCopyAsked{false};own_interaction::Down copyLetGo;
// Standing up inside: how long the notice says it, and the friend's last place on this host while it is away.
std::atomic<uint32_t> insideSaid{0},partnerInsideSaid{0},partnerBackAt{0};
struct LastCopy {bool valid=false;uint32_t generation=0,since=0;float at[3]{};} lastCopy;
std::atomic<uint32_t> ownScriptKillAt{0};        // the same blow on this machine's own player
sp::KeptView keptView;bool viewReady=false;uint32_t viewKept=0,viewMissing=0;
std::atomic<int> losePartner{0};uint32_t loseUntil=0;    // twin: the partner is gone from the next down on; 2: as it was before kKillBeginsMs
std::atomic<uint32_t> copyScriptKillAt{0};       // the blow of such a kill on the partner's copy (Lethal): the command is gone from the body by the next frame

bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
float Float(uintptr_t at){float v=0;Copy(at,&v,4);return v;}
bool Write(uintptr_t at,const void* in,size_t n){if(!at)return false;
    __try{std::memcpy(reinterpret_cast<void*>(at),in,n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
template<class T> bool Put(uintptr_t at,T v){return Write(at,&v,sizeof(v));}

using BodyFn=void(__thiscall*)(void*);using FlagFn=void(__thiscall*)(void*,uint32_t);using LogicFn=void(__thiscall*)(void*,uint32_t,uint32_t);
using RayFn=bool(__cdecl*)(const float*,const float*,float*,float*,uint32_t);
using UpdateFn=void(__thiscall*)(void*,float);UpdateFn originalUpdate=nullptr;
// The partner's copy is only not DRAWN (291B00): 38B140 marks a body invisible (+2D9/+2DA) and 3C0070 takes its floor (+267/+268).
bool CallHide(uintptr_t body,bool hide,bool copy){
    __try{
        if(copy){reinterpret_cast<FlagFn>(image+kDrawn)(reinterpret_cast<void*>(body+0x3F0),hide?1:0);return true;}
        reinterpret_cast<FlagFn>(image+kVisible)(reinterpret_cast<void*>(body),hide?1:0);
        reinterpret_cast<BodyFn>(image+(hide?kEnterHidden:kLeaveHidden))(reinterpret_cast<void*>(body));
        // 3C0070 also marks the body airborne (+266, fall time +1D0): a player's input service (279C80) then starts the
        // fall action, whose camera mode pitches this machine's own view down (for the copy too, inside its ownership window).
        if(hide){*reinterpret_cast<volatile uint8_t*>(body+0x266)=0;*reinterpret_cast<volatile float*>(body+0x1D0)=0;}
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
// Whom the Alien takes is dead in retail: the end of that grab leaves the victim's body without collision (+267/+268) for good. Here it is only down,
// and its copy fell out of the world: 13.76, 13.55, 13.09, 12.29, 11.41 m each 0.1 s, 461 m in 8 s, until the engine removed it and the friend's
// session ended. 3C0220, the engine's own way back, gives the floor and the gravity again.
bool NoFloor(uintptr_t body){return Byte(body+0x267)||Byte(body+0x268);}
bool CallFloor(uintptr_t body){
    __try{reinterpret_cast<BodyFn>(image+kLeaveHidden)(reinterpret_cast<void*>(body));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool CallFlag(uintptr_t body,uint32_t index,bool on){
    __try{reinterpret_cast<LogicFn>(image+kSetFlag)(reinterpret_cast<void*>(body),index,on?1:0);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
// 3EBAB0 reads both ends with movaps (3EBACD, 3EBAE9): they are copied to aligned places here. FallSpin's were not aligned; every one of its rays
// faulted, unseen, and the partner fell on its back whatever stood there (0.10.20: 3 falls of 3; the twins: 291 of them).
bool CallRay(const float* a,const float* b,float& fraction,bool& hit){
    alignas(16) const float from[4]={a[0],a[1],a[2],0};alignas(16) const float to[4]={b[0],b[1],b[2],0};alignas(16) float normal[4]{};fraction=1;
    __try{hit=reinterpret_cast<RayFn>(image+kRay)(from,to,&fraction,normal,kRayFilter);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){hit=false;return false;}}

bool Character(uintptr_t body){return body&&Word(body)==image+kCharacterVt&&Word(body+0x344)==body;}
bool Alive(uintptr_t body){return Character(body)&&(Word(body+0x33C)&0xFFFF)!=0;}
// A grab's or a kill's victim action is current (Alien, Joe, break-out, finisher), or the paired byte is up.
bool VictimAction(uintptr_t body){
    const auto action=Word(body+0x36C),vt=action?Word(action)-uint32_t(image):0u;
    return vt==0xEAE690||vt==0xEAE278||vt==0xEADE68||vt==0xEAE4B8||vt==0xEAE3F8;}
bool Paired(uintptr_t body){return Byte(body+0x297)||VictimAction(body);}
// The reaction to a deadly blow. A body that lives on never leaves it by itself.
bool DeathReaction(uintptr_t body){const auto action=Word(body+0x36C);return action&&Word(action)==image+0xEAC340;}
// Inside a cupboard or another concealment (logic flags 13 + 31, invisible 2D9), on the way in or out of it, or in a kill the
// level's script plays (vent traps). A device, a ladder, a vent's climb is none of that.
bool Concealed(uintptr_t body){if(!Config::Get().spectateDevices&&(Word(body+0x3570)||Word(body+0x3574)))return true;
    return Byte(body+0x423C+13)!=0||world_animation::PlaysHidingOrKill(body,[](uintptr_t at){return Word(at);});}

bool Enabled(){return Config::Get().spectate;}
// The FollowBehavior of the camera that hangs on this machine's own player; 0: another one is there.
uintptr_t OwnFollow(uintptr_t local){
    const auto manager=Word(Word(image+kWorld)+0x58),camera=manager?Word(manager+0x1DC):0;if(!camera||!local||Word(camera+0x148)!=local)return 0;
    const auto list=Word(camera+0xBC),n=Word(camera+0xC0);
    for(uint32_t i=0;list&&i<n&&i<24;++i){const auto b=Word(list+4*i);if(b&&Word(b)==image+kFollowVt&&Word(b+0x34)==camera)return b;}
    return 0;}
void KeepView(uintptr_t local,bool away,bool rises){
    if(!viewReady||!Config::Get().spectateLevelView||!Character(local)){keptView={};return;}
    if(!away&&!rises){keptView.have=false;return;}
    const auto follow=OwnFollow(local);if(!follow){++viewMissing;return;}
    if(!keptView.Step(away,rises,Float(follow+0x1FC)))return;
    using TurnFn=void(__thiscall*)(void*,float,uint32_t);
    __try{reinterpret_cast<TurnFn>(image+kSetPitch)(reinterpret_cast<void*>(follow),0.f,1);reinterpret_cast<TurnFn>(image+kSetYaw)(reinterpret_cast<void*>(follow),keptView.yaw,1);++viewKept;}
    __except(EXCEPTION_EXECUTE_HANDLER){viewReady=false;}}
bool Stations(){return Enabled()&&Config::Get().spectateStation;}
using SaveRequestFn=uint32_t(__thiscall*)(void*,uint32_t,uint32_t,uint32_t,uint32_t);
SaveRequestFn originalSaveRequest=nullptr;
uint32_t __fastcall SaveRequest(void* self,void*,uint32_t type,uint32_t a,uint32_t b,uint32_t c){
    ShareNoteSaveRequest(type==1);
    const auto result=originalSaveRequest(self,type,a,b,c);
    const auto until=silentSaveUntil.load();
    if(until&&type==1&&int32_t(until-GetTickCount())>0){silentSaveUntil=0;
        if(Byte(reinterpret_cast<uintptr_t>(self)+kSaveAsks)){Put<uint8_t>(reinterpret_cast<uintptr_t>(self)+kSaveAsks,0);
            AIMP_INFO("spectate: the friend's save goes in without asking");}}
    return result;
}
// The mod's own keys, only while this game has the focus: E / A to help, Space / Y for the view. The game's own maps are off for a downed player.
void Keys(uint32_t now,bool& help,bool& view){
    help=view=false;if(twin::Active()){help=watch.leverHelp.load();view=watch.leverKey.exchange(false);return;}
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);if(pid!=GetCurrentProcessId())return;
    help=(GetAsyncKeyState('E')&0x8000)!=0;view=(GetAsyncKeyState(VK_SPACE)&0x8000)!=0;
    if(watch.padAgain&&int32_t(now-watch.padAgain)<0)return;      // asking for a pad that is not there is slow
    using GetState=DWORD(WINAPI*)(DWORD,XINPUT_STATE*);
    static const auto get=[]{const auto dll=LoadLibraryW(L"xinput1_4.dll");return dll?reinterpret_cast<GetState>(GetProcAddress(dll,"XInputGetState")):nullptr;}();
    XINPUT_STATE pad{};if(!get||get(0,&pad)!=ERROR_SUCCESS){watch.padAgain=(now+10000)|1;return;}
    help|=(pad.Gamepad.wButtons&XINPUT_GAMEPAD_A)!=0;view|=(pad.Gamepad.wButtons&XINPUT_GAMEPAD_Y)!=0;
}
// This player's own medkits ([world+44], 34 rows from +68: item, ..., +8 the count).
uintptr_t Medkits(int& count){
    count=0;const auto world=Word(image+kWorld),inventory=world?Word(world+0x44):0;if(!inventory)return 0;
    for(unsigned i=0;i<34;++i){const auto item=Word(inventory+0x68+20*i);char name[16]{};
        if(item&&Copy(Word(item+8),name,sizeof(name)-1)&&!std::strcmp(name,"small_medikit")){count=int(Word(inventory+0x68+20*i+8));return count>0?item:0;}}
    return 0;
}
// 38DEA0 (thiscall inventory, item, 1; ret 8): exactly one less, as 38EB50 does after every use. full_player_equipment.cpp hooks it: its first five bytes are the
// jump to there, so what is compared are the ones behind (six seconds held, nothing taken).
bool SpendMedkit(){
    int before=0,after=0;const auto item=Medkits(before);if(!item)return false;
    static const uint8_t want[]={0x8B,0x7C,0x24,0x10,0x33,0xDB,0x33,0xC0,0x8D,0x4E,0x68};uint8_t got[sizeof(want)]{};
    if(!Copy(image+0x38DEA5,got,sizeof(got))||std::memcmp(got,want,sizeof(want)))return false;
    using DebitFn=bool(__thiscall*)(void*,uintptr_t,uint32_t);
    __try{reinterpret_cast<DebitFn>(image+0x38DEA0)(reinterpret_cast<void*>(uintptr_t(Word(Word(image+kWorld)+0x44))),item,1);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    Medkits(after);return after==before-1;
}
// The partner of lane `other` used a station (lock held).
void StationUsed(unsigned user,const char* who){
    ++stationUses;const unsigned other=user^1;
    if(ledger.Release(other,GetTickCount())){++stationReleases;stationReason="released";AIMP_INFO("spectate: the %s used a save station: the other player stands up there",who);}
    else{stationReason="nobody_down";AIMP_INFO("spectate: the %s used a save station; nobody is down",who);}
}
uint32_t ReturnMs(){return sp::ReturnMs(Config::Get().spectateReturnS);}
unsigned ReturnShown(){const auto ms=ReturnMs();return ms==sp::kNever?0:ms;}     // status and log: 0 = never

// Every lethal outcome of a player that is let through is said, with its reason: a death without one is hard to explain.
void Refused(const char* who,const char* why){
    static std::atomic<uint32_t> last{0};static std::atomic<const char*> lastWhy{nullptr};const auto now=GetTickCount();
    if(lastWhy.exchange(why)==why&&uint32_t(now-last.load())<2000)return;last=now;
    AIMP_WARN("spectate: the %s's lethal outcome stands: %s",who,why);
}
// The game over nobody's blow made. Lock not held.
void ScriptedBegin(const char* who,bool alone){
    FullPlayerNativeContext c;const bool have=FullPlayerCopyContext(c,false)&&c.base==image;
    const auto local=have?uintptr_t(c.local):npc_position_native::NativePlayer(image,Read);if(!local)return;
    const auto now=GetTickCount();const bool held[2]={Paired(local),have&&Paired(c.body)};
    {Lock l;if(gameOver.active)return;
        gameOver.Begin(CharacterSpawnGeneration(),now,true);saveLoop.Over(true,now);gameOverAlone=alone;gameOverBody.store(local,std::memory_order_release);
        stats.lastRefusal="scripted_game_over";++scripted.begun;scripted.alone+=alone;
        spectate_gate::shielded[0].store(local,std::memory_order_relaxed);if(have)spectate_gate::shielded[1].store(c.body,std::memory_order_relaxed);
        for(unsigned i=0;i<2;++i)if(held[i])spectate_gate::downAt[i].store(now|1,std::memory_order_relaxed);}      // a grab that runs is let go after its time
    AIMP_WARN("spectate: GAME OVER (%s): the world runs on, the host's last save loads in this game%s",who,alone?"":" and the partner joins it there");
}
enum class OverWhy : uint8_t {Down,Innocent,Clock};std::atomic<OverWhy> overWhy{OverWhy::Down};      // what the notice says of a game over nobody's blow made
// In the script's own pass, CATHODE lock held.
void __fastcall ScriptedGameOver(void* self,void*,uint32_t a,uint32_t b){
    const uint32_t now=GetTickCount(),kill=ownAllyKillAt.load();sp::ScriptedView v;v.alone=aloneBody.load(std::memory_order_acquire)!=0;v.ownKill=kill&&uint32_t(now-kill)<sp::kOwnKillMs;
    if(Enabled()){Lock l;v.host=side==Side::Host;v.client=side==Side::Client||follows.load();v.allowed=gameOverAllowed;}
    const auto answer=Enabled()?sp::ScriptedAnswer(v):sp::Scripted::Native;
    switch(answer){
    case sp::Scripted::Host:overWhy=OverWhy::Innocent;ScriptedBegin("the level's own: an innocent was killed",false);return;
    case sp::Scripted::Alone:overWhy=OverWhy::Innocent;ScriptedBegin("the level's own, the partner is away",true);return;
    case sp::Scripted::TellHost:{Lock l;++scripted.told;if(!++tellSerial)++tellSerial;tellAt=now?now:1;}
        AIMP_WARN("spectate: this player killed an innocent; the level's own game over is the host's to make: told");return;
    case sp::Scripted::Drop:{Lock l;if(scripted.dropped++)return;}
        AIMP_WARN("spectate: the level's own game over is left out here; the host's script decides it");return;
    default:break;}
    {Lock l;++scripted.native;}AIMP_WARN("spectate: the level's own game over runs as in retail (host %d, client %d, allowed %d, alone %d)",v.host,v.client,v.allowed,v.alone);
    originalGameOver(self,a,b);
}
// Host, inside the native health commit (native_health_sync.cpp). No native call, no lock held by the caller.
bool Lethal(uintptr_t body,uint32_t current,uint32_t maximum,uint32_t& keep){
    if(!Enabled()||!current||!maximum)return false;
    // Until the last save is loaded, with or without the partner's copy.
    if(body==gameOverBody.load(std::memory_order_acquire)){Lock l;if(gameOver.active){++stats.absorbed;keep=current;return true;}}
    if(body==aloneBody.load(std::memory_order_acquire)){
        // Nobody else is up: what both down is for two. A real death would leave a dead player no friend can join.
        const auto now=GetTickCount();
        if(AloneGrace(now)){Lock l;++stats.absorbed;keep=current;return true;}
        if(!sp::GameOver::Takes(true,true,true,PlayerHidingKillNativeOwnsVictim(body),PlayerHidingKillNativeDeathBlow(body),false,true)){Refused("host","alone, and the drag-out has not come to its last blow");return false;}
        {Lock l;if(!gameOver.active)saveLoop.Over(false,now);gameOver.Begin(CharacterSpawnGeneration(),now);gameOverAlone=true;gameOverBody.store(body,std::memory_order_release);stats.lastRefusal="alone";}
        keep=maximum/2?maximum/2:1;spectate_gate::downAt[0].store(now|1,std::memory_order_relaxed);spectate_gate::shielded[0].store(body,std::memory_order_relaxed);
        AIMP_WARN("spectate: GAME OVER (the host's lethal outcome, alone): it does not die, its last save loads in this game");
        return true;}
    FullPlayerNativeContext c;const bool bound=FullPlayerCopyContext(c,false)&&c.base==image;
    if(!bound||(body!=c.local&&body!=c.body)){
        if(!bound&&body==npc_position_native::NativePlayer(image,Read))Refused("own player","no partner's body is bound here");
        return false;}
    if(body==c.body&&body==arriving.load(std::memory_order_acquire)){Lock l;if(side==Side::Off){++stats.absorbed;keep=current;return true;}}
    const unsigned lane=body==c.local?0:1;const auto other=lane?c.local:c.body;
    const bool killOwns=PlayerHidingKillNativeOwnsVictim(body),deathBlow=PlayerHidingKillNativeDeathBlow(body),concealed=Concealed(body);
    const bool hiding=!sp::HidingAllows(killOwns,deathBlow,concealed),paired=Paired(body),otherAlive=Alive(other);
    const auto now=GetTickCount();
    sp::Verdict v;uint32_t serial=0;
    {Lock l;
        if(side!=Side::Host){Refused(lane?"copy":"own player",side==Side::Client?"the host decides it":"no session with a partner in play");return false;}
        if(!haveHeard&&!ledger.Shielded(lane,now)){stats.lastRefusal="partner_without_spectate";Refused(lane?"client":"host","the partner's game has not said that it can stand up again");return false;}
        const bool otherDown=ledger.NobodyLeft(lane^1,now);
        if(gameOver.active){++stats.absorbed;keep=current;return true;}
        if(!ledger.Shielded(lane,now)&&sp::GameOver::Takes(gameOverAllowed,lane==0,otherAlive,killOwns,deathBlow,concealed,otherDown)){
            gameOver.Begin(c.generation,now);saveLoop.Over(false,now);gameOverAlone=false;gameOverBody.store(c.local,std::memory_order_release);keep=maximum/2?maximum/2:1;
            stats.lastRefusal=otherDown?"partner_already_down":"authored_hiding_kill";++(otherDown?stats.refusedBothDown:stats.refusedHiding);
            spectate_gate::downAt[lane].store(now|1,std::memory_order_relaxed);
            spectate_gate::shielded[0].store(c.local,std::memory_order_relaxed);spectate_gate::shielded[1].store(c.body,std::memory_order_relaxed);
            AIMP_WARN("spectate: GAME OVER (the %s's lethal outcome, %s): nobody dies, the host loads its last save and the partner joins it there",
                lane?"client":"host",stats.lastRefusal);
            return true;}
        if(hiding&&!ledger.Shielded(lane,now)){++stats.refusedHiding;stats.lastRefusal="authored_hiding_kill";
            const auto request=Word(body+0x3570);
            AIMP_INFO("spectate: the %s's lethal outcome stands (hidden or in an authored kill: flag %u, command %08X, drag-out %d): normal death",
                lane?"client":"host",Byte(body+0x423C+13),request?Word(request+0x34):0u,killOwns);
            return false;}
        v=ledger.Lethal(lane,otherAlive,paired,now);serial=ledger.lane[lane].serial;
        if(v==sp::Verdict::Absorbed)++stats.absorbed;
        else if(v==sp::Verdict::Refused){++stats.refusedBothDown;stats.lastRefusal=otherAlive?"partner_already_down":"partner_dead";}
        else ++stats.downs[lane];
        if(v==sp::Verdict::Downed)spectate_gate::downAt[lane].store(now|1,std::memory_order_relaxed);
        if(v!=sp::Verdict::Refused)spectate_gate::shielded[lane].store(body,std::memory_order_relaxed);
    }
    if(v==sp::Verdict::Refused){AIMP_INFO("spectate: the %s's lethal outcome stands (partner down or dead): normal death",lane?"client":"host");return false;}
    if(v==sp::Verdict::Absorbed){keep=current;return true;}
    const bool byScript=world_animation::PlaysScriptKill(body,[](uintptr_t at){return Word(at);})!=0||(lane?spectate_gate::CopyTaken(now):spectate_gate::OwnTaken(now));if(byScript)(lane?copyScriptKillAt:ownScriptKillAt)=now|1;
    const uint32_t half=maximum/2?maximum/2:1;keep=half>maximum?maximum:half;
    AIMP_INFO("spectate: the %s's player is DOWN (#%u, HP %u -> %u instead of 0, %s)",lane?"client":"host",serial,current,keep,
        PlayerHidingKillNativeOwnsVictim(body)?"dragged out of a cupboard":paired?"inside a grab":byScript?"in a kill of the level's script":"ordinary damage");
    return true;
}

// Twin only (twin-spectate:view): the camera stands still round the partner, whatever is in the way; pictures side by side need the same view.
struct FixedView {std::atomic<bool> on{false};std::atomic<float> yaw{0},pitch{0},distance{2.4f},height{1.f};} fixedView;
// FreeCamera's update, only while its mode byte is on.
void __fastcall CameraUpdate(void* self,void*,float dt){
    const auto camera=reinterpret_cast<uintptr_t>(self);
    if(!cameraActive.load(std::memory_order_acquire)||camera!=applied.freeCamera||!Character(applied.target)){originalUpdate(self,dt);return;}
    const auto target=applied.target;
    const bool hidden=Concealed(target);
    const float yaw=Float(target+0x174),height=Byte(target+0x2B4)?0.45f:Byte(target+0x2AF)?1.05f:1.5f;
    const bool looked=Float(camera+0x224)!=0.f||Float(camera+0x228)!=0.f;
    orbit.Follow(Float(camera+0x244),Float(camera+0x248),looked,yaw,hidden,height,dt,Config::Get().spectateFreeLook);
    copy_sight::Owner owner;float eyeYaw=0,eyePitch=0;
    const bool eyes=watch.eyes.load(std::memory_order_relaxed)&&!hidden&&FullPlayerRemoteSightSample(target,owner)&&owner.ageMs<2000&&wt::Angles(owner.look,eyeYaw,eyePitch);
    if(eyes)wt::Follow(watch.eye,eyeYaw,eyePitch,dt);else watch.eye.started=false;
    float root[3]{};Copy(target+0x70,root,12);
    // The free distance behind the partner: a ray from its head (a hidden partner's from in front of its cupboard).
    float out[3];const float lead=hidden?0.95f:0.f;orbit.Offset(sp::Orbit::Far,out);
    alignas(16) float from[4]={root[0]+std::sin(yaw)*lead,root[1]+orbit.height,root[2]+std::cos(yaw)*lead,0};
    alignas(16) float to[4]={root[0]+out[0],root[1]+orbit.height+out[1],root[2]+out[2],0};
    const float span=std::sqrt((to[0]-from[0])*(to[0]-from[0])+(to[1]-from[1])*(to[1]-from[1])+(to[2]-from[2])*(to[2]-from[2]));
    float fraction=1;bool hit=false;const bool cast=span>0.05f&&CallRay(from,to,fraction,hit);
    orbit.Collide(hit,lead+fraction*span,dt);
    if(fixedView.on.load(std::memory_order_acquire)){orbit.yaw=fixedView.yaw;orbit.pitch=fixedView.pitch;orbit.distance=fixedView.distance;orbit.height=fixedView.height;}
    const uint32_t body=uint32_t(target);
    Put(camera+0x20C,body);Put(camera+0x148,body);
    Put(camera+0x23C,orbit.height);Put(camera+0x240,orbit.distance);Put(camera+0x244,orbit.yaw);Put(camera+0x248,orbit.pitch);
    Put(camera+0x218,0.f);Put(camera+0x21C,0.f);Put(camera+0x220,0.f);Put(camera+0x22C,0.f);
    Put(camera+0x230,52.f);Put(camera+0x48,52.f);
    // Its own eyes: the angles go through the engine, the place is the owner's camera, as it came with the sample.
    if(eyes){Put(camera+0x244,watch.eye.yaw);Put(camera+0x248,watch.eye.pitch);Put(camera+0x240,0.4f);}
    originalUpdate(self,dt);
    if(eyes){const float c=std::cos(watch.eye.pitch),ahead[3]={-std::sin(watch.eye.yaw)*c,std::sin(watch.eye.pitch),-std::cos(watch.eye.yaw)*c};
        for(unsigned i=0;i<3;++i)Put(camera+0x3C+4*i,root[i]+owner.eye[i]+ahead[i]*wt::kEyeAheadM);
        Put(camera+0x244,orbit.yaw);Put(camera+0x248,orbit.pitch);}      // back to where the player had turned it
    lastDistance=orbit.distance;std::memcpy(lastPivot,from,12);Copy(camera+0x3C,lastCamera,12);
    Lock l;++stats.cameraUpdates;stats.rays+=cast;stats.rayHits+=hit;stats.looks+=looked;
}

bool CameraOn(uintptr_t target){
    const auto manager=Word(Word(image+kWorld)+0x58),camera=manager?Word(manager+0x1F0):0;
    if(!camera||Word(camera)!=image+kFreeCameraVt||!Character(target))return false;
    if(applied.camera&&applied.manager==manager&&applied.freeCamera==camera&&applied.target==target&&Byte(manager+0x221)==1)return true;
    if(!applied.camera){
        if(Byte(manager+0x221))return false;                    // someone else's free camera
        if(!Copy(camera+0x100,applied.saved,sizeof(applied.saved)))return false;
        applied.manager=manager;applied.freeCamera=camera;
        orbit=sp::Orbit{};orbit.Start(Float(target+0x174),Concealed(target));
        Put(camera+0x244,orbit.yaw);Put(camera+0x248,orbit.pitch);
    }else if(applied.manager!=manager||applied.freeCamera!=camera){applied.camera=false;cameraActive=false;return false;}
    applied.target=target;
    const uint32_t body=uint32_t(target);
    Put<uint8_t>(camera+0x24C,0);Put<uint8_t>(camera+0x24D,0);Put<uint8_t>(camera+0x24F,0);
    Put<uint8_t>(camera+0x155,0);Put<uint8_t>(camera+0x156,1);   // its zone is the watched body's (+148 -> +1B0, 32300)
    Put(camera+0x148,body);Put(camera+0x20C,body);
    Put(camera+0x2C,0.f);Put(camera+0x30,0.f);Put(camera+0x34,0.f);Put(camera+0x38,1.f);
    Put(camera+0x48,52.f);Put(camera+0x4C,0.05f);Put(camera+0x50,1000.f);Put(camera+0x230,52.f);
    Put<uint8_t>(camera+0x14D,1);
    applied.camera=true;cameraActive.store(true,std::memory_order_release);
    Put<uint8_t>(manager+0x221,1);
    {Lock l;++stats.cameraOn;}
    AIMP_INFO("spectate: camera ON, watching body %08X (id %u)",unsigned(target),Word(target+0x50));
    return true;
}
void CameraOff(){
    if(!applied.camera)return;
    cameraActive.store(false,std::memory_order_release);
    const auto manager=Word(Word(image+kWorld)+0x58);
    if(manager==applied.manager&&Word(manager+0x1F0)==applied.freeCamera&&Word(applied.freeCamera)==image+kFreeCameraVt){
        Put<uint8_t>(manager+0x221,0);
        Write(applied.freeCamera+0x100,applied.saved,sizeof(applied.saved));
    }
    applied.camera=false;applied.target=0;
    {Lock l;++stats.cameraOff;}
    AIMP_INFO("spectate: camera OFF");
}
void Flags(uintptr_t body,uint8_t& owned,bool on){
    const uint32_t index[2]={kNoGrapples,kNoAttacks};
    for(unsigned i=0;i<2;++i){const uint8_t bit=uint8_t(1u<<i);
        if(on&&!(owned&bit)&&!Byte(body+0x423C+index[i])){if(CallFlag(body,index[i],true))owned|=bit;}
        else if(!on&&(owned&bit)){CallFlag(body,index[i],false);owned=uint8_t(owned&~bit);}}
}
void Hidden(uintptr_t body,bool& state,bool want,bool copy){
    if(!Character(body))return;
    // A grab still holds the body: its own end shows it again, so it hides after that (and again if something showed it).
    // The copy of a player whose grab never attached on this machine has only the paired byte: nothing plays on it.
    // The same for a cupboard drag-out, on either machine: its commands run on the body until it retires.
    if(want&&((copy?VictimAction(body):Paired(body))||PlayerHidingKillNativeOwnsVictim(body)||(state&&(copy||Byte(body+0x2D9)))))return;
    if(!want&&!state)return;
    const bool ok=CallHide(body,want,copy);state=want;
    {Lock l;if(!ok)++stats.faults;else if(copy)++(want?stats.copyHides:stats.copyShows);else ++(want?stats.hides:stats.shows);}
    AIMP_INFO("spectate: %s body %08X %s (%s)%s",copy?"the partner's copy":"own",unsigned(body),want?"hidden":"shown",
        copy?"291B00, it keeps its floor":want?"38B140 + 3C0070":"38B140 + 3C0220",ok?"":" FAULTED");
}
// Where the partner's body has room to lie down: its back first, then either side, then its face.
float FallSpin(uintptr_t body){float root[3];return Copy(body+0x70,root,12)?sp::RoomToFall(root,Float(body+0x174),CallRay):0;}
}  // namespace

void SpectateInstall(){
    if(attempted)return;attempted=true;image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto same=[](uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t got[24]{};
        return n<=sizeof(got)&&Copy(image+rva,got,n)&&code_signature::MatchesHere(got,bytes,n,image+rva);};
    // 36730 sub esp,BC; movss xmm1,[abs]. 3EBAB0 push ebp; mov ebp,esp; and esp,-16; mov ecx,[130791C].
    // 38B140 push ebx; mov ebx,[esp+8]; push esi; mov esi,ecx. 3C0070/3C0220 the SEH frame (mov eax,fs:[0]; push -1).
    // 385B10 push esi; push edi; mov edi,[esp+0C]; mov esi,ecx.
    const uint8_t update[]={0x81,0xEC,0xBC,0,0,0,0xF3,0x0F,0x10,0x0D},ray[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x8B,0x0D};
    const uint8_t hidden[]={0x64,0xA1,0,0,0,0,0x6A,0xFF},flag[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0xF1};
    const uint8_t visible[]={0x53,0x8B,0x5C,0x24,0x08,0x56,0x8B,0xF1};
    const uint8_t drawn[]={0x53,0x8A,0x5C,0x24,0x08,0x55,0x56,0x8B,0xE9,0x57,0x8D,0xB5,0xE0,0x03};
    const uint32_t world=Word(image+kRay+8);
    if(!same(kCameraUpdate,update,sizeof(update))||!same(kRay,ray,sizeof(ray))||world!=image+0x130791C||!same(kVisible,visible,sizeof(visible))||!same(kDrawn,drawn,sizeof(drawn))||
       !same(kEnterHidden,hidden,sizeof(hidden))||!same(kLeaveHidden,hidden,sizeof(hidden))||!same(kSetFlag,flag,sizeof(flag))||
       Word(image+kFreeCameraVt+4)!=image+kCameraUpdate){
        installReason="signature_mismatch";AIMP_WARN("spectate: native signature mismatch; [net] spectate and its camera are off");return;}
    ready=HookFunction(reinterpret_cast<void*>(image+kCameraUpdate),reinterpret_cast<void*>(&CameraUpdate),reinterpret_cast<void**>(&originalUpdate));
    installReason=ready?"installed":"hook_failed";
    // Both: movss xmm0,[esp+4]; movss xmm1,[abs].
    const uint8_t turn[]={0xF3,0x0F,0x10,0x44,0x24,0x04,0xF3,0x0F,0x10,0x0D};
    viewReady=ready&&same(kSetPitch,turn,sizeof(turn))&&same(kSetYaw,turn,sizeof(turn));
    if(!viewReady)AIMP_WARN("spectate: the view's setters are not the retail code; a player gets up with whatever its view came to");
    // 3A90B0: push -1; push <seh>; mov eax,fs:[0]; push eax; mov fs:[0],esp; sub esp,4A8 (ret 10).
    const uint8_t request[]={0x6A,0xFF,0x68},frame[]={0x81,0xEC,0xA8,0x04,0,0};
    if(ready&&!(same(kSaveRequest,request,sizeof(request))&&same(kSaveRequest+0x15,frame,sizeof(frame))&&
        HookFunction(reinterpret_cast<void*>(image+kSaveRequest),reinterpret_cast<void*>(&SaveRequest),reinterpret_cast<void**>(&originalSaveRequest))))
        AIMP_WARN("spectate: the save request is not the retail code; a friend's save will ask the host first");
    // 3A1460: push -1; push <seh>; mov eax,fs:[0]; push eax; mov fs:[0],esp; push ecx; push esi; push edi; mov esi,ecx; lea edi,[esi+1DC].
    const uint8_t over[]={0x64,0xA1,0,0,0,0,0x50,0x64,0x89,0x25,0,0,0,0,0x51,0x56,0x57,0x8B,0xF1,0x8D,0xBE,0xDC,0x01,0};
    if(ready&&!(same(kScriptedGameOver,request,sizeof(request))&&same(kScriptedGameOver+7,over,sizeof(over))&&
        HookFunction(reinterpret_cast<void*>(image+kScriptedGameOver),reinterpret_cast<void*>(&ScriptedGameOver),reinterpret_cast<void**>(&originalGameOver))))
        AIMP_WARN("spectate: the level's own game over is not the retail code; it stays the retail menu");
    if(ready)spectate_gate::lethal.store(&Lethal,std::memory_order_release);
    AIMP_INFO("spectate: installed=%d enabled=%d return=%us (FreeCamera update 36730, health gate 3B4AD0)",int(ready),int(Enabled()),ReturnShown()/1000);
}

void SpectateTick(uint64_t auth,const uint64_t* admitted,unsigned count,bool gameplay){
    if(!ready||!Enabled())return;
    const auto self=SteamTransport::Get().SelfSteamId();uint64_t to=0;
    for(unsigned i=0;i<count&&!to;++i)if(admitted&&admitted[i]&&admitted[i]!=self)to=admitted[i];
    sw::Notice n;uint64_t target=0;bool send=false;
    {Lock l;
        if(!auth||!self||!to||!gameplay){if(side!=Side::Off){side=Side::Off;haveHeard=false;}return;}
        if(side==Side::Off||authority!=auth||peer!=to){
            side=auth==self?Side::Host:Side::Client;authority=auth;peer=to;ledger=sp::Ledger{};own=sp::Own{};receiver={};heard={};haveHeard=false;sentAny=false;friendSerialKnown=false;stationSave={};friendTold=0;
            if(side==Side::Host&&Config::Get().arrivalProtected){ledger.Arrived(1,GetTickCount());arrivedUntil=ledger.lane[1].graceUntil;}}
        if(!stream){LARGE_INTEGER q{};QueryPerformanceCounter(&q);stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(q.QuadPart))|1;}
        const auto now=GetTickCount();
        n.host=side==Side::Host;n.phase=uint8_t(own.phase);n.done=own.done;n.stream=stream;n.ms=now;
        bool busy=own.phase!=sp::Phase::Up;
        if(n.host){
            for(unsigned i=0;i<2;++i){const auto& a=ledger.lane[i];n.serial[i]=a.serial;
                if(a.down)n.flags|=i?sw::ClientDown:sw::HostDown;
                if(a.paired&&a.down)n.flags|=i?sw::ClientPaired:sw::HostPaired;
                if(a.released&&a.down)n.flags|=i?sw::ClientReleased:sw::HostReleased;
                if(ledger.Shielded(i,now)||gameOver.active)n.flags|=i?sw::ClientShield:sw::HostShield;}
            if(own.phase==sp::Phase::Returning)ledger.Back(0,now);
            const auto client=heard.phase==uint8_t(sp::Phase::Returning);if(haveHeard&&client)ledger.Back(1,now);
            // Both down for the moment in which one of them gets up: the wire names one.
            if(const auto out=ledger.LeftOut(now,haveHeard&&client);out<2){n.flags&=uint8_t(~(out?sw::ClientDown|sw::ClientPaired|sw::ClientReleased:sw::HostDown|sw::HostPaired|sw::HostReleased));}
            busy|=n.flags!=0;
        }else{n.station=usedSerial;n.stationParent=usedParent;
            if(tellAt&&uint32_t(now-tellAt)<sp::kTellMs){n.gameOver=tellSerial;busy=true;}else tellAt=0;}
        const bool changed=!sentAny||n.flags!=lastNotice.flags||n.phase!=lastNotice.phase||n.done!=lastNotice.done||n.station!=lastNotice.station||n.gameOver!=lastNotice.gameOver||
            n.serial[0]!=lastNotice.serial[0]||n.serial[1]!=lastNotice.serial[1];
        if(changed)quietSends=0;
        if(changed||now-lastSent>=(busy||quietSends<4?500u:5000u)){if(!busy&&quietSends<4)++quietSends;
            n.sequence=++sequence;lastNotice=n;lastSent=now;sentAny=true;send=true;target=peer;}
    }
    if(!send)return;
    uint8_t bytes[sw::Bytes];const auto size=sw::Encode(n,bytes,sizeof(bytes));
    const bool ok=size&&SteamTransport::Get().Send(target,bytes,size,P2PSend::Reliable);
    Lock l;if(ok)++stats.sent;else ++stats.sendFailed;
}
bool SpectateReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||sw::Get(data,4)!=sw::Magic)return false;
    sw::Notice n;const bool decoded=sw::Decode(data,size,n);
    Lock l;
    if(!decoded||side==Side::Off||sender!=peer||n.host==(side==Side::Host)||!receiver.Admit(n)){++stats.rejected;return true;}
    if(side==Side::Client&&haveHeard&&heard.phase!=uint8_t(sp::Phase::Up)&&n.phase==uint8_t(sp::Phase::Up)){const auto back=GetTickCount();partnerBackAt=back?back:1;}
    heard=n;haveHeard=true;++stats.received;
    if(side==Side::Host&&ledger.Returned(1,n.done,GetTickCount())){++stats.returns[1];const auto back=GetTickCount();partnerBackAt=back?back:1;
        AIMP_INFO("spectate: the client's player is back (#%u)",n.done);}
    if(side==Side::Host&&n.gameOver&&n.gameOver!=friendTold){friendTold=n.gameOver;friendToldAt=GetTickCount()|1;++scripted.heard;}
    if(side==Side::Host&&Enabled()){
        // The first notice only says where the count stands: a use before this session's link is no new one.
        if(friendSerialKnown&&n.station&&n.station!=friendSerial){
            if(n.stationParent==kMedkit){ledger.Release(0,GetTickCount());stationReason="helped_up";AIMP_INFO("spectate: the friend helps this player up with a medkit");}
            else if(Stations()){StationUsed(1,"client");stationSave.Ask(n.stationParent,CharacterSpawnGeneration(),GetTickCount());}}
        friendSerial=n.station;friendSerialKnown=true;}
    return true;
}
bool SpectateLevelOver(const char* what){
    if(!Enabled())return false;
    {Lock l;if(gameOver.active)return true;if(side!=Side::Host||!gameOverAllowed)return false;}
    overWhy=OverWhy::Clock;ScriptedBegin(what,false);return SpectateGameOverActive();
}
void SpectateGameOverTick(bool allowed,bool alone,bool hosts,bool client){
    follows.store(client&&Enabled());
    if(hosts){
        uint32_t health=1,maximum=0;const auto now=GetTickCount();
        // Its session is over without a death as well, should the level's game over have come past ScriptedGameOver: the world stands still behind its menu.
        // The campaign's credits set the same state (ending_policy.h): nobody is dead then.
        const bool ends=Config::Get().endingTogether&&EndingCredits();
        const bool dead=!ends&&((NativePlayerHealthOwn(health,maximum)&&!health)||(Enabled()&&OwnLoadGameOver()&&!SpectateGameOverActive()));
        if(deadHost.Step(dead,OwnLoadHeld()||CheckpointRead().LoadInFlight(),now))
            AIMP_WARN("spectate: the host's player is dead; its last save is asked for in this running game (%u): %s",deadHost.asks,CheckpointLoadCurrent());
    }
    if(!ready)return;
    aloneBody.store(alone&&Enabled()?npc_position_native::NativePlayer(image,Read):0,std::memory_order_release);
    sp::GameOver::In in;bool active,ask;in.now=GetTickCount();in.generation=CharacterSpawnGeneration();
    bool stranded=false,told=false;
    {Lock l;gameOverAllowed=allowed&&Enabled()&&side==Side::Host;active=gameOver.active;
        stranded=gameOverAllowed&&!active&&ledger.Stranded(in.now);
        told=friendToldAt&&gameOverAllowed&&!active;if(told||(friendToldAt&&uint32_t(in.now-friendToldAt)>10000))friendToldAt=0;}
    if(stranded||told){overWhy=told?OverWhy::Innocent:OverWhy::Down;ScriptedBegin(told?"the friend killed an innocent":"both are down: the one who was getting up never came back",false);active=true;}
    if(!active)return;
    const auto body=gameOverBody.load(std::memory_order_acquire);
    const auto held=[](uintptr_t b){return Character(b)&&(Paired(b)||PlayerHidingKillNativeOwnsVictim(b));};
    in.paired=held(body)||held(spectate_gate::shielded[1].load(std::memory_order_relaxed));   // the grab that kills plays to its end on either
    // The own player's kill (249FA0 fades out; nothing behind it fades in again but a load). Only without a partner: with one the grab is shown on both, the
    // host ends it for both 6 s after the blow (spectate_gate.h GrabPlayMs), and a friend asked to drain before that never got out of it: its session ended
    // after a minute (both_down_grab).
    const bool dark=held(body)&&Word(image+kFadeState)==1;
    in.loading=OwnLoadHeld()||CheckpointRead().LoadInFlight();
    {Lock l;in.dark=dark&&gameOverAlone;ask=gameOver.Step(in);active=gameOver.active;}
    if(!active){gameOverBody.store(0,std::memory_order_release);Lock l;gameOverOlder=false;if(!std::strcmp(gameOver.reason,"loaded"))saveLoop.Loaded(in.now);AIMP_WARN("spectate: the game over is done: %s",gameOver.reason);return;}
    if(!ask)return;
    // The last save killed both twice in a row, soon after its load: the one before it (spectate_policy.h SaveLoop).
    bool loops;{Lock l;loops=saveLoop.Wants();}
    if(const int older=loops?OwnLoadOlderSlot(CheckpointRead().currentSlot):-1;older>=0){
        const char* answer=CheckpointLoadSlot(unsigned(older));const bool taken=!std::strcmp(answer,"native_load_requested");
        AIMP_WARN("spectate: game over: the last save kills both again and again; the one before it, CHSV%02d, is asked for: %s",older,answer);
        if(taken){Lock l;saveLoop.Took();gameOverOlder=true;gameOver.Answer(true,in.now);return;}}
    else if(loops)AIMP_WARN("spectate: game over: the last save kills both again and again, and no earlier one of this campaign is known; it is loaded once more");
    const char* answer=CheckpointLoadCurrent();const bool taken=!std::strcmp(answer,"native_load_requested");
    AIMP_INFO("spectate: game over: the last save is asked for: %s",answer);
    Lock l;gameOver.Answer(taken,in.now);
}
void SpectateArrivalOver(){Lock l;auto& lane=ledger.lane[1];if(arrivedUntil&&lane.graceUntil==arrivedUntil)lane.graceUntil=0;arrivedUntil=0;}
void SpectateHosting(bool host){hostsNow.store(host,std::memory_order_relaxed);}
bool SpectateGameOverActive(){Lock l;return gameOver.active;}
bool SpectateAnyDown(){Lock l;
    return own.phase!=sp::Phase::Up||gameOver.active||ledger.lane[0].down||ledger.lane[1].down||(haveHeard&&(heard.flags&(sw::HostDown|sw::ClientDown)));}
SpectateDowns SpectateWhoIsDown(){Lock l;SpectateDowns d;d.gameOver=gameOver.active;d.own=own.phase!=sp::Phase::Up;
    if(side==Side::Host){d.own|=ledger.lane[0].down;d.partner=ledger.lane[1].down;}
    else if(side==Side::Client&&haveHeard){d.own|=(heard.flags&sw::ClientDown)!=0;d.partner=(heard.flags&sw::HostDown)!=0;}
    return d;}
bool SpectateHelpUp(unsigned lane){Lock l;if(side!=Side::Host||gameOver.active||lane>1||!ledger.Release(lane,GetTickCount()))return false;
    AIMP_INFO("spectate: the %s's player is helped up by a key",lane?"client":"host");return true;}
void SpectateReset(){Lock l;side=Side::Off;authority=peer=0;haveHeard=false;heard={};receiver={};ledger=sp::Ledger{};sentAny=false;}

void SpectatePhase(uintptr_t base,void* manager,unsigned mode){
    if(!ready||base!=image||mode==1||mode==2)return;
    bool lever;{Lock l;lever=leverCamera;}
    // With the knob off (also after a config reload mid-watch) only what is still applied is taken back.
    if(!Enabled()&&!lever&&!gameOverBody.load(std::memory_order_acquire)&&!applied.camera&&!applied.localHidden&&!applied.copyHidden&&!spectate_gate::inputHeld.load(std::memory_order_relaxed))return;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+kCathode);EnterCriticalSection(section);
    if(Word(base+kManager)!=reinterpret_cast<uintptr_t>(manager)){LeaveCriticalSection(section);return;}
    const auto generation=CharacterSpawnGeneration();const auto now=GetTickCount();
    FullPlayerNativeContext c;const bool have=FullPlayerCopyContext(c,false)&&c.base==base;
    const uintptr_t local=npc_position_native::NativePlayer(base,Read),copy=have?c.body:0;
    if(applied.generation!=generation||applied.local!=local){
        // Another world or another body: nothing of the old one is written.
        aloneGrace.store(0,std::memory_order_relaxed);
        CameraOff();const auto target=applied.generation==generation&&applied.copy==copy?applied:Applied{};
        const bool keepCopy=target.copy&&target.copy==copy;const bool hid=target.copyHidden;const auto flags=target.copyFlags;
        applied=Applied{};applied.generation=generation;applied.local=local;
        if(keepCopy){applied.copy=copy;applied.copyHidden=hid;applied.copyFlags=flags;}
    }
    const bool over=local&&gameOverBody.load(std::memory_order_acquire)==local;   // nothing touches either player until the last save loads
    if(applied.copy!=copy){applied.copy=copy;applied.copyHidden=false;applied.copyFlags=0;applied.copyFellAt=0;CopyPoseFall(0,false,0,now);}

    const bool partner=copy&&Alive(copy);
    float point[3]{};bool havePoint=false;
    bool wantPoint=false;{Lock l;wantPoint=own.phase==sp::Phase::Watching||own.phase==sp::Phase::Returning;}
    if(Enabled()&&partner){JoinArrivalBesidePhase(base,copy,wantPoint);havePoint=wantPoint&&JoinArrivalBesidePoint(point);}

    StandInsideWatch(base,manager);
    {   // Host: the friend's body went without a word (its game crashed, its session ended): where it was, for the way back in.
        float at[3]{},mine[3]{};const bool here=local&&Copy(local+0x70,mine,12);
        if(partner&&Copy(copy+0x70,at,12)&&!Paired(copy)){lastCopy.valid=true;lastCopy.generation=generation;lastCopy.since=now;std::memcpy(lastCopy.at,at,12);}
        if(partner||!lastCopy.valid||lastCopy.generation!=generation||!here||now-lastCopy.since>1800000u){StandInsideLost(base,manager,nullptr,mine);if(lastCopy.generation!=generation)lastCopy.valid=false;}
        else StandInsideLost(base,manager,lastCopy.at,mine);
        // The friend is up again. Beside this player, or where it fell? Asked a second later: its copy has to have come along first.
        const uint32_t back=partnerBackAt.load();
        if(back&&now-back>=sp::kInsideAskMs&&now-back<0x80000000u){partnerBackAt=0;
            if(side!=Side::Off&&Config::Get().standUpInside&&partner&&here&&Copy(copy+0x70,at,12)&&(at[0]-mine[0])*(at[0]-mine[0])+(at[1]-mine[1])*(at[1]-mine[1])+(at[2]-mine[2])*(at[2]-mine[2])>36.f){
                Lock l;if(side==Side::Client||ledger.Longer(1,back+sp::kInsideGraceMs))partnerInsideSaid=now?now:1;
                AIMP_INFO("spectate: the partner stood up where it fell");}}
    }
    sp::Own::In in;in.now=now;in.returnMs=ReturnMs();in.partner=partner;in.point=havePoint;in.pairedNow=local&&(Paired(local)||PlayerHidingKillNativeOwnsVictim(local));
    {const auto fade=Word(base+kFadeState);in.dark=fade==1;in.fading=fade==3;}
    {const auto t=PlayerTeleportRead();using M=sp::Own::In::Move;
        in.move=t.generation!=generation?M::Idle:t.state==PlayerTeleportState::Verified?M::Done:t.state==PlayerTeleportState::Failed?M::Failed:M::Busy;}
    bool ends=false;{Lock l;const bool released=side==Side::Host?ledger.lane[0].released:side==Side::Client&&haveHeard&&(heard.flags&sw::ClientReleased)!=0;
        ends=own.phase==sp::Phase::Watching&&(released||(in.returnMs!=sp::kNever&&now-own.since+4000>=in.returnMs));}
    if(ends&&partner&&local){float fell[3]{},there[3]{};                       // its time is about to be up: is there a way from where it lies to the partner?
        if(Copy(local+0x70,fell,12)&&Copy(copy+0x70,there,12))switch(StandInsideAsk(base,manager,fell,there)){
            case StandInside::Looking:in.inside=sp::Own::In::Inside::Looking;break;case StandInside::Yes:in.inside=sp::Own::In::Inside::Yes;break;default:break;}}
    else StandInsideForget();
    bool hostDown[2]{};
    sp::Own::Out out;sp::Phase before,after;const char* why;uint32_t serial=0;bool partnerDown=false,partnerPaired=false,partnerAway=false,shieldLocal=false,shieldCopy=false,off=false;
    {Lock l;
        off=side==Side::Off||!Enabled();
        if(off){}
        else if(side==Side::Host){
            in.released=ledger.lane[0].released;in.down=ledger.lane[0].down;in.downSerial=ledger.lane[0].serial;in.downPaired=ledger.lane[0].paired;
            if(ledger.Overdue(1,in.returnMs,now)&&ledger.Returned(1,ledger.lane[1].serial,now)){++stats.overdue;
                AIMP_WARN("spectate: the client never reported its return; its player counts as up again");}
            hostDown[0]=ledger.lane[0].down;hostDown[1]=ledger.lane[1].down;
            partnerDown=ledger.lane[1].down;partnerPaired=ledger.lane[1].paired;shieldLocal=ledger.Shielded(0,now);shieldCopy=ledger.Shielded(1,now);
        }else if(side==Side::Client&&haveHeard){
            in.released=(heard.flags&sw::ClientReleased)!=0;in.down=(heard.flags&sw::ClientDown)!=0;in.downSerial=heard.serial[1];in.downPaired=(heard.flags&sw::ClientPaired)!=0;
            partnerDown=(heard.flags&sw::HostDown)!=0;partnerPaired=(heard.flags&sw::HostPaired)!=0;shieldLocal=(heard.flags&sw::ClientShield)!=0;shieldCopy=(heard.flags&sw::HostShield)!=0;
        }
        if(off)in.partner=false;       // the session ended: up where it is
        {   const auto killAt=ownScriptKillAt.load();const auto word=[](uintptr_t at){return Word(at);};
            in.scripted=(killAt&&uint32_t(now-killAt)<4000)||spectate_gate::OwnTaken(now);
            in.killHeld=local&&(in.fading||DeathReaction(local)||world_animation::PlaysScriptKill(local,word)!=0);
            if(const int lose=losePartner.load();lose&&(in.down||own.phase!=sp::Phase::Up||int32_t(loseUntil-now)>0)){in.partner=false;if(lose==2)in.scripted=in.killHeld=false;}
            else if(lose&&loseUntil){losePartner=0;loseUntil=0;}}
        before=own.phase;out=own.Step(in);after=own.phase;why=own.reason;serial=own.serial;
        if(out.finished){if(losePartner.load())loseUntil=(now+15000)|1;
            stats.lastReturn=why;if(!in.partner)++stats.partnerGone;stats.lastWatchMs=watchStarted?now-watchStarted:0;
            const bool inside=!std::strcmp(why,"returned_inside");if(inside){insideSaid=now?now:1;aloneGrace.store((now+sp::kInsideGraceMs)|1,std::memory_order_relaxed);}
            if(side==Side::Host&&ledger.Returned(0,serial,now,inside?sp::kInsideGraceMs:sp::kGraceMs))++stats.returns[0];
            else if(side==Side::Client)++stats.returns[1];}
        const auto phase=haveHeard?sp::Phase(heard.phase):sp::Phase::Up;
        partnerAway=partnerDown&&(phase==sp::Phase::Watching||phase==sp::Phase::Returning);
    }
    // Up without a partner, where it fell and with half its health: what downed it may still stand there (the Alien).
    if(out.finished&&!in.partner){aloneGrace.store((now+sp::kAloneGraceMs)|1,std::memory_order_relaxed);
        AIMP_INFO("spectate: the partner is gone; this player stands up where it fell, protected for %u s",sp::kAloneGraceMs/1000);}
    {   const bool alone=AloneGrace(now)&&!in.partner&&Character(local),held=alone&&VictimAction(local);
        const auto act=leftKill.Step(alone,held,now);
        if(held)aloneGrace.store((now+sp::kAloneGraceMs)|1,std::memory_order_relaxed);       // protected from the end of the grab on
        if(act!=sp::LeftKill::Do::None)NpcPairedNativeEndLeftKill(local,act==sp::LeftKill::Do::Force);
        if(leftKill.Clears(in.dark,now)){Put<uint32_t>(base+kFadeState,0);AIMP_INFO("spectate: the black fade of a kill nobody watches any more cleared");}}
    if(AloneGrace(now))shieldLocal=true;else aloneGrace.store(0,std::memory_order_relaxed);
    {   const bool comes=arrival.Comes(partner?copy:0,!off)&&hostsNow.load(std::memory_order_relaxed)&&Config::Get().arrivalProtected;
        if(comes&&!arriving.load(std::memory_order_relaxed)){++arrivals;AIMP_INFO("spectate: the friend is on its way in; its body is protected until it plays, and %u s more",sp::kArrivalMs/1000);}
        arriving.store(comes?copy:0,std::memory_order_release);shieldCopy=shieldCopy||comes;}
    if(before!=after||out.finished)AIMP_INFO("spectate: own player #%u %s -> %s (%s)",serial,sp::PhaseName(before),sp::PhaseName(after),why);
    if(after==sp::Phase::Watching&&before!=after)watchStarted=now;
    {   const bool unheld=after==sp::Phase::Watching&&now-watchStarted>=sp::kUnheldMs&&Character(local)&&!NpcPairedNativeHolds(local)&&!PlayerHidingKillNativeOwnsVictim(local);
        const auto act=unheldKill.Step(unheld,unheld&&VictimAction(local),now);
        if(act!=sp::LeftKill::Do::None)NpcPairedNativeEndLeftKill(local,act==sp::LeftKill::Do::Force);}
    {   static sp::LeftKill ownDying;const auto action=Character(local)?uintptr_t(Word(local+0x36C)):0;
        const auto act=ownDying.Step(after!=sp::Phase::Up&&!over,action&&Word(action)==base+0xEAC340,now);
        if(act!=sp::LeftKill::Do::None)NpcPairedNativeEndOwnDying(local,act==sp::LeftKill::Do::Force);}
    const bool down=after!=sp::Phase::Up;
    if(in.dark&&(after==sp::Phase::Watching||after==sp::Phase::Returning||out.finished)){
        Put<uint32_t>(base+kFadeState,0);AIMP_INFO("spectate: the kill's black fade cleared");}
    for(unsigned i=0;i<2;++i)if(!hostDown[i]&&!over)spectate_gate::downAt[i].store(0,std::memory_order_relaxed);
    for(unsigned i=0;i<2;++i){const bool watches=hostDown[i]&&(i?partnerAway:after==sp::Phase::Watching);auto& at=spectate_gate::watchAt[i];
        if(!watches)at.store(0,std::memory_order_relaxed);else if(!at.load(std::memory_order_relaxed))at.store(now|1,std::memory_order_relaxed);}
    spectate_gate::inputHeld.store(down||over?local:0,std::memory_order_relaxed);
    spectate_gate::downed.store(down&&!over?local:0,std::memory_order_relaxed);
    spectate_gate::viewAway.store(after==sp::Phase::Watching||after==sp::Phase::Returning,std::memory_order_relaxed);
    spectate_gate::copyAway.store(partnerAway&&!over,std::memory_order_relaxed);
    spectate_gate::shielded[0].store(down||shieldLocal||over?local:0,std::memory_order_relaxed);
    spectate_gate::shielded[1].store(partnerDown||shieldCopy||over?copy:0,std::memory_order_relaxed);
    if(Character(local)){
        Flags(local,applied.localFlags,over||after==sp::Phase::Watching||after==sp::Phase::Returning);
        Hidden(local,applied.localHidden,after==sp::Phase::Watching,false);
    }
    // A kill of the level's own script (vent trap, hatch, egg) plays on the host, on the friend's copy too. It leaves its CMD_Die in the body's hands, which waits for
    // a death that does not come; and its black fade is the screen's, whoever dies. The own body's: own_interaction.h Down.
    {   const auto word=[](uintptr_t at){return Word(at);};
        const auto held=Character(copy)?world_animation::PlaysScriptKill(copy,word):0;
        const auto killAt=copyScriptKillAt.load();
        if(copyLetGo.See(partnerDown,0,uint32_t(held),VictimAction(copy),now)==own_interaction::Down::Do::Retire&&Word(copy+0x3570)==held){
            const bool ok=Put<uint32_t>(held+0x2C,world_animation::kRequestEnded);
            AIMP_INFO("spectate: the script's command %08X still held the partner's copy; ended%s",Word(held+0x34),ok?"":" FAULTED");}
        const auto fade=Word(base+kFadeState);
        if(killAt&&uint32_t(now-killAt)>=4000)copyScriptKillAt=0;
        else if(killAt&&!down&&!over&&(fade==1||fade==3)){Put<uint32_t>(base+kFadeState,0);
            AIMP_INFO("spectate: the black fade of the partner's kill taken off this screen");}}
    // The host's word on the blow that downed the partner (B19) can find its copy just out of the drag-out here: then the copy reacts as if it died, takes no
    // input and stood at the old place for seconds after its owner was up again (18 s). Ended at once.
    {   const auto act=dyingCopy.Step(partnerDown&&Alive(copy)&&!dyingCopyOff.load(std::memory_order_relaxed),DeathReaction(copy),now);
        if(act!=sp::LeftKill::Do::None)NpcPairedNativeEndDeathReaction(copy,act==sp::LeftKill::Do::Force);
        if(dyingCopyAsked.load(std::memory_order_relaxed)&&partnerDown&&Alive(copy)&&Word(copy+0x36C)&&Word(Word(copy+0x36C))!=image+0xEADB58&&!VictimAction(copy)){
            dyingCopyAsked=false;NpcPairedNativeStartDeathReaction(copy);}}
    if(Character(copy)){
        Flags(copy,applied.copyFlags,partnerAway);
        // An ordinary blow: the body falls and lies there a moment. A grab or a cupboard kill has its own animation.
        // Pulled up into a vent there is nothing left to fall: it lay in the air under the ceiling.
        const bool taken=partnerDown&&spectate_gate::CopyTaken(now);
        const bool falls=partnerDown&&!taken&&!partnerPaired&&!applied.copyHidden&&!VictimAction(copy)&&!Concealed(copy);
        if(falls&&!applied.copyFellAt){applied.copyFellAt=now?now:1;CopyPoseFall(copy,true,FallSpin(copy),now);
            AIMP_INFO("spectate: the partner's copy %08X falls",unsigned(copy));}
        const bool lies=applied.copyFellAt&&partnerDown&&now-applied.copyFellAt<copy_pose::kLieMs;
        const bool stays=Config::Get().reviveMedkit&&partnerDown;       // somebody has to find it
        if(stays&&partnerAway&&!applied.copyFellAt&&!VictimAction(copy)&&!Paired(copy)&&!Concealed(copy)){applied.copyFellAt=now?now:1;CopyPoseFall(copy,true,FallSpin(copy),now);}
        const bool tooNear=watch.close.Step(after==sp::Phase::Watching&&cameraActive.load()&&Config::Get().spectateFreeLook&&!Concealed(copy),lastDistance);
        const bool throughEyes=(watch.eyesShown&&after==sp::Phase::Watching)||tooNear;
        const bool wasHidden=applied.copyHidden;Hidden(copy,applied.copyHidden,(partnerAway&&!lies&&!stays)||throughEyes||(taken&&!(stays&&partnerAway)),true);
        if((applied.copyHidden||wasHidden)&&NoFloor(copy)&&!VictimAction(copy)&&!Concealed(copy)&&!PlayerHidingKillNativeOwnsVictim(copy)){
            const bool ok=CallFloor(copy);if(applied.copyHidden)CallHide(copy,true,true);
            AIMP_INFO("spectate: the partner's copy %08X had no floor after its grab; given back (3C0220)%s",unsigned(copy),ok?"":" FAULTED");}
        if(!partnerDown&&applied.copyFellAt){applied.copyFellAt=0;CopyPoseFall(copy,false,0,now);}
    }
    if(out.teleport){
        const auto id=Word(local+0x50);PlayerTeleportInstall();
        const bool queued=PlayerTeleportQueuePoint(local,id,point,generation,1500);
        const auto t=PlayerTeleportRead();
        AIMP_INFO("spectate: placing own player at %.2f %.2f %.2f beside the partner: %s",point[0],point[1],point[2],queued?"queued":t.reason);
        Lock l;++stats.teleports;if(!queued)++stats.teleportFailures;
    }
    {   // what this player's hands do: the view while it is down, the medkit while its partner is
        bool help=false,view=false;const bool watching=after==sp::Phase::Watching,mine=!down&&partnerDown&&partnerAway;
        if(watching||lever||mine)Keys(now,help,view);
        const bool pressed=watch.key.Down(view);
        if(pressed&&(watching||lever)&&Config::Get().spectateFreeLook){watch.eyes=!watch.eyes.load();++watch.toggles;AIMP_INFO("spectate: view %s",watch.eyes.load()?"through the partner's eyes":"free round the partner");}
        if(!watching&&!lever)watch.eyes=false;
        copy_sight::Owner o;watch.eyesShown=watch.eyes.load()&&copy&&!Concealed(copy)&&FullPlayerRemoteSightSample(copy,o)&&o.ageMs<2000;
        if((watching||lever)&&copy){
            if(watch.scanned!=generation||(!watch.count&&now-watch.scanAt>20000)){watch.scanned=generation;watch.scanAt=now;watch.count=FullPlayerTraversalStations(manager,watch.stations,16);
                AIMP_INFO("spectate: %u save stations in this level",watch.count);}
            float at[3]{};const float m=Copy(copy+0x70,at,12)?wt::Nearest(watch.stations,watch.count,at):-1.f;Lock l;watch.stationM=m;}
        const bool offered=Config::Get().reviveMedkit&&Enabled()&&mine&&Character(copy)&&Character(local);
        int kits=0;float metres=99;
        if(offered){Medkits(kits);float a[3]{},b[3]{};if(Copy(local+0x70,a,12)&&Copy(copy+0x70,b,12))metres=std::sqrt((a[0]-b[0])*(a[0]-b[0])+(a[1]-b[1])*(a[1]-b[1])+(a[2]-b[2])*(a[2]-b[2]));}
        const bool spend=watch.revive.Step(offered,offered&&!Paired(local),metres,help,kits,now);const bool paid=spend&&SpendMedkit();
        Lock l;watch.offered=offered;watch.medkits=kits;watch.leftMs=watch.revive.LeftMs(now);if(offered)watch.reason=paid?"helped":spend?"no_medkit_taken":watch.revive.since?"holding":"offered";
        if(paid&&side!=Side::Off){++watch.done;AIMP_INFO("spectate: a medkit spent, the partner is helped up");
            if(side==Side::Host)ledger.Release(1,now);else{if(!++usedSerial)++usedSerial;usedParent=kMedkit;}}
    }
    uint32_t use=0;{Lock l;use=leverStation;leverStation=0;}
    if(use){silentSaveUntil=(now+10000)|1;const char* refusal=BeatRelayCallPin(manager,kStationLeaf,use,kTriggerPin);
        AIMP_INFO("spectate: twin lever: station %08X used: %s",use,refusal?refusal:"asked");}
    uint32_t saveAt=0;
    {Lock l;if(side==Side::Host&&!off&&stationSave.Due(!ledger.Shielded(0,now)&&!down&&partner&&!(Word(local+0x294)>>24),generation,now))saveAt=stationSave.parent;}
    if(saveAt){silentSaveUntil=(now+10000)|1;const char* refusal=BeatRelayCallPin(manager,kStationLeaf,saveAt,kTriggerPin);
        if(refusal)silentSaveUntil=0;
        AIMP_INFO("spectate: saving at the friend's station %08X: %s",saveAt,refusal?refusal:"asked");
        Lock l;stationReason=refusal?refusal:"save_asked";if(!refusal)++stationSaves;}
    // Last, in the frame in which its own picture comes back: nothing turns it any more before it is shown.
    KeepView(local,!over&&(after==sp::Phase::Watching||after==sp::Phase::Returning),!over&&out.finished);
    const bool camera=lever||after==sp::Phase::Watching||after==sp::Phase::Returning;
    if(camera&&partner)CameraOn(copy);else CameraOff();
    LeaveCriticalSection(section);
}

void SpectateStationOutput(uintptr_t entity,uint32_t key){
    if(key==kAllyKilled&&entity&&Word(entity+0xC)==kAllyMonitor){ownAllyKillAt=GetTickCount()|1;AIMP_INFO("spectate: the level's script says that this player killed an innocent");}
    if(key!=kFinishedSaving||!ready||!entity||Word(entity+0xC)!=kStationLeaf||!Stations())return;
    entity_path::Path path;uint32_t pair[2]{};
    if(!entity_path::Capture(entity,Read,path)||!trigger_policy::PathPair(path.ids.data(),path.count,pair)||!pair[1])return;
    Lock l;if(side==Side::Off)return;
    if(stationSaves&&side==Side::Host&&stationSave.parent==pair[1]&&uint32_t(GetTickCount()-stationSave.at)<sp::kStationSaveWaitMs+15000){
        stationReason="friend_save_done";stationSave.parent=0;return;}   // the host's own copy of the friend's use
    if(!++usedSerial)++usedSerial;usedParent=pair[1];
    if(side==Side::Host)StationUsed(0,"host");
    else{++stationUses;stationReason="told_the_host";AIMP_INFO("spectate: own player used save station %08X; the host is told",pair[1]);}
}
const char* SpectateTwinCommand(const std::string& command){
    if(!ready)return "spectate_unavailable";
    if(command.rfind("twin-spectate:station:",0)==0){const auto parent=std::strtoul(command.c_str()+22,nullptr,16);
        Lock l;if(side==Side::Off||!parent)return "spectate_off";leverStation=uint32_t(parent);return "spectate_station_queued";}
    if(command.rfind("twin-spectate:view:",0)==0){float v[4];         // world yaw and pitch in degrees (down is negative), distance, height of the point it looks at
        if(sscanf_s(command.c_str()+19,"%f,%f,%f,%f",v,v+1,v+2,v+3)!=4||!(v[2]>0.2f&&v[2]<10))return "spectate_view_bad";
        fixedView.yaw=sp::Wrap(v[0]*0.01745329f);fixedView.pitch=v[1]*0.01745329f;fixedView.distance=v[2];fixedView.height=v[3];fixedView.on=true;Lock l;leverCamera=true;return "spectate_view_set";}
    if(command=="twin-spectate:dying"){dyingCopyAsked=true;return "spectate_dying_copy_armed";}
    if(command=="twin-spectate:dying-stays"){dyingCopyOff=true;return "spectate_dying_copy_left_alone";}      // the control of spectate_locker_host_dying
    if(command=="twin-spectate:lose-partner"||command=="twin-spectate:lose-partner-old"){losePartner=command.back()=='d'?2:1;return "spectate_partner_will_go";}
    if(command=="twin-spectate:eyes"){watch.leverKey=true;return "spectate_view_key";}
    if(command=="twin-spectate:help:1"||command=="twin-spectate:help:0"){watch.leverHelp=command.back()=='1';return "spectate_help_key";}
    if(command!="twin-spectate:1"&&command!="twin-spectate:0")return "unknown_twin_command";
    if(command.back()=='0')fixedView.on=false;
    const bool on=command.back()=='1';Lock l;leverCamera=on;return on?"spectate_camera_on":"spectate_camera_off";
}
void SpectateHud(hud_notice::Input& out){
    if(!Enabled())return;
    const auto now=GetTickCount();Lock l;out.gameOver=gameOver.active;out.alone=gameOverAlone;out.innocent=gameOver.active&&gameOver.scripted&&overWhy==OverWhy::Innocent;out.timeOut=gameOver.active&&gameOver.scripted&&overWhy==OverWhy::Clock;out.olderSave=gameOver.active&&gameOverOlder;if(side==Side::Off)return;
    out.partnerDown=side==Side::Host?ledger.lane[1].down:haveHeard&&(heard.flags&sw::HostDown)!=0;
    // Not while the blow itself still plays: the text comes with the view of the partner.
    out.returning=own.phase==sp::Phase::Returning;out.down=out.returning||own.phase==sp::Phase::Watching;
    if(own.phase==sp::Phase::Watching){const uint32_t spent=now-own.since,all=ReturnMs();out.noTimer=all==sp::kNever;
        if(out.noTimer)out.waitsForSpot=!std::strcmp(own.reason,"waiting_for_a_point_beside_the_partner");
        else{out.returnInMs=spent<all?all-spent:0;out.waitsForSpot=spent>=all+1500;}}
    out.helpKey=Config::Get().playerKeys;
    out.station=Stations();
    out.stoodInside=insideSaid.load()&&now-insideSaid.load()<8000;out.partnerInside=partnerInsideSaid.load()&&now-partnerInsideSaid.load()<8000;
    if(out.down&&!out.returning&&Config::Get().spectateFreeLook){out.view=watch.eyes.load()?2:1;out.stationM=watch.stationM;}
    out.canRevive=watch.offered;out.medkits=watch.medkits;out.reviveLeftMs=watch.offered?watch.leftMs:0;
}
std::string SpectateJson(){
    char out[2900];Lock l;const auto now=GetTickCount();
    const auto lane=[&](unsigned i,char* b,size_t n){const auto& a=ledger.lane[i];
        _snprintf_s(b,n,_TRUNCATE,"{\"down\":%s,\"shielded\":%s,\"paired\":%s,\"serial\":%u,\"forMs\":%u}",a.down?"true":"false",
            ledger.Shielded(i,now)?"true":"false",a.paired?"true":"false",a.serial,a.down?now-a.downAt:0u);};
    char h[160],k[160];lane(0,h,sizeof(h));lane(1,k,sizeof(k));
    _snprintf_s(out,sizeof(out),_TRUNCATE,
        "{\"enabled\":%s,\"install\":\"%s\",\"returnMs\":%u,\"side\":\"%s\",\"own\":{\"phase\":\"%s\",\"serial\":%u,\"done\":%u,\"forMs\":%u,\"reason\":\"%s\"},"
        "\"host\":%s,\"client\":%s,\"heard\":{\"valid\":%s,\"phase\":\"%s\",\"flags\":%u,\"done\":%u},"
        "\"counters\":{\"hostDowns\":%u,\"clientDowns\":%u,\"hostReturns\":%u,\"clientReturns\":%u,\"absorbed\":%u,\"refusedBothDown\":%u,\"refusedHiding\":%u,"
        "\"lastRefusal\":\"%s\",\"lastReturn\":\"%s\",\"lastWatchMs\":%u,\"overdue\":%u,\"partnerGone\":%u,\"teleports\":%u,\"teleportFailures\":%u,"
        "\"hides\":%u,\"shows\":%u,\"copyHides\":%u,\"copyShows\":%u,\"faults\":%u,\"sent\":%u,\"sendFailed\":%u,\"received\":%u,\"rejected\":%u},"
        "\"camera\":{\"active\":%s,\"lever\":%s,\"on\":%u,\"off\":%u,\"updates\":%u,\"rays\":%u,\"rayHits\":%u,\"looks\":%u,\"target\":\"%08X\","
        "\"distance\":%.2f,\"pivot\":[%.2f,%.2f,%.2f],\"position\":[%.2f,%.2f,%.2f]},"
        "\"station\":{\"on\":%s,\"uses\":%u,\"releases\":%u,\"saves\":%u,\"own\":%u,\"reason\":\"%s\"},"
        "\"scripted\":{\"begun\":%u,\"alone\":%u,\"dropped\":%u,\"told\":%u,\"heard\":%u,\"native\":%u},"
        "\"arrival\":{\"on\":%s,\"now\":%s,\"count\":%u},\"alone\":{\"ready\":%s,\"graceMs\":%u,\"leftKills\":%u,\"unheldKills\":%u,\"dyingCopies\":%u,\"fade\":%u,\"deadAsks\":%u},\"gameOver\":{\"allowed\":%s,\"active\":%s,\"count\":%u,\"ends\":%u,\"reason\":\"%s\",\"quick\":%u,\"olderSaves\":%u},"
        "\"ownInvisible\":%u,\"copyInvisible\":%u}",
        Enabled()?"true":"false",installReason,ReturnShown(),side==Side::Host?"host":side==Side::Client?"client":"off",sp::PhaseName(own.phase),own.serial,own.done,
        own.phase==sp::Phase::Up?0u:now-own.since,own.reason,h,k,haveHeard?"true":"false",sp::PhaseName(sp::Phase(heard.phase)),unsigned(heard.flags),heard.done,
        stats.downs[0],stats.downs[1],stats.returns[0],stats.returns[1],stats.absorbed,stats.refusedBothDown,stats.refusedHiding,stats.lastRefusal,stats.lastReturn,
        stats.lastWatchMs,stats.overdue,stats.partnerGone,stats.teleports,stats.teleportFailures,stats.hides,stats.shows,stats.copyHides,stats.copyShows,stats.faults,
        stats.sent,stats.sendFailed,stats.received,stats.rejected,cameraActive.load()?"true":"false",leverCamera?"true":"false",stats.cameraOn,stats.cameraOff,
        stats.cameraUpdates,stats.rays,stats.rayHits,stats.looks,unsigned(applied.target),lastDistance,lastPivot[0],lastPivot[1],lastPivot[2],
        lastCamera[0],lastCamera[1],lastCamera[2],Stations()?"true":"false",stationUses,stationReleases,stationSaves,usedSerial,stationReason,
        scripted.begun,scripted.alone,scripted.dropped,scripted.told,scripted.heard,scripted.native,
        Config::Get().arrivalProtected?"true":"false",arriving.load()?"true":"false",arrivals,
        aloneBody.load()?"true":"false",AloneGrace(now)?aloneGrace.load()-now:0u,leftKill.count,unheldKill.count,dyingCopy.count,Word(image+kFadeState),deadHost.asks,gameOverAllowed?"true":"false",gameOver.active?"true":"false",gameOver.count,gameOver.ends,gameOver.reason,saveLoop.quick,saveLoop.times,Byte(applied.local+0x2D9),unsigned(applied.copyHidden));
    const auto follow=OwnFollow(applied.local);
    char view[160];_snprintf_s(view,sizeof(view),_TRUNCATE,",\"ownView\":{\"ready\":%s,\"found\":%s,\"kept\":%u,\"missing\":%u,\"yaw\":%.2f,\"pitch\":%.2f}",viewReady?"true":"false",follow?"true":"false",
        viewKept,viewMissing,follow?Float(follow+0x1FC)*180.f:0.f,follow?Float(follow+0x200)*90.f:0.f);
    char more[320];_snprintf_s(more,sizeof(more),_TRUNCATE,",\"watch\":{\"view\":\"%s\",\"shown\":%u,\"near\":%u,\"toggles\":%u,\"stations\":%u,\"stationM\":%.1f,\"offered\":%u,\"medkits\":%d,\"leftMs\":%u,\"helped\":%u,\"reason\":\"%s\"}}",
        watch.eyes.load()?"eyes":"free",unsigned(watch.eyesShown),unsigned(watch.close.hides),watch.toggles,watch.count,watch.stationM,unsigned(watch.offered),watch.medkits,watch.leftMs,watch.done,watch.reason);
    std::string all=out;if(!all.empty()&&all.back()=='}')all.pop_back();
    return all+",\"inside\":"+StandInsideJson()+view+more;
}
}