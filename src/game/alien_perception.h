#pragma once
#include "net/npc_position_wire.h"
#include <array>
#include <string>
namespace aimp {
struct NpcPlayerPerceptionRow {
    entity_path::Path path;
    uintptr_t body=0,row=0,job=0;
    uint32_t id=0,generation=0,species=0;
    uint32_t localQueries=0,remoteQueries=0,remoteResults=0,revokedResults=0;
    uint32_t selectedTargetId=0,selectionReadbacks=0,remoteTargetReadbacks=0,localTargetReadbacks=0;
};
// Director focus seams (alien_perception.cpp): 0 STALK sweep box (3586B1),
// 1 STALK objective (357278), 2 job activity position (35732B), 3 job activity
// urgency (358AFC), 4 HIDING_PLAYER end-of-search hint (363EBF).
constexpr unsigned AlienDirectorSeams=5;
struct AlienDirectorCounts {
    bool installed=false;
    uint32_t idleCopy=0,idleHost=0;       // of those: it hunted nobody (alien_hint_turn.h)
    uint32_t copy[AlienDirectorSeams]{};  // answered with the copy (the Alien's own selection)
    uint32_t host[AlienDirectorSeams]{};  // answered with the local player (retail)
    // Menace from the copy's view (MenaceUpdate). Approximation (no live DXP1
    // stream): frames the copy's aim cone and the Alien's sight of it saw the
    // Alien up close (seen), frames that topped the gauge up (exposed), the total
    // added. The gauge value, menace count (+1F5) and phase (+1E4) after the last
    // top-up of either source.
    bool exposureInstalled=false;
    uint32_t seen=0,exposed=0;float added=0,gauge=0;uint8_t menaces=0,phase=0;
    // The client's own probe (DXP1, director_exposure.cpp): frames topped up from
    // a fresh "seen" report, frames with a live report that added nothing (stale,
    // not seen, out of the host's 8 m), the total added.
    uint32_t reportedFrames=0,reportedIdle=0;float reportedAdded=0;
    // The local camera's own native fill (2FBEB0's seen branch, +1EC = now).
    uint32_t nativeFrames=0;float nativeAdded=0;
    // Gauge activations (2F4720: a menace counted, approach -> back-off) made by
    // a top-up, per source; other menace count rises (native fill or the
    // "deemed" timer); withdraw state changes seen.
    uint32_t reportedActivations=0,approxActivations=0,otherMenaces=0,withdrawChanges=0;
    const char* source="none";
    // The host Alien's menace manager, every frame (2FBEB0 after the original).
    struct Menace {bool valid=false;float value=0,pending=0;uint32_t level=0,phase=0,withdraw=0,frames=0;
        uint8_t menaces=0,sweeps=0,perMenace=0,maxReached=0,suspended=0,sticky=0,hidden=0;} menace;
};
// [ownership] npc_sense_copy (host): the local-player-only NPC sense paths
// answered for the client's copy. genericVisits: 31F3F0 visits of an
// observer bound by the generic capture (any kind 2..9); torchRecords/torchOn:
// 331BE0 flashlight checks of a record whose target is the copy (33203F gate)
// and those where the partner's torch was on; torchPoints: 2CF280 answered
// with the copy for such a record (2CF285 from 33202E); directorPasses: the
// director's proximity/flashlight pass (31B140) run a second time for the copy
// with its own per-agent state, directorTorch: copy passes with the partner's
// torch on, directorMarked: agent marks left by the copy passes; aimCopy:
// 385BF0 ("player camera direction", humans' aim check 2D33D0) answered with
// the copy's replicated aim.
struct NpcSenseCopyCounts {
    bool torchGate=false,directorHook=false,directorGate=false,aimHook=false;
    uint32_t genericVisits=0,torchRecords=0,torchOn=0,torchPoints=0;
    uint32_t directorPasses=0,directorTorch=0,directorMarked=0,aimCopy=0;
};
// [ownership] npc_cone_copy (host): script view cones that watch "the player"
// (TriggerViewCone 170F10 whose target is a VariableThePlayer, e.g. the
// CCTV_Camera archetype with DetectPlayerOnly) test the client's copy as well
// as the host's player (alien_perception.cpp "View cones"). Per cone: the
// VariableThePlayer entity it watches, whether that entity answers the copy
// now, test cycles (all / on the copy), cycles that saw the local player /
// the copy, switches, provider answers given with the copy.
struct NpcConeWatchRow {uint32_t cone=0,entity=0;bool copy=false,lastVisible=false;
    uint32_t tests=0,copyTests=0,localSeen=0,copySeen=0,flips=0,copyAnswers=0;};
struct NpcConeWatchCounts {bool installed=false,enabled=false;uint32_t updates=0,scoped=0,bound=0,count=0,starts=0,stops=0;NpcConeWatchRow rows[8];};
NpcConeWatchCounts AlienPerceptionConeRead();
// The VariableThePlayer providers (full_player_thrown.cpp BeginProvider) ask
// this for every VariableThePlayer entity: true, with the copy's body, while a
// view cone watching that entity tests the copy. A cone binds to the
// VariableThePlayer it resolves while its own update runs.
bool AlienPerceptionConePlayer(uintptr_t entity,uintptr_t& body);
// Host, gameplay admitted: the client's current copy (body, spawn generation),
// the player the copy's notice pass (npc_notice.h) asks 38BAF0 for.
bool AlienPerceptionNoticeCopy(uintptr_t& body,uint32_t& generation);
// The same copy also while it is being placed (a correction): for questions about where the friend is, not who an NPC selects.
bool AlienPerceptionCopyBody(uintptr_t& body,uint32_t& generation);
struct AlienPerceptionSnapshot {
    NpcSenseCopyCounts sense;
    bool available=false,active=false,failed=false,pending=false;
    uint64_t authority=0,self=0;
    npc_position::Epoch epoch;
    uint32_t generation=0,observerId=0,targetId=0;
    uint32_t localQueries=0,remoteQueries=0,remoteResults=0,revokedResults=0,nativeAnchors=0;
    uint32_t copyContacts=0;  // the copy's own character contacts resolved to the copy (3F45D0)
    uint32_t queryVisits=0,phaseRefused=0,observerRefused=0,targetRefused=0,queueBusy=0;
    uint32_t staleDropped=0;  // remote rays the engine never answered; untracked, not fatal
    const char* targetRefusal="none";
    AlienDirectorCounts director;
    std::array<NpcPlayerPerceptionRow,18> observers{};
    const char* state="unavailable";
};
void AlienPerceptionInstall();
// The historical API name is retained by the shared gameplay admission owner.
// The authority augments player queries for the Alien (the legacy channel's
// registered owner, else the generic NPC capture by script pair) and each
// bound TECH_COMMS Android. Each observer retains its own native asynchronous
// job and local/remote alternation. Human NPC bindings are not admitted here.
// Clients keep their replica AI owner. Native jobs retain collision/occlusion
// and destruction; no global player pointer or target record is modified.
// Touch: the character contact handler (3FFC80) resolves the contact's own body
// through its character-table slot as a CATHODE CHARACTER (3F45D0 -> 2544E0).
// The copy is a LOGIC_CHARACTER without that interface, so its contacts with
// the Alien never reached the handler's touch exchange (message 3 -> TOUCHED)
// the local player's contacts produce. Only that slot, holding the copy's
// script pair, resolves to the copy.
bool AlienPerceptionBegin(uint64_t authority,uint64_t self,const npc_position::Epoch&,uint32_t generation);
void AlienPerceptionReset();
bool AlienPerceptionQuiescent();
AlienPerceptionSnapshot AlienPerceptionRead();
// After a fault: rays still owed to the failed admission are no longer tracked (a late answer runs unscoped, as any untracked ray's).
void AlienPerceptionRecover();
void AlienPerceptionForget();   // game/partner_leftovers.h
std::string AlienPerceptionJson();
}
