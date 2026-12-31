#include "net/arrival_cover.h"
#include "core/config.h"
#include "core/log.h"
#include "game/pause_native.h"
#include "game/player_swap.h"
#include <windows.h>
#include <cstdio>

namespace aimp {
namespace {
// All on the session tick thread (Present); the status read copies plain counters.
arrival_cover::Policy policy;
bool asked=false;                    // the halt bit was asked of the game and not yet seen taken back
bool loadStarted=false;              // no halt again before this arrival is over
uint32_t halts=0,haltRefused=0,shownFrames=0;uint64_t haltedAt=0,haltedMs=0;
uintptr_t Base(){return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}
void Halt(bool on,uint64_t now){
    if(on){
        if(!asked){haltedAt=now;++halts;AIMP_INFO("arrival: the world this game entered by itself stands still until the host's image is there");}
        asked=true;if(!PauseNativeHalt(Base(),true))++haltRefused;
        return;
    }
    // Every tick until the game's own mask no longer has the bit: a world left halted would be a game that hangs.
    if(asked&&PauseNativeHalt(Base(),false)){asked=false;haltedMs+=now-haltedAt;AIMP_INFO("arrival: that world runs again after %llu ms",now-haltedAt);}
}
}
void ArrivalCoverTick(const arrival_cover::Want& want){
    const auto now=GetTickCount64();
    arrival_cover::In in;in.now=now;in.want=want;in.allowed=Config::Get().arrivalCover;
    if(!want.arriving)loadStarted=false;
    if(loadStarted)in.want.halt=false;
    const bool was=policy.Covering();
    policy.Step(in);
    Halt(policy.halting,now);
    if(!was&&policy.Covering())AIMP_INFO("arrival: the picture is covered until this player stands beside the host (at most %u s)",in.capMs/1000);
    if(was&&!policy.Covering()){
        // Shown again means seen: a black fade of the level's start that nobody lifts (the host's game died meanwhile: the friend looked
        // at a black picture for two minutes) goes after four seconds.
        PlayerSwapWatchFade(true);
        if(policy.phase==arrival_cover::Phase::Spent)AIMP_WARN("arrival: the picture is shown again after %u ms: %s",policy.lastMs,policy.ended);
        else AIMP_INFO("arrival: the picture is shown again after %u ms: %s",policy.lastMs,policy.ended);}
}
void ArrivalCoverLoadStarts(){loadStarted=true;policy.halting=false;Halt(false,GetTickCount64());}
uint32_t ArrivalCoverMs(){return policy.Covering()?uint32_t(GetTickCount64()-policy.since):0;}
bool ArrivalCoverShown(){
    if(!policy.Covering()||PauseNativeRead().menuOpen)return false;
    ++shownFrames;return true;
}
std::string ArrivalCoverJson(){
    char out[420];const auto now=GetTickCount64();
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"enabled\":%s,\"phase\":\"%s\",\"covers\":%u,\"coveredMs\":%llu,\"ended\":\"%s\",\"halting\":%s,\"haltAsked\":%s,"
        "\"halts\":%u,\"haltedMs\":%llu,\"haltRefused\":%u,\"frames\":%u}",Config::Get().arrivalCover?"true":"false",arrival_cover::PhaseName(policy.phase),policy.covers,
        policy.Covering()?static_cast<unsigned long long>(now-policy.since):static_cast<unsigned long long>(policy.lastMs),policy.ended,policy.halting?"true":"false",
        asked?"true":"false",halts,static_cast<unsigned long long>(haltedMs+(asked?now-haltedAt:0)),haltRefused,shownFrames);
    return out;
}
}