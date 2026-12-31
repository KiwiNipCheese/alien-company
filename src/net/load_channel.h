#pragma once
#include "net/arrival_cover_policy.h"
#include <cstdint>
#include <string>
namespace aimp {
struct LoadChannelSnapshot {
    bool enabled=false,gameplayReady=false,restartRequired=false,loadRequested=false;
    uint64_t host=0,peer=0,hostNonce=0,clientNonce=0;
    uint32_t sequence=0,generation=0,sent=0,received=0,rejected=0;
    uint32_t nativeLoadCount=0;
    uint64_t catalogRetirementSerial=0;
    bool catalogReserved=false,catalogCommitted=false,catalogReady=false;
    const char* state="disabled";
    bool replayActive=false,replayNativeRequested=false,replayWorldReady=false,replayBarrierComplete=false;
    const char* replayState="idle";
    uint32_t replayFromGeneration=0,replayLoadedGeneration=0,replayElapsedMs=0,replayInjected=0;
    // Host -> client CHSV01 transfer, only when the client's own checkpoint
    // differs or is absent (net/checkpoint_transfer.h). Memory only.
    const char* transferRole="none"; // none|host|client
    const char* transferState="idle";
    uint32_t transferBytes=0,transferChunks=0,transferChunksDone=0,transferDuplicates=0,transferRejected=0,
        transferLate=0,transferAttempts=0,transferElapsedMs=0;
    bool transferVerified=false,transferNativeServed=false;
    char transferSha256[65]{},transferLocalSha256[65]{}; // host image; client's own before transfer
    // Session guards. The checkpoint file this cycle uses (game/checkpoint_slot.h)
    // and why; native saves/loads seen while Playing (a save no longer ends the
    // session, game/checkpoint_state.h); a deliberate end (Conclude, e.g. a
    // level exit) that disables the automatic relaunch on both endpoints.
    unsigned checkpointSlot=1;
    const char* slotReason="none";
    // The file actually read when it is not the slot file ([net] checkpoint =
    // MSSVnn, or a twin [twin] checkpoint_file path), whether its bytes reached
    // this endpoint's slot read (sourceServed) and whether that turned this
    // process's Steam Cloud writes off.
    char checkpointSource[260]{};
    const char* sourceState="slot_file";
    bool sourceServed=false,sourceSavesBlocked=false;
    uint32_t nativeSavesSeen=0,nativeLoadsSeen=0;
    const char* saveActivity="idle";
    bool concluded=false;
    const char* concludeReason="";
    // The barrier's loot seed (game/loot_seed.h): the host's choice, armed on
    // both before the native load, applied when that load's pool restore took it.
    uint32_t lootSeed=0;bool lootSeedArmed=false,lootSeedApplied=false;
    // A carried level transition ([net] level_transition = carry, net/level_transition_wire.h):
    // transitioning while both endpoints drain the admitted cycle (Session retires every channel and
    // the copy); transitionCycle while the next cycle (sequence+1) switches level natively instead of
    // loading a CHSV. transitionState: idle|announced|draining|preparing|switching|loaded|carried or a
    // refusal; transitions counts carried arrivals.
    bool transitioning=false,transitionCycle=false;
    uint32_t worldHere=0,worldPeer=0,worldsElsewhere=0,worldRepairs=0;   // real_level.h: the level each game is really in
    const char* transitionState="idle";
    char transitionLevel[64]{};              // the destination's native name ("Production\TECH_Hub")
    const char* transitionTarget="";         // its manifest level id ("TECH_HUB")
    uint32_t transitions=0,transitionFromSequence=0,transitionFromGeneration=0;
    uint32_t transitionDrainMs=0,transitionSwitchMs=0,transitionTotalMs=0;
    uint32_t transitionAnnounces=0,transitionReceived=0,transitionRejected=0;
    // Carried by image ([net] level_transition = image): transitionMode "carry"|"image" of the last
    // transition; transitionImageWait while the client, re-armed with a new nonce, waits for the host's
    // fresh image of the new level (Session keeps its level-exit guard connected meanwhile);
    // imageCarries counts transitions completed by image (also counted in `transitions`).
    // A client's own level exit, asked of the host (tw Request): on the host the last one received (a new serial each).
    uint32_t transitionRequests=0,transitionRequestExit=0;
    char transitionRequestLevel[64]{};
    const char* transitionMode="carry";
    bool transitionImageWait=false,transitionSwap=false;
    bool transitionReload=false;   // the host loads its last save (LoadChannelReloadBegin): from the drain until the client plays
    uint32_t swapRequests=0;
    uint32_t imageCarries=0;
    uint32_t lateCompares=0,lateDiffers=0;    // ... both compared once more after some seconds of play, clocks and the like left out
    uint32_t oneLoads=0,oneLoadFallbacks=0;   // [net] level_transition = state: changes that took one load, and those that went on by image
    // [net] level_state = shadow (net/level_state.h): off, waiting_for_the_switch, sent, received, same, different,
    // compared_without_the_hosts_state; the last comparison's differences (script variables, rows of the pool, NPCs).
    const char* shadowState="off";
    uint32_t shadowTable=0,shadowPool=0,shadowPeople=0,shadowCompares=0;
    // Host keeps its running world (load_wire HostStays; game/fresh_checkpoint.h):
    // the image served is a fresh serialization of the host's live world and only
    // the client loads. `admissions` counts host-stays barriers opened by this
    // process (the barrier sequence); fresh* describe the last image built.
    bool hostStays=false;
    const char* joinImage="file"; // file | fresh
    uint32_t admissions=0,freshBuilds=0,freshFailures=0,freshGeneration=0,freshBuildMs=0;
    const char* freshState="idle";
    // The joining client's arrival point (load_wire JoinArrival, game/join_arrival.h):
    // barrier frames the host sent with one, and the client received with one.
    uint32_t arrivalsSent=0,arrivalsReceived=0;
    // [net] arrival_spread: this barrier both load and the client stands beside the host
    // (load_wire Spread; the host's point after its own load, as a joining client's).
    bool spread=false;
    // A host keeping its world retires a failed peer instead of ending its own
    // session (client death, crash, disconnect, any peer-scoped failure): the
    // copy is retired natively, then the barrier re-arms for a new client while
    // the host plays on. `suspended` while the copy retires; `rearms` counts
    // the returns to waiting_for_matching_peer. The peer itself was told Abort.
    bool suspended=false;
    // A drain under way whose holders are timed (net/drain_policy.h, Session::TickDrain); drainHold: nothing native is busy, this is missing.
    bool draining=false;const char* drainHold="";
    bool grabHolds=false;            // the level change is put off: something still holds the partner's copy in a grab (LoadChannelDrainAbandon)
    bool changing=false;             // a change of level (clothes, game over) is under way, from its announcement to the arrival
    uint32_t aloneChanges=0;         // level changes that went on without the other game (ChangeGoesOn)
    uint32_t suspensions=0,rearms=0,suspendedMs=0;
    const char* suspendReason="";
    const char* suspendBlocker="";   // host: what still keeps the last partner's copy (Session)
    // Host: the engine does not let go of the last partner's body; the host's next level or save load clears it (joinable_policy.h).
    // Never for good, and never a reason to start the game again.
    bool needsLoad=false;
    uint32_t retries=0;              // client: attempts to get in since the last time it did (LoadChannelRetry)
    const char* retryReason="";
    uint32_t versionDiffersAt=0;     // host: a friend with another version of the mod asked last
    uint32_t titleRefusedAt=0;       // host: the main menu was asked for and not entered, the partner's copy never went
    unsigned comeBacks=0;            // client: times it came back into the host's world after having played (LoadChannelComeBack)
    const char* comeBackReason="";
    bool playedTogether=false;       // client: gameplay was admitted in this cycle: its end is no failed attempt any more
    uint32_t hostBusyAt=0,hostBusyWhy=0;   // client: the host said so (load_wire Busy)
    // Host: a mission's opening keeps the friend out (net/opening_policy.h), since when it asked; what became of the
    // opening's own save (loaded by this host alone: "none", "wanted", "loading", "loaded", "failed").
    const char* opening="none";const char* openingLoad="none";
    uint32_t openingAskedAt=0,openingHeld=0;
};
// Opt-in two-player TECH_COMMS session. Host starts automatically when the
// admitted client presents an identical locally verified build/save identity.
// A client with the same build but a different or no supported CHSV01 first
// receives the host's checkpoint (memory only); its native CHSV01 load then
// reads those bytes and the barrier continues with identical identities.
const char* LoadChannelEnable(bool enabled);
const char* LoadChannelStart();
void LoadChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,
    bool nativeOwnersIdle,bool nativeRestartRequired);
