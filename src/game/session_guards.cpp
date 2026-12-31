#include "game/session_guards.h"
#include "game/level_state_native.h"
#include "game/beat_relay.h"
#include "game/beat_policy.h"
#include "game/checkpoint_save_policy.h"
#include "game/player_swap.h"
#include "game/character_spawn.h"
#include "game/own_load.h"
#include "game/friend_saves.h"
#include "game/loading_screen.h"
#include "game/entity_path.h"
#include "game/trigger_policy.h"
#include "core/hooks.h"
#include "core/config.h"
#include "core/log.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {

using RequestFn=void(__thiscall*)(void*,uint32_t);
using IsDlcFn=uint32_t(__thiscall*)(void*);
RequestFn originalRequest=nullptr;
IsDlcFn originalIsDlc=nullptr;
uintptr_t base=0;
bool tried=false;
std::atomic<bool> connected{false},clientNoSave{false},isHost{false},levelExitInstalled{false},saveInstalled{false};
std::atomic<uint8_t> policy{uint8_t(level_exit::Policy::EndSession)};
std::atomic<uint8_t> transition{uint8_t(level_exit::Transition::End)};
std::atomic<bool> leverPending{false};
thread_local bool leverActive=false; // the twin lever's own request (game thread)
// A carried transition's own native switch (SessionGuardsSwitchLevel): passes the hook.
std::atomic<bool> switchPending{false};
thread_local bool switchActive=false;
char switchName[72]{}; // under lock
std::atomic<bool> leverFriend{false};  // the exit being taken is the friend's (until its request is held)
struct { uint32_t exit=0,postAt=0; bool post=false,waiting=false,own=false,begun=false; } friendExit;   // under lock; own: this host's own script is on its way
std::atomic<bool> heldByName{false};       // the exit held last asked for its level by name: no script wrote the arrival number
std::atomic<uint32_t> exitMadeIn{0};      // the spawn generation both kinds of queued exits were made in (level_exit::StillMeant)
constexpr uint32_t FriendExitMs=3000;
char leverName[72]{};  // the twin lever's destination; written before leverPending, read after it
SRWLOCK lock=SRWLOCK_INIT;
SessionGuardsSnapshot stats; // counters and last level, under lock

