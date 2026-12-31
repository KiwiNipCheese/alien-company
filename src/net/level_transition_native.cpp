#include "net/level_transition_native.h"
#include "game/active_level.h"
#include "game/checkpoint_identity.h"
#include "game/level_registry.h"
#include "game/full_player_torch.h"
#include "game/full_player_traversal.h"
#include "game/player_swap.h"
#include "game/pause_native.h"
#include "game/fresh_checkpoint.h"
#include <windows.h>
#include "game/own_load.h"
#include "game/session_guards.h"
#include "game/level_state_native.h"
#include "core/config.h"
#include "core/twin.h"
#include <cstdio>
#include <cstring>

namespace aimp::level_transition_native {
const char* Target(const char* nativeName,const level_manifest::Manifest*& target,load_wire::Identity& next){
    target=nullptr;next={};
    const auto* m=level_registry::FindByNativeName(nativeName);
    if(!m)return "level_transition_destination_not_registered";
    if(!m->session)return "level_transition_destination_not_a_session_level";
    if(m==&active_level::Manifest())return "level_transition_destination_is_the_current_level";
    const char* identity=CheckpointTransitionIdentityRead(*m,next);
    if(std::strcmp(identity,"verified")){next={};return identity;}
    target=m;return "verified";
}
bool Activate(const level_manifest::Manifest& target){
    return active_level::Activate(target)&&&active_level::Manifest()==&target;
}
const char* Current(char (&nativeName)[64],const level_manifest::Manifest*& target,load_wire::Identity& next){
    target=nullptr;next={};const auto& m=active_level::Manifest();nativeName[0]=0;
    if(!m.session)return "level_transition_destination_not_a_session_level";
    const int n=std::snprintf(nativeName,sizeof(nativeName),"Production\\%s",m.directory);
    if(n<=0||n>=int(sizeof(nativeName)))return "level_transition_name_invalid";
    const char* identity=CheckpointTransitionIdentityRead(m,next);
    if(std::strcmp(identity,"verified")){next={};return identity;}
    target=&m;return "verified";
}
const level_manifest::Manifest* WorldLevel(){char name[72];return SessionGuardsWorldName(name)?level_registry::FindByNativeName(name):nullptr;}
bool FollowWorld(char (&nativeName)[64],const level_manifest::Manifest*& target,load_wire::Identity& next){
    const auto* world=WorldLevel();if(!world||!world->session)return false;
    load_wire::Identity identity;if(std::strcmp(CheckpointTransitionIdentityRead(*world,identity),"verified"))return false;
    return Activate(*world)&&!std::strcmp(Current(nativeName,target,next),"verified");
}
bool OwnLoadWaits(uint32_t& heldMs){return OwnLoadHeld(&heldMs);}
bool OwnLoadTitle(){return ::aimp::OwnLoadTitle();}
bool OwnLoadTitleStays(const char* why){return OwnLoadTitleGiveUp(why);}
bool OwnLoadGo(const char* why){return OwnLoadRun(why);}
uint32_t WorldHalt(){return PauseNativeApplied(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));}
const char* LoadedLevel(){return FreshCheckpointWorldLevelActivate();}
opening::World OpeningWorld(uint32_t generation,uint32_t now){
    constexpr uint32_t kYoungMs=3000;   // a New Game writes its first save within its first second
    static uint32_t seen=0,since=0;if(generation!=seen){seen=generation;since=now;}
    opening::World w;w.young=now-since<kYoungMs;uint32_t token[2]{};
    if(FreshCheckpointWorldToken(token)){w.leaf=token[0];w.parent=token[1];}
    return w;
}
bool WorldLoaded(){return PlayerSwapWorldLoaded();}
bool SwapReady(){return FullPlayerTorchRetired()&&FullPlayerTraversalRetired();}
void SwapRun(){PlayerSwapRelease("the partner's copy is retired");}
bool SwapSettled(){return PlayerSwapSettled();}
bool ScreenFades(){return PlayerSwapFade()!=0;}
void WatchFade(){PlayerSwapWatchFade();}
bool StateShadow(){const auto& mode=Config::Get().levelState;return (mode=="shadow"||(mode=="auto"&&twin::Active()))&&level_state::NativeAvailable();}
bool StateNative(){return level_state::NativeAvailable();}
void StateCapture(){level_state::ArmCapture();}
bool StateTake(level_state::Frozen& out){return level_state::TakeCaptured(out);}
void StateApply(level_state::Frozen&& state){level_state::ArmApply(std::move(state));}
void StateForget(){level_state::Disarm();}
const char* StateResult(){return level_state::NativeState();}
bool StateRead(level_state::Raw& out){return level_state::ReadRaw(out);}
std::string PictureJson(){return level_state::PictureJson();}
const char* Switch(const char* nativeName){return SessionGuardsSwitchLevel(nativeName);}
const char* SwitchState(){return SessionGuardsRead().switchState;}
}