bool LoadChannelReceive(uint64_t sender,const uint8_t* bytes,unsigned size);
void LoadChannelRemove(uint64_t peer);
// Host only: the load channel suspended its peer (LoadChannelSnapshot::suspended).
bool LoadChannelPeerSuspended();
// Session: the admitted peer's copy died. Unless [net] death_rejoin, a host
// then ends the session on both as in 0.9.6 instead of suspending the peer.
void LoadChannelNotePeerDeath();
void LoadChannelNoteLocalDeath();
// Host, every tick while suspended: what keeps the copy, and whether only a load of the host's can remove it.
void LoadChannelNoteRetirement(const char* blocker,bool needsLoad);
// The last copy was abandoned (FullPlayerCopyStartOver): nothing of its catalogs is reserved or owed any more.
void LoadChannelCopyStartedOver();
// Client, its admission failed: the same process asks the host again. The copy and every channel retire as for a change of clothes, a new
// nonce waits for the host's fresh image of its world and loads it here. False: not possible (a host, already six times), the caller fails.
bool LoadChannelRetry(const char* reason);
// Client that has played with the host ([net] friend_comes_back): the same, for whatever ended the session; every Abort goes through it.
bool LoadChannelComeBack(const char* reason);
// Client: the partner's copy could not be put away and stays behind in the world that the host's image replaces; its state is no fault of the next attempt.
bool LoadChannelLeavesCopy();
void LoadChannelNoteAdmitted();
// Host: a friend asked within the last seconds and is not in yet: what it waits for ("" when nobody waits).
const char* LoadChannelFriendWaitsFor();
// The host's own load of a save has to wait for the partner's copy to go (game/own_load.h).
bool LoadChannelHoldsOwnLoad();
// Retire an admitted session after an unrecoverable native consumer failure.
// A host that keeps its world retires only the peer (see `suspended`).
// The ordinary reliable load Abort tells the other peer to stop gameplay.
// Tick retries a failed transport enqueue for five seconds, using the exact
// frozen admitted packet and without reopening native load/application.
void LoadChannelAbort(const char* reason);
// Deliberate end of an admitted session (a level exit while connected): like
// Abort, but the reliable Conclude tells the peer the session ended on purpose,
// and both endpoints report `concluded`, which disables the automatic relaunch
// (core/relaunch_model.h). Returns false when nothing admitted could conclude.
// Called with the peer and the reason before an Abort goes out (nullptr: nothing is told).
void LoadChannelSetStoppingNote(void (*note)(uint64_t peer,const char* reason));
// A host whose barrier failed for good while its own game goes on: back to waiting for a partner, as after any lost one.
bool LoadChannelHostKeep();
const char* LoadChannelTwinOneLoad(const char* fault);   // twin only, friend: "differs" or "lost": the next one-load change goes on by image
void LoadChannelTwinFail();   // twin only: the barrier fails for good, with a reason no host suspends its peer for
bool LoadChannelConclude(const char* reason);
bool LoadChannelLeave(const char* reason);   // friend: it goes to the main menu by its own hand; it does not come back, the host waits for whoever comes
// Host, [net] level_transition = carry: the held SwitchLevel's destination (the native level name its
// level manager entry carries). Begins a carried transition when this admitted session is Playing and
// the destination is a registered session level this install accepts; otherwise returns false with
// the refusal in `why`, and the caller ends the session as a level exit (Conclude).
// image ([net] level_transition = image): after the drain only this host switches and the client
// loads a fresh image of its new world (needs [net] join_image = auto; otherwise carried as carry).
// state ([net] level_transition = state): one load for both where the level is known to come out alike (net/level_state.h
// OneLoadLevel, [net] one_load_levels), else by image.
// Host: the same exit while the friend is still on its way in (that attempt is over, it gets the next level's image). False: not possible.
bool LoadChannelTransitionAlone(const char* nativeName);
// Something of the partner's copy never ends: the change leaves it behind with the world. False: this drain keeps its world (clothes).
bool LoadChannelDrainAbandon(const char* what);
bool LoadChannelTransitionBegin(const char* nativeName,const char** why=nullptr,bool image=false,bool state=false);
// Friend, one load: its own script's dice wait for the host's from its load on (game/beat_relay.h BeatRelayHoldDice).
bool LoadChannelHoldsDice(bool hostDecides);
// The level replaces a player inside the level (clothes, space suits; game/player_swap.h). Host: retire the copy on both,
// run the held replacement, serve a fresh image of the same level. Client: ask the host for that cycle (swapRequests).
bool LoadChannelSwapBegin(const char** why=nullptr);
void LoadChannelSwapRequest();
// Host, its own load of a save is held (game/own_load.h) and it is a game over ([net] host_death_rejoin): retire the copy on both,
// run that load, serve a fresh image of the loaded world. The client's game stays, waits and joins beside the host.
bool LoadChannelReloadBegin(const char** why=nullptr);
bool LoadChannelPeerJoining();   // host: a client's fresh image is being made or sent
// Client: its own player took a level exit to nativeName (by the SwitchLevel instance `exit`): ask the host to take it, every second
// until the host's announce. The host's Session reads transitionRequests.
void LoadChannelTransitionRequest(const char* nativeName,uint32_t exit);
void LoadChannelReset();
// Deliberate local stop: sends the reliable Abort to an admitted peer (if any),
// then resets like LoadChannelReset().
void LoadChannelStop();
bool LoadChannelGameplayReady();
LoadChannelSnapshot LoadChannelRead();
std::string LevelStateJson();   // the shadow run (net/level_state.h)
// Client: what its screen and its own world are to do on the way into the host's world (net/arrival_cover.h). admitted: the session
// plays (the partner's body is there).
arrival_cover::Want LoadChannelArrival(bool admitted);
// Explicit local client/host-packet ingress. The native loader/readiness and
// production parser/state machine remain real. No Steam traffic or gameplay
// admission is produced. Stop cannot undo an already committed native load.
const char* LoadChannelReplayStart();
const char* LoadChannelReplayStop();
void LoadChannelLocalTick(bool nativeOwnersIdle,bool nativeRestartRequired,bool networkActive=false);
}
