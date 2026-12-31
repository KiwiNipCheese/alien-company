#pragma once
#include "game/player_hiding_state.h"
#include "game/private_hiding_graph.h"
#include <string>
namespace aimp {
struct FullPlayerNativeContext;
struct PlayerHidingNativeSnapshot {
    bool installed=false,armed=false,pending=false,active=false,failed=false,retiring=false;
    bool graphRetained=false,callbackDrained=true,terminalRetired=false;
    private_hiding_graph::Snapshot graphRetirement;
    uint64_t peer=0,epoch=0;
    uint32_t generation=0,received=0,applied=0,sourceRevision=0,sourceObservedMs=0,actorId=0;
    uint32_t nativeStarted=0,nativeForced=0,nativeStopped=0,flagsApplied=0,searches=0,fallbacks=0;
    const char* reason="unavailable";
};
void PlayerHidingNativeInstall();
bool PlayerHidingNativeArm(uint64_t peer,uint64_t peerEpoch,uint32_t generation);
bool PlayerHidingNativeSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const PlayerHidingState&,uint32_t admittedAt);
// windowMs: the channel's admission window for the heartbeat (the peer's
// movement lease, net/frame_window.h); admittedAt must still lie inside it.
bool PlayerHidingNativeHeartbeat(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision,uint32_t admittedAt,uint32_t windowMs=250);
// The native phase owns graph construction, command start/cancel, and readback.
void PlayerHidingNativePhase(uintptr_t base,void* manager,unsigned mode);
// Exact fresh receiver lease; does not refresh any source/input clock.
bool PlayerHidingNativeCurrent(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision);
bool PlayerHidingNativeNearest(uintptr_t body,float out[3]);
uint8_t PlayerHidingNativeOwnSpot();   // 1 + the catalogue number of the place this machine's own player hides in; 0: outside or not known
// Exact private graph membership survives revocation; victim zero prevents a
// retired VariableThePlayer lookup from falling back to the observing player.
bool FullPlayerHidingOwnedVariable(uintptr_t entity,FullPlayerNativeContext& owner,uintptr_t& victim);
// Native hiding-kill handoff. All pointers stay within the native adapter.
bool PlayerHidingNativeKillSource(uintptr_t entity,PlayerHidingState&,uintptr_t& victim,bool& remote);
bool PlayerHidingNativeOwnUnlisted(uintptr_t entity);
bool PlayerHidingNativeKillReceiver(const PlayerHidingState&,bool remote,uintptr_t& victim);
bool PlayerHidingNativeKillSuspend(uintptr_t victim,const PlayerHidingState&);
bool PlayerHidingNativeKillRetired(uintptr_t victim,bool dead,bool brokenOff=false);   // brokenOff: not played to its end; its victim can still be inside
// Client side of a replicated pull-out (hiding_kill::PulloutVariant) of the local hider `victim`: its own
// cupboard branch (the shared Hiding_logic the native enter started) runs the retail drag-out's own
// steps. Begin: DisableActionMaps (TriggerSimple A4B4F843 "triggered", as NPC_SetAlertness_1 fires it).
// Reset, before PlayerHidingNativeKillRetired: GetOut (LogicDelay 5FF13FBA trigger: Reset, Stop_camera,
// GetOutEvent_ResetsOwningLocker), the authored clean-up of a hider who left the cupboard.
// The drag-out's own look, as the hiding graph gives it at its start (the private kill graph's links never run): the cupboard's door is torn
// open here, and the copy (`remote`) is shown. variant: hiding_kill's. Nothing here can fail the kill.
void PlayerHidingNativeDragged(void* manager,uintptr_t victim,const PlayerHidingState&,uint8_t variant,bool remote);
bool PlayerHidingNativePulloutBegin(uintptr_t victim);
bool PlayerHidingNativePulloutReset(uintptr_t victim,uintptr_t branchHandle=0);
bool PlayerHidingNativePrivateEntity(uintptr_t entity);
bool PlayerHidingNativeKillVolume(uintptr_t& graph,uintptr_t& branch,PlayerHidingState&,uintptr_t& victim);
void PlayerHidingNativeClear();
// A failed half starts again inside the session (net/feature_recovery.h): Restart drops what the copy holds (its command, its
// concealment, its input hold) and keeps the private graph and the copy's identity; once RestartReady, Arm takes it up again.
void PlayerHidingNativeRestart();
bool PlayerHidingNativeRestartReady();
// While gameplay is admitted a failure here takes down hiding alone, never the copy's input.
void PlayerHidingNativeSetRecoverable(bool recoverable);
void PlayerHidingNativeTwinFail();
bool PlayerHidingNativeTwinUnrepaired();             // twin only: the control
bool PlayerHidingNativeTwinStartLate();              // twin only: the start of a drag-out waits 100 ms on the friend's machine
const char* PlayerHidingNativeTwinDrag(int how);   // twin only: the order of "he is out" and the end of a drag-out (hiding_drag.h)
void PlayerHidingNativeLetGo(const char* why);   // the copy sits in a cupboard its owner has left: this feature starts again by itself
bool PlayerHidingNativeRetireReady();
bool PlayerHidingNativeForget();   // game/partner_leftovers.h: the graph is abandoned where it is; false: a native command call runs, or it is in use
// The receiver graph waits only for the dead copy's own destroy (see the kill's).
bool PlayerHidingNativeAwaitsCopyRelease();
PlayerHidingNativeSnapshot PlayerHidingNativeRead();
// Source capture is independent of remote ownership for native local recording.
bool PlayerHidingNativeSourceBegin(uint32_t generation);
void PlayerHidingNativeSourceEnd();
// A source begun while the local player hides sent the protocol baseline (Outside);
// once the peer acknowledged it, publish the remembered enter/idle. True when published.
bool PlayerHidingNativeSourceRestore();
unsigned PlayerHidingNativeDrain(PlayerHidingState* out,unsigned capacity,bool& overflow);
bool PlayerHidingNativeSourceCurrent(PlayerHidingState& out,uint32_t* observedMs=nullptr);
// Atomically close source capture and take its final journal/current state.
// A recorder may seal only a fresh Outside result from this same native fence.
bool PlayerHidingNativeSourceFinish(PlayerHidingState* out,unsigned capacity,unsigned& count,PlayerHidingState& current);
// Client side of the locker-search QTE relay (net/hiding_search_wire.h): the
// host's Alien searches this player's cupboard. Searching (once per serial):
// the own branch's StartedLockerSearch fires with `searcher` (the replica Alien;
// 0 = unbound) and the authored breath-hold QTE runs on this pad. Ended: its
// EndOfSearchJob (2 s -> SafeToStartBreathing). Queued here, applied in the
// native phase. Read: what this player's own graph decided (Verdict values).
struct PlayerHidingSearchRelaySnapshot {
    uint32_t serial=0,receivedMs=0,startedMs=0,qteMs=0,safeMs=0,endMs=0,verdictMs=0,pressedMs=0,releasedMs=0;
    uint8_t verdict=0;bool begun=false,ended=false,boundSearcher=false,responder=false;
    uint32_t relayed=0,refused=0,localEnds=0;const char* reason="idle";
};
void PlayerHidingNativeSearchRelay(uint32_t serial,bool ended,uintptr_t searcher);
PlayerHidingSearchRelaySnapshot PlayerHidingNativeSearchRelayRead();
// The local player's own native locker search (an Alien this game simulates
// searched the local player's cupboard: its branch's StartedLockerSearch fired
// without a relay), and what its own breath-hold QTE decided (Verdict values).
// searcher: the searching Alien's character id. Twin evidence and responder.
struct PlayerHidingLocalSearchSnapshot {
    uint32_t searches=0,revision=0,searchMs=0,qteMs=0,safeMs=0,verdictMs=0,pressedMs=0,releasedMs=0,searcher=0;
    uint8_t verdict=0;int flare=-1;  // the own Combi flare: 0 allowed, 1 suspended (the 1-in-4 draw), -1 not hidden
};
PlayerHidingLocalSearchSnapshot PlayerHidingNativeLocalSearchRead();
// Twin testbed status (read-only): stance and concealment readback of the
// local player and the remote copy (crouch 2AF, low 2B0/2B4, invisible 2D9,
// hiding flags 423C), source/receiver hiding phases and, in a twin process,
// the authored hiding spots nearest to the local player. JSON object.
std::string PlayerHidingStanceJson();
// For the log: level, spot or "no catalogue match", kind and position. `own`: this machine's own player (its last lookup is known).
std::string PlayerHidingPlace(const PlayerHidingState& state,bool own);
}
