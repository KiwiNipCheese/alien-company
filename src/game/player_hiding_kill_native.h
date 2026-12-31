#pragma once
#include "game/player_hiding_kill_state.h"
#include "game/alien_replica_owner.h"
#include "game/private_hiding_graph.h"
namespace aimp {
struct PlayerHidingKillNativeSnapshot {
    bool available=false,prepared=false,active=false,pending=false,failed=false,retiring=false;
    bool graphRetained=false;
    private_hiding_graph::Snapshot graphRetirement;
    hiding_kill::Event applied;
    uint32_t started=0,completed=0,sourceQueued=0;
    const char* reason="unavailable";
    // Host twin diagnostics of the remote victim's kill grant (the receiver's
    // private Hiding_logic: Box -> TriggerVolumeFilter -> pad -> Busted! ->
    // ClosestNPC_Attacks on_success): VolumeTick state, link gate verdicts in
    // that graph, and what the on_success output carried. seenHiding/motionTracker:
    // the branch's mirrored verdicts of the hidden client; exposures: rising edges.
    bool volumeActive=false,busted=false,hunted=false,seenHiding=false,motionTracker=false;int volumeBox=-1;uint32_t exposures=0;
    uint32_t volumeTicks=0,linksAllowed=0,linksDenied=0,outputs=0,grants=0,captureRefused=0,lastBoundKind=0xFFFFFFFF;
    // The occupied cupboard's search flare in the selected private branch
    // (hiding_search_flare_policy.h): offers (intro -> TriggerRandom), its
    // allow/suspend decisions, links run inside the Combi, and the Combi's
    // denied outputs: an NPC began (StartedLockerSearch) / ended (EndOfSearchJob)
    // its search of the copy's cupboard. lastSearchMs: GetTickCount of the last begin.
    // searchFlare: the Combi's entity state in the selected branch (1 suspended,
    // 0 allowed, -1 unknown); searchCancelled: suspends on the copy's exit.
    uint32_t searchOffers=0,searchAllowed=0,searchSuspended=0,searchInternal=0,searchStarted=0,searchFinished=0,lastSearchMs=0,searchCancelled=0;
    int searchFlare=-1;
    // At the last allow: the Combi subtree's nodes, those still suspended under
    // it, those the allow cleared, and the OR of their entity state words.
    uint32_t searchNodes=0,searchNodesSuspended=0,searchNodesAllowed=0,searchStateOr=0;
    // The private Combi's flare tasks (searchTasks), moves of them to the copy's
    // cupboard (hiding_search_flare_policy.h TaskPoint), polls with no placed
    // point, the task's distance from the copy, and HIDING_PLAYER jobs begun by an
    // Alien hunting the copy (the job whose favoured candidate is that flare).
    uint32_t searchTasks=0,searchTaskMoves=0,searchTaskUnplaced=0,searchHidingJobs=0;float searchTaskDistance=-1;
    // Retail's Alien progression ([world 12F0C88]+A8): flags (+4; 0x80 = the
    // HIDING_PLAYER job may search the occupied cupboard), hiding searches begun
    // (+10), mode ([[world+88]+28]; 3 = all learned), and the native increments
    // the twin knob [debug] alien_locker_search_learned made.
    bool progressionValid=false,lockerSearchLearned=false;uint32_t progressionFlags=0,progressionSearches=0,progressionMode=0,progressionLearned=0;
    // Twin: each branch's Box_1 (0 High, 1 Low), the copy's private one and the
    // level's shared instance's: world matrix (4C2900) and trigger-volume entry.
    struct BoxSeen {bool valid=false;uint32_t id=0,entry[12]{};float matrix[12]{};uint32_t shape[48]{};};
    BoxSeen boxPrivate[2],boxShared[2];
    // The latest action's commands (0 attacker, 1 victim, 2 the source's death
    // leaf), kept until the next action: ms from its native start to the first
    // action18 readback (ActionReady) and to its callback (4 finished, 9 stopped),
    // 0 = not (yet); and how far the victim's root moved from where its command started.
    // loadMs: request_load -> load state 8 (ManualLoading kill leaves), loadState:
    // that state when requested (8 = was loaded).
    struct Timeline {bool started=false;uint32_t readyMs=0,callbackMs=0,ageMs=0,loadMs=0,loadState=0,sharedState=0;uint16_t event=0;};
    Timeline timeline[3];float victimMoveM=0;uint32_t loadTimeouts=0;
    // Alien kills whose victim was downed instead ([net] spectate), and own cupboards reset after one (GetOut).
    uint32_t survived=0,survivedResets=0;
    // The copy's drag-out command in a level without a script identity for it: started through the copy's own processor, ended (natively,
    // no callback that names it), not shown at all and why.
    uint32_t borrowedStarts=0,borrowedEnds=0,victimSkipped=0,attackerLetGo=0;const char* victimSkip="none";
    // Client: ATOMIC_SCRIPT-equivalent dispatches of the replica Alien's command
    // queue (PlayerHidingKillNativeReplicaPump), and the last reason one was skipped.
    uint32_t replicaPumps=0;const char* replicaPump="idle";
    // An Android's pull-out of the hidden copy (hiding_kill::PulloutVariant). Host: grants (the copy's
    // ClosestNPC_Attacks fired with a kind-2 NPC bound), begins, refused (Joe not captured), attacker
    // (its actor id). Both: started (drag-out commands started on attacker and victim), completed.
    // Client: disables (own branch DisableActionMaps at the handoff), resets (own branch GetOut at the end).
    // Host: hostSeen, hides in which an NPC hunting the copy saw it climb in (was_player_seen_hiding).
    struct Pullout {uint32_t grants=0,begins=0,refused=0,started=0,completed=0,disables=0,resets=0,attacker=0,hostSeen=0;
        const char* reason="idle";} pullout;
};
// Host: the locker search of the hidden client's cupboard (net/hiding_search_wire.h,
// HKS1). One search per hide: natural (the copy's private Combi flare fired
// Alien_started, hiding_search_flare_policy.h) or the twin lever
// (PlayerHidingKillNativeSearchArm). verdict: hiding_search_wire::Verdict.
struct PlayerHidingSearchSnapshot {
    uint32_t serial=0,hidingRevision=0,startedMs=0,endedMs=0,verdictMs=0,resolved=0;
    bool active=false,ended=false,natural=false,applied=false,timedOut=false,leverArmed=false;
    uint8_t verdict=0;NpcPositionActor alien;
    uint32_t begins=0,ends=0,started=0,won=0,failed=0,refused=0,timeouts=0,grants=0,late=0;
    float leverRadius=0,alienDistance=-1;const char* reason="idle";
};
PlayerHidingSearchSnapshot PlayerHidingKillNativeSearchRead();
// The client's verdict for `serial` (hiding_search_wire::Verdict as uint8_t).
void PlayerHidingKillNativeSearchVerdict(uint32_t serial,uint8_t verdict);
// Twin lever (agent command hide-search-arm:<m>): the next time an Alien this host
// simulates, whose own selection is the hidden copy, stands within radiusM of
// it while it idles inside, that Alien searches the copy's cupboard (as the
// Combi's Alien_started would) for kLeverSearchMs.
const char* PlayerHidingKillNativeSearchArm(float radiusM);
bool PlayerHidingKillNativePrepare(uint64_t host,uint64_t self,const npc_position::Epoch&,
    uint64_t peer,uint64_t peerEpoch,uint32_t generation);
bool PlayerHidingKillNativeSourceBegin(uint32_t generation);
void PlayerHidingKillNativeSourceEnd();
bool PlayerHidingKillNativeCapture(hiding_kill::Event&,NpcPositionActor& sourceAlien);
void PlayerHidingKillNativeCaptured(const hiding_kill::Event&);
// windowMs: the channel's admission window for the event (the host's movement
// lease, net/frame_window.h); a Begin must still lie inside it to start.
bool PlayerHidingKillNativeSubmit(const AlienReplicaOwnerBinding&,const hiding_kill::Event&,uint32_t receivedAt,uint32_t windowMs=250);
// Client, generic NPC sync (the default): the attacker is the
// passive replica of the host's Alien path (net/npc_position_channel.cpp
// NpcPositionChannelReplica), `incarnation` the host's id the stream names.
bool PlayerHidingKillNativeSubmitGeneric(const NpcPositionActor& replica,uint32_t incarnation,const hiding_kill::Event&,uint32_t receivedAt,uint32_t windowMs=250);
PlayerHidingKillNativeSnapshot PlayerHidingKillNativeRead();
// While gameplay is admitted a failure here takes down the kill alone, never the copy's input.
void PlayerHidingKillNativeSetRecoverable(bool recoverable);
// live: the session goes on (the feature failed and starts again by itself, net/feature_recovery.h). What still has to be let go afterwards may
// then need more than one step without counting as a fault of the partner's body, which ended the friend's session.
void PlayerHidingKillNativeClear(bool live=false);
bool PlayerHidingKillNativeRetireReady();
bool PlayerHidingKillNativeForget();   // game/partner_leftovers.h
// The kill graph is shut down and waits only for the dead copy's own destroy
// (private_hiding_graph::AwaitingOwnerRelease): the copy may be retired first.
bool PlayerHidingKillNativeAwaitsCopyRelease();
// Invoked only from the existing hiding/native trigger phase and hook windows.
void PlayerHidingKillNativePhase(uintptr_t base,void* manager,unsigned mode);
bool PlayerHidingKillNativeOwns(const NpcPositionActor&);
// Client, from the AI component update (3342A0 detour) of a passive replica,
// after the original: the only native dispatcher of a Character's command queue
// (body+3570: +0 current, +4 pending) is the behaviour-tree leaf ATOMIC_SCRIPT
// (update 2D2830 -> 2795E0/279150), and a held replica (spec+1F = 0) never runs
// its tree. This runs that leaf's per-frame call, 279150(body+3570, 1), for the
// replicated kill's own Alien command only: promote + start (279000 -> request
// vt+1C 277B00 -> vt+90 286010: type5 selector 18, 2579F0) and update (vt+28 ->
// 27FC40: deferred transition, completion and its callbacks).
void PlayerHidingKillNativeReplicaPump(uintptr_t body);
// Twin only (twin-npc-script:<id>, host): the script commands of an NPC whose own tree is switched off (a level's Joe before its mission) run
// all the same, by the same dispatch. False: no such NPC.
bool PlayerHidingKillNativeTwinScripts(uint32_t id);
void PlayerHidingKillNativeInstall(uintptr_t base);
bool PlayerHidingKillNativeOwnsVictim(uintptr_t body);
// Host: the drag-out of `body` has played and its death leaf is queued or running: a lethal commit now is that leaf's.
// No lock but the identity's: called inside the native health commit (game/spectate.cpp Lethal).
bool PlayerHidingKillNativeDeathBlow(uintptr_t body);
bool PlayerHidingKillNativeControlAllowed(uintptr_t request);
// Called by the sole existing native command/output hooks, under CATHODE.
void PlayerHidingKillNativeStarted(uintptr_t entity,uintptr_t handle,uintptr_t trigger,uintptr_t body);
void PlayerHidingKillNativeCallback(uintptr_t entity,uintptr_t body,uint32_t event);
bool PlayerHidingKillNativeOutput(uintptr_t source,uintptr_t key,uintptr_t message);
bool PlayerHidingKillNativePrivate(uintptr_t entity);
bool PlayerHidingKillNativeVariable(uintptr_t entity,uintptr_t& victim);
}
