#pragma once
#include "game/npc_position_native.h"
#include "net/npc_paired_wire.h"
#include <string>
namespace aimp {
void NpcPairedNativeObserveRoster(const NpcPositionActor*,unsigned count,bool authoritativeHost);
void NpcPairedNativeObserveAlien(const NpcPositionActor*,bool authoritativeHost);
// Generic rows: open (optional) receives the journaled open state of the
// captured action when the capture is its End (net/npc_paired_journal.h).
bool NpcPairedNativeCapture(const NpcPositionActor&,npc_paired::Event&,npc_paired::Event* open=nullptr);
// Alien source transitions are immutable until the channel pins them. Reads
// accept the original actor identity after native despawn; they never rebind it.
void NpcPairedNativeCaptured(const NpcPositionActor&,uint64_t actionRevision,uint32_t eventSequence);
bool NpcPairedNativeSourceFailed(const NpcPositionActor&);
// Fresh offline source enrollment after native ordinary-owner quiescence.
// Discards only proved completed history for this exact actor; never performs
// native cleanup or clears an active, failed or in-flight source action.
bool NpcPairedNativeEnrollSourceAlien(const NpcPositionActor&);
void NpcPairedNativeClearSourceAlien();
void NpcPairedNativeSourceDeath(uintptr_t body,uint32_t id,uint32_t generation);
void NpcPairedNativeSourceStarted(uintptr_t body,uint32_t beganAt);
bool NpcPairedNativeSubmit(const NpcPositionActor&,const npc_position::Epoch&,const npc_paired::Event&,uint32_t receivedAt);
bool NpcPairedNativeSubmitMash(const NpcPositionActor&,const npc_position::Epoch&,uint64_t actionRevision,uint32_t mashRevision,uint32_t receivedAt);
bool NpcPairedNativeRead(const NpcPositionActor&,npc_paired::Event& applied,uint32_t& mashApplied);
bool NpcPairedNativeReadMash(const NpcPositionActor&,npc_paired::Event&,uint32_t& mashRevision);
// Friend: the host's Joe strangles in this encounter (npc_paired_window.h).
void NpcPairedNativeWindow(const NpcPositionActor&,const npc_position::Epoch&,uint64_t actionRevision);
void NpcPairedNativeAckMash(const NpcPositionActor&,uint64_t actionRevision,uint32_t mashRevision);
// Existing before-request-list phase, after the movement owner's commit/cancel.
// Twin only: twin-paired-forget:<1|2>: this replica side loses its record of the next attached grab; 2: and never ends what is left of it.
// 3: it begins no grab at all until twin-paired-forget:0 (the host must let its copy go by itself).
// 4 (host): each grab of a Joe is broken off 0.3 s after its start, before it holds anybody, until twin-paired-forget:0.
// 8 (friend): the entry animations of each grab are through late here, at 4.1 s (net/npc_paired_window.h).
// 9: a grab that is left (its world or session ends) is ended by nothing but the forced end; 10: not by that either for the first 17 s.
// 11 (friend): each grab of its own player is refused at once, as in a vent, until twin-paired-forget:0 (net/grab_shown.h; with 3 nothing is said at all).
// 12 (host): the friend counts as one in a vent (fair_grab.h FriendOutOfReachInVent).
// 5 (host): it says nothing more about a grab of the friend 1 s after the hold.
// 6 (host): each grab of the Alien takes another variant right after its start, as retail's 262670 may do. 7: the same, and the host loses sight of the
// grab over it (0.10.19): its End must reach the friend all the same.
const char* NpcPairedNativeForget(int mode);
// Ends the grab whose victim `body` is, without an encounter (game/spectate.cpp LeftKill): both halves are interrupted, `force`: idle in the attacker's place.
// CATHODE section held. False: it is in none.
bool NpcPairedNativeEndOwnDying(uintptr_t body,bool force);      // spectate.cpp ownDying: true while there is such a reaction to end
bool NpcPairedNativeEndLeftKill(uintptr_t body,bool force);
// An encounter of ours holds this victim, and will end its grab. A Joe's finishing kill of the host (descriptor kind 2) has none.
bool NpcPairedNativeHolds(uintptr_t body);
// Ends the reaction to a deadly blow on a living body; `force`: idle in its place. CATHODE section held. False: it is in none.
bool NpcPairedNativeEndDeathReaction(uintptr_t body,bool force);
// Twin only: starts it, as the engine does for a blow that kills (378D00).
bool NpcPairedNativeStartDeathReaction(uintptr_t body);
void NpcPairedNativeTick(uintptr_t actor);
bool NpcPairedNativeOwned(const NpcPositionActor&,uint64_t actionRevision=0);
// Client: the host's Alien grabbed this exact local player and the replica's
// native begin (or its victim attach) has not happened yet, within the lane's
// own begin/attach windows. A lethal host HP for this player waits for it, so
// the grab plays before the death (natively the kill is inside the grab).
bool NpcPairedNativeVictimBeginPending(uintptr_t body);
// Host twin lever (alien_kill, agent command alien-grab-remote): begin this
// host Alien's own grab of the client's copy through retail 2DC310, with the
// first selector entry its selector matched to the copy (flags +20+i*10 bit 4:
// class, stance, direction) as the forced index, exactly as the client's
// replica Begin forces the host's index, then the attack node's own follow-up
// (317D90 -> 313030 type5 request), handed to the host row, which releases it
// when the pair ends. Not the Alien's decision: its tree never reaches
// ATTACK_MOTIVATION for the copy. nullptr when begun, else the refusal.
const char* NpcPairedNativeHostAlienGrab(uintptr_t alien);
bool NpcPairedNativeAvailable();
bool NpcPairedNativeAlienAvailable();
// Installs the scoped director attack-permission gate (retail 2D4410) used by a
// replica attacker of a host-authorized encounter. Idempotent.
void NpcPairedNativeInstall();
bool NpcPairedNativeBusy();
// Which side keeps NpcPairedNativeBusy true (diagnostics).
const char* NpcPairedNativeBusyReason();
bool NpcPairedNativeQuiescent();
// First terminal failure per exact action. Retained across row cleanup until
// the channel consumes it and publishes an authoritative abort/revocation.
bool NpcPairedNativeTakeFault(npc_paired::Event&);
bool NpcPairedNativeTakeFaultAlien(npc_paired::Event&);
// Friend: the host's hit event for this Joe. counted: it is the host's version of a blow of this machine's own player (npc_stagger_preview.h).
// Caught: its Joe caught that blow instead (B20).
enum class NpcBlowWord:uint8_t{Hosts,Counted,Caught};
// Host: does this Joe catch the swing that `player`, the friend's copy, begins at it now? Retail's own question (2E5A90), as its swing asks it. CATHODE thread.
// TooFar: it would answer with its counter-blow, which begins from 1.45 m on and is not begun against the friend: the swing lands.
enum class NpcCatch:uint8_t{No,Yes,TooFar};
NpcCatch NpcPairedNativeCatches(uintptr_t joe,uintptr_t player);
void NpcPairedNativeHostStruck(uint32_t leaf,uint32_t parent,NpcBlowWord word);
// Host: the friend's game holds this encounter's victim now (its Applied arrived). One that is not shown in time is let go (npc_paired_native.cpp UnseenMs).
void NpcPairedNativeShown(const entity_path::Path&,uint64_t encounter);
// encounter: the one that failed or was aborted (0: whatever the row holds). A host does not send that native grab again (net/npc_paired_given_up.h).
void NpcPairedNativeRemove(const entity_path::Path&,uint64_t encounter=0);
// After Remove, true only when no row/callback/retained pair remains for path.
bool NpcPairedNativeRetireReady(const NpcPositionActor&);
// An exact idle host observer may remain enrolled. This does not authorize
// receiver teardown or discard paired-action history/callbacks.
bool NpcPairedNativeSourceQuiet(const NpcPositionActor&);
void NpcPairedNativeClear();
void NpcPairedNativeClearAndroid();
void NpcPairedNativeClearAlien();
std::string NpcPairedNativeJson();
// Extend existing hooks; never install competing hooks at these functions.
bool NpcPairedNativeSelect(uintptr_t selector,uintptr_t victim,uintptr_t callerRva,uint32_t kind,uint32_t direction,uint32_t& selected);
bool NpcPairedNativeSelectAlien(uintptr_t selector,uintptr_t victim,uintptr_t callerRva,uint32_t kind,uint32_t direction,uint32_t& selected);
void NpcPairedNativeAlienCompletion(uintptr_t victimAction,uint8_t serial);
uint64_t NpcPairedNativeAlienTerminalBegin(uintptr_t action,uint8_t serial,bool attacker);
void NpcPairedNativeAlienTerminalEnd(uint64_t token,uintptr_t action,uint8_t serial,bool attacker);
// False suppresses only an admitted client-local grapple's ordinary producer;
// its observed bit0 input is sent to the authority instead of advancing locally.
bool NpcPairedNativeProducer(uintptr_t actor,uintptr_t callerRva);
}