bool Copy(uintptr_t at,void* out,size_t n){
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Store(uintptr_t at,uint32_t value){
    __try{*reinterpret_cast<uint32_t*>(at)=value;return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// The SwitchLevel archetype (Archetypes\Script\Mission\SwitchLevel): SwitchLevel_1 is the CATHODE SwitchLevel whose trigger
// 199320 asks for the level; LogicOnce_1's on_success triggers SetInteger_1, which writes the instance's SpawnPositionNumber to Global and starts the thinker that
// triggers SwitchLevel_1 once Global has it. The entity that runs (game thread) names the exit a friend took.
constexpr uint32_t kSwitchLevelLeaf=0x92D9160Au,kArrivalOnceLeaf=0x7C6FDE67u,kOnSuccess=0xDE4F553Fu;
constexpr uintptr_t kSwitchTriggerRva=0x199320;   // tools/lowlevel/hook_audit.py lists it
thread_local uintptr_t switchingEntity=0;
using SwitchTriggerFn=uint32_t(__thiscall*)(void*,uint32_t,uint32_t);
SwitchTriggerFn originalSwitchTrigger=nullptr;
uint32_t __fastcall SwitchTrigger(void* self,void*,uint32_t a,uint32_t b){
    const auto previous=switchingEntity;switchingEntity=reinterpret_cast<uintptr_t>(self);
    const auto result=originalSwitchTrigger(self,a,b);switchingEntity=previous;return result;
}
bool ReadWord(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uint32_t RunningExit(){
    // `this` is the entity or its interface at +14.
    for(const uintptr_t entity:{switchingEntity,switchingEntity>0x14?switchingEntity-0x14:0}){
        uint32_t leaf=0;if(!entity||!Copy(entity+0xC,&leaf,4)||leaf!=kSwitchLevelLeaf)continue;
        entity_path::Path path;uint32_t pair[2]{};
        if(entity_path::Capture(entity,ReadWord,path)&&trigger_policy::PathPair(path.ids.data(),path.count,pair)&&pair[0]==kSwitchLevelLeaf)return pair[1];
    }
    return 0;
}
// Level name of a level-manager entry: [[1BE1C4C]] + 0x46*[entry+4] (A2E810).
void EntryName(uint32_t entry,char (&out)[72]){
    out[0]=0;uint32_t index=0,table=0,names=0;
    if(!entry||!Copy(entry+4,&index,4)||index>4096||!Copy(base+0x17E1C4C,&table,4)||!table||!Copy(table,&names,4)||!names)return;
    char raw[0x46]{};if(!Copy(names+0x46*index,raw,sizeof(raw)))return;
    size_t n=0;while(n<sizeof(raw)&&n+1<sizeof(out)&&raw[n]>=0x20&&raw[n]<0x7F){out[n]=raw[n];++n;}out[n]=0;
}

// The end of the campaign asks for the title as SwitchLevel does for a level: 37B320 queued it, then this request. Held, the push is undone; both again when it goes.
void CreditsGo(void* mgr){
    const auto at=reinterpret_cast<uintptr_t>(mgr);uint32_t entry=0;if(!Copy(at+0x40,&entry,4)||!entry)return;   // BC2AB0: the title's own entry
    reinterpret_cast<void(__thiscall*)(void*,uint32_t)>(base+0x37B320)(mgr,entry);originalRequest(mgr,0);
}
bool HoldCredits(void* mgr){
    const auto at=reinterpret_cast<uintptr_t>(mgr);uint32_t write=0,title=0,queued=0;
    if(!Copy(at+level_exit::kQueueWriteOffset,&write,4)||write>=16||!Copy(at+0x40,&title,4)||!title||!Copy(at+level_exit::RolledBackWrite(write)*4,&queued,4)||queued!=title)return false;
    return OwnLoadHoldCredits(mgr,&CreditsGo)&&Store(at+level_exit::kQueueWriteOffset,level_exit::RolledBackWrite(write));
}

void __fastcall RequestNextLevel(void* mgr,void*,uint32_t request){
    const auto returnRva=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
    // The twin lever stands in for SwitchLevel.trigger (same queue, same request).
    const auto caller=leverActive?level_exit::Caller::SwitchLevel:level_exit::Classify(returnRva);
    const bool live=connected.load();
    const auto current=level_exit::Policy(policy.load());
    const auto carry=level_exit::Transition(transition.load());
    if((caller==level_exit::Caller::FrontendEntity||caller==level_exit::Caller::MenuFrontend)&&!switchActive&&HoldCredits(mgr))return;
    if(switchActive||!level_exit::Holds(current,carry,caller,live)){
        if(live){
            AcquireSRWLockExclusive(&lock);
            if(caller==level_exit::Caller::SwitchLevel)++stats.levelExitPassedConnected;
            else if(caller!=level_exit::Caller::Other)++stats.menuQuitsConnected;
            stats.lastCaller=level_exit::CallerName(caller);
            ReleaseSRWLockExclusive(&lock);
            AIMP_WARN("session guards: level request from %s (RVA %06X) passes while connected (level_exit=%s)",
                level_exit::CallerName(caller),unsigned(returnRva),level_exit::PolicyName(current));
        }
        // Without a partner, too: the picture of another level is no level to enter (the change of the session does it in RunTransitionSwitch).
        if(!switchActive&&caller==level_exit::Caller::SwitchLevel){
            const auto at=reinterpret_cast<uintptr_t>(mgr);uint32_t next=0,entry=0;char to[72]{};
            if(Copy(at+level_exit::kQueueWriteOffset,&next,4)&&next<16&&Copy(at+level_exit::RolledBackWrite(next)*4,&entry,4))EntryName(entry,to);
            if(to[0])level_state::PictureAtSwitch(base,to);}
        PlayerSwapWorldEnds();originalRequest(mgr,request);return;
    }
    // SwitchLevel queued its target with queue_level (37B320) just before this
    // call: undo exactly that push and leave mgr+0x2DC clear, so the in-game
    // update never leaves gameplay and a later legitimate request (quit to the
    // main menu) cannot load the stale entry.
    const auto manager=reinterpret_cast<uintptr_t>(mgr);
    uint32_t write=0,entry=0;char name[72]{};
    const bool readable=Copy(manager+level_exit::kQueueWriteOffset,&write,4)&&write<16;
    const uint32_t previous=readable?level_exit::RolledBackWrite(write):0;
    if(readable&&Copy(manager+previous*4,&entry,4))EntryName(entry,name);
    const bool rolledBack=readable&&Store(manager+level_exit::kQueueWriteOffset,previous);
    const auto now=GetTickCount64();
    // carry: the host's exit becomes the transition both endpoints run (Session ->
    // LoadChannelTransitionBegin); the rolled-back request is re-issued at its Commit.
    const bool carried=level_exit::Carries(carry,isHost.load())&&name[0];
    if(carried)heldByName=leverActive;
    AcquireSRWLockExclusive(&lock);
    if(carried)++stats.levelExitCarried;else ++stats.levelExitRefused;
    stats.lastRefusedAtMs=now;stats.lastCaller=leverFriend.exchange(false)?"friend_exit":leverActive?"twin_lever":level_exit::CallerName(caller);
    strcpy_s(stats.lastLevel,name[0]?name:"(unknown)");stats.lastExit=RunningExit();
    const auto count=carried?stats.levelExitCarried:stats.levelExitRefused;
    ReleaseSRWLockExclusive(&lock);
    if(carried)AIMP_WARN("session guards: level exit to '%s' HELD while connected (SwitchLevel, request=%u, queue write %u -> %u%s); "
        "level_transition=%s: the host leads both players there; held exit #%u",name,request,write,previous,rolledBack?"":" NOT rolled back",
        level_exit::TransitionName(carry),count);
    else AIMP_WARN("session guards: level exit to '%s' REFUSED while connected (SwitchLevel, request=%u, queue write %u -> %u%s); "
        "level_exit=%s level_transition=%s%s, refusal #%u",name[0]?name:"(unknown)",request,write,previous,
        rolledBack?"":" NOT rolled back",level_exit::PolicyName(current),level_exit::TransitionName(carry),
        carry!=level_exit::Transition::End?" (a client's exit: the host is asked to take it)":"",count);
}

uint32_t __fastcall IsDlcLevel(void* mgr,void*){
    const auto returnRva=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
    if(!checkpoint_save_policy::ForceNoSavePath(returnRva,clientNoSave.load()))return originalIsDlc(mgr);
    const auto now=GetTickCount64();
    AcquireSRWLockExclusive(&lock);
    ++stats.clientSavesSkipped;stats.lastSkippedAtMs=now;const auto count=stats.clientSavesSkipped;
    ReleaseSRWLockExclusive(&lock);
    AIMP_INFO("session guards: authored checkpoint on a co-op client took the game's no-save path (#%u): no save request, "
        "no Cloud write, no slot change; only the host's game saves",count);
    return 1;
}

bool Bytes(uintptr_t rva,const uint8_t* expected,size_t n){
    uint8_t actual[16]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&!std::memcmp(actual,expected,n);
}
// 37B770, the save manager's next state (thiscall, 3 arguments). 26 opens "There has been an error while accessing the hard disk cache of the
// game. The game will return to the Main Menu." At the two places of the picture of the last visit (37CD00 could not write it, 38CAE0 could not
// read it, mission_picture.h) the game has already forgotten the picture (+B38/+B3C = 0) and would start the level as at any visit, if it were
// not for the dialog. So it is not opened there; everywhere else it is.
constexpr uintptr_t kSaveStateRva=0x37B770,kPictureNotWritten=0x37CE13,kPictureNotRead=0x38CC6A;constexpr uint32_t kCacheError=0x1A;
using SaveStateFn=void(__thiscall*)(void*,uint32_t,uint32_t,uint32_t);SaveStateFn originalSaveState=nullptr;bool pictureGuard=false;
void __fastcall SaveState(void* manager,void*,uint32_t state,uint32_t a,uint32_t b){
    const auto from=reinterpret_cast<uintptr_t>(_ReturnAddress())-base;
    if(state==kCacheError&&(from==kPictureNotWritten||from==kPictureNotRead)&&Config::Get().pictureCheck){
        AcquireSRWLockExclusive(&lock);++stats.pictureErrors;ReleaseSRWLockExclusive(&lock);
        AIMP_WARN("mission picture: the game could not %s its cache file; it goes on without the picture, the level starts as at any visit",from==kPictureNotWritten?"write":"read");return;}
    originalSaveState(manager,state,a,b);
}
// A direct call (E8 rel32) at callRva that lands on targetRva.
bool CallsTo(uintptr_t callRva,uintptr_t targetRva){
    uint8_t op=0;int32_t rel=0;
    return Copy(base+callRva,&op,1)&&op==0xE8&&Copy(base+callRva+1,&rel,4)&&callRva+5+rel==targetRva;
}

} // namespace

void SessionGuardsInstall(){
    if(tried)return;tried=true;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // request_next_level 39A650: cmp byte [esp+4],0; push esi; mov esi,ecx; je
    const uint8_t request[]={0x80,0x7C,0x24,0x04,0x00,0x56,0x8B,0xF1,0x74,0x47};
    // SwitchLevel.trigger 199320: push 1; call 39A650 (return 1993A0)
    const uint8_t switchPush[]={0x6A,0x01};
    if(Bytes(level_exit::kRequestNextLevelRva,request,sizeof(request))&&Bytes(0x199399,switchPush,sizeof(switchPush))&&
       CallsTo(0x19939B,level_exit::kRequestNextLevelRva)&&CallsTo(0x405572,level_exit::kRequestNextLevelRva)&&
       CallsTo(0x10FDCC,level_exit::kRequestNextLevelRva))
        levelExitInstalled=HookFunction(reinterpret_cast<void*>(base+level_exit::kRequestNextLevelRva),
            reinterpret_cast<void*>(&RequestNextLevel),reinterpret_cast<void**>(&originalRequest));
    // SwitchLevel.trigger: push ecx; push esi; mov esi,ecx; call 439BC0. Only names the exit that runs.
    const uint8_t trigger[]={0x51,0x56,0x8B,0xF1,0xE8};
    if(Bytes(kSwitchTriggerRva,trigger,sizeof(trigger)))
        HookFunction(reinterpret_cast<void*>(base+kSwitchTriggerRva),reinterpret_cast<void*>(&SwitchTrigger),
            reinterpret_cast<void**>(&originalSwitchTrigger));
    // 78BC60 "current level is under PRODUCTION\DLC": mov eax,[ecx+44]; push esi; cmp eax,-1; je
    const uint8_t isDlc[]={0x8B,0x41,0x44,0x56,0x83,0xF8,0xFF,0x74,0x0F};
    if(Bytes(checkpoint_save_policy::kIsDlcLevelRva,isDlc,sizeof(isDlc))&&
       CallsTo(checkpoint_save_policy::kCheckpointSaveDecisionCallRva,checkpoint_save_policy::kIsDlcLevelRva))
        saveInstalled=HookFunction(reinterpret_cast<void*>(base+checkpoint_save_policy::kIsDlcLevelRva),
            reinterpret_cast<void*>(&IsDlcLevel),reinterpret_cast<void**>(&originalIsDlc));
    // 37B770: mov eax,fs:[0]; push -1; push handler.
    const uint8_t saveState[]={0x64,0xA1,0x00,0x00,0x00,0x00,0x6A,0xFF,0x68};
    if(Bytes(kSaveStateRva,saveState,sizeof(saveState))&&CallsTo(kPictureNotWritten-5,kSaveStateRva)&&CallsTo(kPictureNotRead-5,kSaveStateRva))
        pictureGuard=HookFunction(reinterpret_cast<void*>(base+kSaveStateRva),reinterpret_cast<void*>(&SaveState),reinterpret_cast<void**>(&originalSaveState));
    if(!pictureGuard)AIMP_WARN("mission picture: the game's cache error (37B770) is not guarded");
    PlayerSwapInstall(base);OwnLoadInstall(base);FriendSavesInstall(base);LoadingScreenInstall();
    AIMP_INFO("session guards: level exit hook (39A650)=%d, client checkpoint no-save path (38BC60 at 1A26E8)=%d",
        levelExitInstalled.load(),saveInstalled.load());
}

void SessionGuardsUpdate(const SessionGuardsContext& c){
    const bool wasConnected=connected.exchange(c.connected),wasClient=clientNoSave.exchange(c.clientNoSave);
    policy=uint8_t(c.levelExit);transition=uint8_t(c.levelTransition);isHost=c.host;
    if(wasConnected!=c.connected)AIMP_INFO("session guards: connected=%d (level exits %s)",c.connected,
        c.connected&&c.levelExit!=level_exit::Policy::Allow?"refused":"pass through");
    if(wasClient!=c.clientNoSave)AIMP_INFO("session guards: co-op client checkpoint no-save path %s",c.clientNoSave?"ON":"off");
}

void SessionGuardsNoteSameExit(){AcquireSRWLockExclusive(&lock);++stats.exitsSame;ReleaseSRWLockExclusive(&lock);}
SessionGuardsSnapshot SessionGuardsRead(){
    AcquireSRWLockShared(&lock);auto s=stats;ReleaseSRWLockShared(&lock);
    s.levelExitInstalled=levelExitInstalled.load();s.saveInstalled=saveInstalled.load();
    s.connected=connected.load();s.clientNoSave=clientNoSave.load();s.host=isHost.load();s.levelExit=level_exit::Policy(policy.load());
    s.levelTransition=level_exit::Transition(transition.load());
    return s;
}

const char* SessionGuardsLevelExitLever(const char* nativeName){
    if(!levelExitInstalled.load())return "level_exit_hook_unavailable";
    if(!connected.load())return "level_exit_requires_connected_session";
    if(!level_exit::Holds(level_exit::Policy(policy.load()),level_exit::Transition(transition.load()),level_exit::Caller::SwitchLevel,true))
        return "level_exit_policy_allows_the_switch";
    if(!nativeName||!*nativeName||std::strlen(nativeName)>=sizeof(leverName))return "level_exit_name_invalid";
    if(leverPending.load())return "level_exit_already_queued";
    strcpy_s(leverName,nativeName);exitMadeIn=CharacterSpawnGeneration();leverFriend=false;leverPending=true;
    AIMP_WARN("session guards: twin level-exit lever queued for the next frame trigger phase");
    return "level_exit_queued";
}

const char* SessionGuardsTakeExit(const char* nativeName,uint32_t exit){
    if(!levelExitInstalled.load())return "level_exit_hook_unavailable";
    if(!connected.load()||!isHost.load())return "level_exit_requires_connected_host";
    if(!nativeName||!*nativeName||std::strlen(nativeName)>=sizeof(leverName))return "level_exit_name_invalid";
    if(leverPending.load())return "level_exit_already_queued";
    strcpy_s(leverName,nativeName);exitMadeIn=CharacterSpawnGeneration();leverFriend=true;
    if(!exit){leverPending=true;return "level_exit_queued";}
    AcquireSRWLockExclusive(&lock);friendExit.exit=exit;friendExit.post=true;friendExit.waiting=friendExit.own=false;ReleaseSRWLockExclusive(&lock);
    return "level_exit_queued";
}

namespace {
void SwitchFailed(const char* why){
    AcquireSRWLockExclusive(&lock);stats.switchState=why;ReleaseSRWLockExclusive(&lock);
    AIMP_WARN("session guards: level transition switch to '%s' failed: %s",switchName,why);
}
// The change happens now: whatever else was asked for in this world is that same change.
void ForgetExits(const char* why){
    AcquireSRWLockExclusive(&lock);const bool waited=friendExit.post||friendExit.waiting;friendExit.post=friendExit.waiting=friendExit.own=false;if(waited||leverPending.load())++stats.exitsDropped;ReleaseSRWLockExclusive(&lock);
    if(waited||leverPending.load())AIMP_INFO("session guards: an exit to '%s' still waiting here is dropped: %s",leverName,why);
    leverPending=false;leverFriend=false;
}
// The carried transition's own native switch: SwitchLevel.trigger's body for the agreed name.
void RunTransitionSwitch(){
    switchPending=false;ForgetExits("the change is made");
    char name[72]{};AcquireSRWLockShared(&lock);strcpy_s(name,switchName);ReleaseSRWLockShared(&lock);
    uint32_t world=0,manager=0;
    if(!Copy(base+0x12F0C88,&world,4)||!world||!Copy(world+0x3C,&manager,4)||!manager){SwitchFailed("failed:no_level_manager");return;}
    using FindFn=uint32_t(__thiscall*)(void*,const char*);
    using QueueFn=void(__thiscall*)(void*,uint32_t);
    using HookedRequestFn=void(__thiscall*)(void*,uint32_t);
    const uint8_t find[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x57,0x8B,0xF1};   // 3A86C0
    const uint8_t queue[]={0x8B,0x41,0x48,0x8B,0x54,0x24,0x04,0x89,0x14,0x81}; // 37B320
    if(!Bytes(0x3A86C0,find,sizeof(find))||!Bytes(0x37B320,queue,sizeof(queue))){SwitchFailed("failed:native_signature_mismatch");return;}
    uint8_t requested=0;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
    EnterCriticalSection(section);
    const uint32_t entry=reinterpret_cast<FindFn>(base+0x3A86C0)(reinterpret_cast<void*>(manager),name);
    if(entry){
        char destination[72]{};EntryName(entry,destination);
        level_state::PictureAtSwitch(base,destination);
        // The host's exit script has written it; not after an exit by name. The friend gets it with the host's table, or has none.
        if(isHost.load()?heldByName.exchange(false):!level_state::TakesOverState()){char from[72]{};SessionGuardsWorldName(from);level_state::ArrivalByName(base,from,destination);}
        level_state::AtSwitch(base,destination);   // nothing unless [net] level_state = shadow ordered it for this switch
        reinterpret_cast<QueueFn>(base+0x37B320)(reinterpret_cast<void*>(manager),entry);
        // Through the hooked entry as SwitchLevel.trigger calls it; switchActive passes it on.
        switchActive=true;
        reinterpret_cast<HookedRequestFn>(base+level_exit::kRequestNextLevelRva)(reinterpret_cast<void*>(manager),1);
        switchActive=false;
        Copy(manager+level_exit::kRequestedOffset,&requested,1);
    }
    LeaveCriticalSection(section);
    if(!entry){SwitchFailed("failed:level_entry_not_found");return;}
    if(!requested){SwitchFailed("failed:request_flag_not_set");return;}
    AcquireSRWLockExclusive(&lock);stats.switchState="requested";++stats.transitionSwitches;const auto n=stats.transitionSwitches;
    ReleaseSRWLockExclusive(&lock);
    AIMP_WARN("session guards: level transition: native switch to '%s' requested (find 3A86C0 -> queue 37B320 -> 39A650(1), "
        "mgr+2DC set; switch #%u)",name,n);
}
}

bool SessionGuardsWorldName(char (&name)[72]){
    name[0]=0;uint32_t world=0,manager=0,current=0,entry=0;const auto at=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(!base||at!=base||!Copy(base+0x12F0C88,&world,4)||!world||!Copy(world+0x3C,&manager,4)||!manager||
       !Copy(manager+level_exit::kQueueCurrentOffset,&current,4)||current==UINT32_MAX||!Copy(manager+(current&15)*4,&entry,4)||!entry)return false;
    EntryName(entry,name);return name[0]!=0;
}

const char* SessionGuardsSwitchLevel(const char* nativeName){
    if(!levelExitInstalled.load()||!originalRequest)return "level_exit_hook_unavailable";
    if(!nativeName||!*nativeName||std::strlen(nativeName)>=sizeof(switchName))return "level_transition_name_invalid";
    if(switchPending.load())return "level_transition_switch_already_queued";
    AcquireSRWLockExclusive(&lock);
    strcpy_s(switchName,nativeName);strcpy_s(stats.switchLevel,nativeName);stats.switchState="queued";
    ReleaseSRWLockExclusive(&lock);
    switchPending=true;
    AIMP_WARN("session guards: level transition: native switch to '%s' queued for the next frame trigger phase",nativeName);
    return "switch_queued";
}

namespace {
// The friend's exit: this host's own script takes it from the press on (BeatRelayExit); what does not come to its end in time goes on from the
// arrival step of this host's own instance. Either way the request comes in the end (held: leverFriend cleared by the hook); none in time falls
// back to the level by name.
void RunFriendExit(void* cathode){
    uint32_t exit=0;bool ask=false,post=false,late=false;const auto now=GetTickCount();const auto age=BeatRelayExitAge();
    AcquireSRWLockExclusive(&lock);
    if(friendExit.post){friendExit.post=false;friendExit.waiting=true;friendExit.postAt=now;exit=friendExit.exit;ask=true;}
    else if(friendExit.waiting){
        if(!leverFriend.load())friendExit.waiting=friendExit.own=false;
        else if(friendExit.own){if(beat_policy::ExitLate(friendExit.begun,now-friendExit.postAt,age)){friendExit.own=false;friendExit.postAt=now;exit=friendExit.exit;post=true;}}
        else if(now-friendExit.postAt>=FriendExitMs){friendExit.waiting=false;late=true;}}
    ReleaseSRWLockExclusive(&lock);
    if(late){AIMP_WARN("session guards: the friend's exit did not run here; the level is requested by name");leverPending=true;return;}
    if(!ask&&!post)return;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
    EnterCriticalSection(section);
    // The mission ends on the way from the button to the level change: this host's own lift, train or mission script takes the exit, whole.
    auto state=ExitState::Unknown;if(ask)state=BeatRelayExit(cathode,exit);else BeatRelayExitRest(cathode,exit);
    if(state!=ExitState::Unknown){
        LeaveCriticalSection(section);
        AcquireSRWLockExclusive(&lock);friendExit.own=true;friendExit.begun=state==ExitState::Begun;ReleaseSRWLockExclusive(&lock);
        AIMP_INFO("session guards: the friend's exit %08X: this host's own script %s",exit,state==ExitState::Begun?"takes it from the press on":"takes it already");return;}
    const char* refusal=BeatRelayFireOutput(cathode,kArrivalOnceLeaf,exit,kOnSuccess);
    LeaveCriticalSection(section);
    if(refusal){
        AcquireSRWLockExclusive(&lock);friendExit.waiting=false;ReleaseSRWLockExclusive(&lock);
        AIMP_WARN("session guards: the friend's exit %08X cannot run here (%s); the level is requested by name",exit,refusal);
        leverPending=true;return;}
    AIMP_INFO("session guards: the friend's exit %08X: this host's own script chooses the arrival and asks for the level",exit);
}
}
void SessionGuardsTriggerPhase(uintptr_t imageBase,void* cathode,unsigned mode){
    if(mode==1||mode==2||imageBase!=base||!originalRequest)return;
    OwnLoadPhase();
    if(switchPending.load())RunTransitionSwitch();
    if((leverPending.load()||leverFriend.load())&&!level_exit::StillMeant(exitMadeIn.load(),CharacterSpawnGeneration()))ForgetExits("the world it was made in is gone");
    RunFriendExit(cathode);
    if(!leverPending.load())return;
    leverPending=false;
    // Re-check on the game thread: never let the lever switch a twin's level by itself (with
    // carry, the hook holds it and the carried transition switches both endpoints).
    if(!connected.load()||!level_exit::Holds(level_exit::Policy(policy.load()),level_exit::Transition(transition.load()),
        level_exit::Caller::SwitchLevel,true)){
        AIMP_WARN("session guards: twin level-exit lever dropped (no longer connected, or level_exit=allow)");return;}
    uint32_t world=0,manager=0;
    if(!Copy(base+0x12F0C88,&world,4)||!world||!Copy(world+0x3C,&manager,4)||!manager){
        AIMP_WARN("session guards: twin level-exit lever: no level manager");return;}
    using FindFn=uint32_t(__thiscall*)(void*,const char*);
    using QueueFn=void(__thiscall*)(void*,uint32_t);
    using HookedRequestFn=void(__thiscall*)(void*,uint32_t);
    const uint8_t find[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x57,0x8B,0xF1};   // 3A86C0
    const uint8_t queue[]={0x8B,0x41,0x48,0x8B,0x54,0x24,0x04,0x89,0x14,0x81}; // 37B320
    if(!Bytes(0x3A86C0,find,sizeof(find))||!Bytes(0x37B320,queue,sizeof(queue))){
        AIMP_WARN("session guards: twin level-exit lever: native signature mismatch");return;}
    // Under the CATHODE execution section, like SwitchLevel.trigger's own call.
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
    EnterCriticalSection(section);
    const uint32_t entry=reinterpret_cast<FindFn>(base+0x3A86C0)(reinterpret_cast<void*>(manager),leverName);
    if(entry){
        reinterpret_cast<QueueFn>(base+0x37B320)(reinterpret_cast<void*>(manager),entry);
        // Through the hooked entry, exactly as SwitchLevel.trigger calls it.
        leverActive=true;
        reinterpret_cast<HookedRequestFn>(base+level_exit::kRequestNextLevelRva)(reinterpret_cast<void*>(manager),1);
        leverActive=false;
    }
    LeaveCriticalSection(section);
    if(!entry)AIMP_WARN("session guards: twin level-exit lever: %s entry not found",leverName);
}

std::string SessionGuardsJson(){
    auto s=SessionGuardsRead();char json[900];
    // Native level names use backslashes ("Production\TECH_Hub"): not JSON-safe.
    for(auto& c:s.lastLevel)if(c=='\\'||c=='"')c='/';
    for(auto& c:s.switchLevel)if(c=='\\'||c=='"')c='/';
    _snprintf_s(json,sizeof(json),_TRUNCATE,
        "{\"levelExitInstalled\":%s,\"saveInstalled\":%s,\"connected\":%s,\"clientNoSave\":%s,\"levelExit\":\"%s\","
        "\"levelExitRefused\":%u,\"levelExitPassedConnected\":%u,\"menuQuitsConnected\":%u,\"lastLevel\":\"%s\",\"lastCaller\":\"%s\",\"lastExit\":\"%08X\","
        "\"lastRefusedAtMs\":%llu,\"clientSavesSkipped\":%u,\"lastSkippedAtMs\":%llu,\"levelTransition\":\"%s\",\"host\":%s,"
        "\"levelExitCarried\":%u,\"exitsDropped\":%u,\"exitsSame\":%u,\"pictureErrors\":%u,\"transitionSwitches\":%u,\"switchState\":\"%s\",\"switchLevel\":\"%s\"}",
        s.levelExitInstalled?"true":"false",s.saveInstalled?"true":"false",s.connected?"true":"false",s.clientNoSave?"true":"false",
        level_exit::PolicyName(s.levelExit),s.levelExitRefused,s.levelExitPassedConnected,s.menuQuitsConnected,s.lastLevel,s.lastCaller,s.lastExit,
        static_cast<unsigned long long>(s.lastRefusedAtMs),s.clientSavesSkipped,static_cast<unsigned long long>(s.lastSkippedAtMs),
        level_exit::TransitionName(s.levelTransition),s.host?"true":"false",s.levelExitCarried,s.exitsDropped,s.exitsSame,s.pictureErrors,s.transitionSwitches,s.switchState,s.switchLevel);
    return json;
}

} // namespace aimp
