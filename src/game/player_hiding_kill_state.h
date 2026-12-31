#pragma once
#include "game/player_hiding_state.h"
#include "game/authored_alien_policy.h"
#include "net/npc_paired_wire.h"
namespace aimp::hiding_kill {
enum class Phase:uint8_t {Begin=1,Active=2,Ended=3};
enum class End:uint8_t {None=0,NativeComplete=1,Dead=2,Cancelled=3};
// Variants 1..4: the Alien's authored hiding kill (Alien_death_varient 0..3).
// Variant 5: an Android's locker pull-out (Hiding_logic NPC branch:
// android_death_android_v_1 99F69EF1 on the Joe, android_death_player_v_1
// B5B56238 on the hider, player_hiding_draggedout_android). The hider survives
// it. The attacker is any NPC path the host streams (alienPath names the Joe or the Alien; the receiver takes it only for its own replica of
// that path, species and incarnation). Until 0.10.21 an Alien had to be the one the level's manifest names for the mod's own spawn
// (authored_alien_policy.h Candidate); in most levels the story's Alien is another, and its kill could not be told to the friend.
constexpr uint8_t PulloutVariant=5;
constexpr unsigned MaxAttackerPath=8;  // the HKL1 header holds 8 path ids
inline bool Pullout(uint8_t variant){return variant==PulloutVariant;}
struct Event {
    uint64_t revision=0;
    uint32_t sequence=0,sourceMs=0,hidingRevision=0,alienIncarnation=0;
    uint8_t variant=0;
    npc_paired::Victim victim=npc_paired::Victim::HostPlayer;
    Phase phase=Phase::Begin;End end=End::None;
    PlayerHidingState hiding;
    entity_path::Path alienPath;
};
inline bool Valid(const Event& e,bool source=false){
    const bool pullout=Pullout(e.variant);
    return e.revision&&e.sequence&&e.hidingRevision&&(source||e.alienIncarnation)&&e.variant>=1&&e.variant<=PulloutVariant&&
        (e.victim==npc_paired::Victim::HostPlayer||e.victim==npc_paired::Victim::ClientPlayer)&&
        uint8_t(e.phase)>=1&&uint8_t(e.phase)<=3&&uint8_t(e.end)<=3&&
        ((e.phase==Phase::Ended)==(e.end!=End::None))&&
        (e.phase==Phase::Begin?e.sequence==1:e.phase==Phase::Active?e.sequence==2:e.sequence==2||e.sequence==3)&&
        e.hiding.revision==e.hidingRevision&&(pullout||e.hiding.alienVariant==e.variant)&&
        e.hiding.phase!=PlayerHidingPhase::Outside&&PlayerHidingStateValid(e.hiding)&&!player_hiding_catalog::IsUnlisted(e.hiding.path)&&
        e.alienPath.count>=1&&e.alienPath.count<=MaxAttackerPath;
}
inline bool SameAction(const Event& a,const Event& b){
    return a.revision&&a.revision==b.revision&&a.variant==b.variant&&a.victim==b.victim&&
        a.hidingRevision==b.hidingRevision&&a.alienIncarnation==b.alienIncarnation&&
        PlayerHidingStateSame(a.hiding,b.hiding)&&player_hiding_catalog::Same(a.alienPath,b.alienPath);
}
inline bool Same(const Event& a,const Event& b){return SameAction(a,b)&&a.sequence==b.sequence&&a.sourceMs==b.sourceMs&&a.phase==b.phase&&a.end==b.end;}
}
