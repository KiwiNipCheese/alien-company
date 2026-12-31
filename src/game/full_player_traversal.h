#pragma once
#include "game/full_player_input.h"
#include <cstdint>
#include <string>

// The other player's ladders, mantles and floor vents on its copy.
//
// Every authored traversal plays CMD_PlayAnimation leaves (entity interface E34960,
// started through 14B210) bound to VariableThePlayer: on the other PC the copy only
// followed the root. Source: the hiding module's sole 14B210 hook reports every
// command started on the local player; one under a catalogued traversal instance
// becomes the State's TraversalCue (catalog index, leaf, the leaf's Marker world
// matrix read with 4C2900 at that start, a serial). Receiver, CATHODE frame pass:
// a private instance (private_hiding_graph lease, owned by the local player) of the
// instance's composite at the origin; the leaf's Marker is set to the sent matrix
// (4BC500) and only that CMD_PlayAnimation is started on the copy, with the copy's
// private identity as actor (5236A0 -> 526FF0 -> 130720), exactly as the hiding
// receiver starts Hiding_logic's intro/Idle/outro. Every output of the private
// graph is dropped (4BE0D0, the hiding module's PrivateOutput hook): its
// 1st_person_animated camera, its loop counters and its TriggerBindCharacter
// (VariableThePlayer = the receiver's own player) never run.
//
// Every other authored animation the player is given (keypads, the hacking tool, save terminals, levers, rewire boxes,
// story pickups: game/world_animation.h) is a World cue: the script pair of the level's own CMD_PlayAnimation. The
// receiver starts that same entity of its level on the copy, with the outputs of it dropped, and stops it at the
// WorldEnd cue. Most levels give the copy no script identity an actor handle could name, so the command is started for
// the receiver's own player and 4B48C0 (actor handle -> the body's command processor; its only user on this path is
// 130280) answers with the copy's while it runs. Ladders use the same redirection there.
namespace aimp {
void FullPlayerTraversalInstall(uintptr_t base);   // 4B48C0 and 256BE0 hooks; with the hiding module's hooks
// Hiding module's 14B210 hook, CATHODE held, before the original start runs.
void FullPlayerTraversalSourceStarted(uintptr_t base,uintptr_t entity,uintptr_t boundBody);
// CaptureSource (input thread): the newest cue, zero before the first traversal.
full_player_input::TraversalCue FullPlayerTraversalSourceCue();
// Hiding module's 4BE0D0 hook: true drops an output of the private traversal graph.
bool FullPlayerTraversalPrivateOutput(uintptr_t entity);
// The same hook, every output that is not dropped: a prompt this machine's own player pressed.
void FullPlayerTraversalOutput(uintptr_t entity, uint32_t key);
// CATHODE frame pass (door_trace.cpp ProcessTriggers, deferred phases).
void FullPlayerTraversalPhase(uintptr_t base,void* manager,unsigned mode);
// For another module's CMD_PlayAnimation on the copy (the hiding commands), the same contract: never this machine's own player. CopyActor: the
// actor to name and the copy's processor (nullptr: found, else what is missing; release the actor yourself). Begin false: skip it. CATHODE held.
struct FullPlayerNativeContext;
const char* FullPlayerTraversalCopyActor(const FullPlayerNativeContext& copy, uintptr_t& actor, uintptr_t& processor);
void FullPlayerTraversalCopyPrepare(uintptr_t processor, uintptr_t& command, uintptr_t& trigger);   // its authored properties alone, before a load
bool FullPlayerTraversalCopyBegin(const FullPlayerNativeContext& copy, uintptr_t processor, uintptr_t& command, uintptr_t& trigger);
void FullPlayerTraversalCopyStop(uintptr_t processor, uintptr_t& command, uintptr_t& trigger);
// This thread is starting an animation on the copy (the 14B210 hook must not take it for the local player's own).
bool FullPlayerTraversalStartingCopy();
// The device's animation that the partner's use already started here (device_stages.h kOpenings): its beat does not start it again.
bool FullPlayerTraversalOpenedHere(uint32_t leaf, uint32_t parent);
// A scene that runs here for its other tracks (device_stages.h kSceneOf) starts its own animation on the copy: dropped, the copy plays it already.
// A step of a relayed press that waits for the partner's hand (device_stages.h kLateSteps): true: it runs later.
bool FullPlayerTraversalStepLater(uint32_t leaf, uint32_t parent, uint32_t pin);
bool FullPlayerTraversalDropsSceneStart(uint32_t leaf, uintptr_t body);
// 530640 hook (alien_replica_owner.cpp), any thread: true drops an event the copy's request posts to a command this machine's own player
// has started meanwhile (world_animation.h TakenCommand).
bool FullPlayerTraversalDropsEvent(const uint32_t* receiver,uint32_t type);
// Any thread: its owner's animation `serial` cannot play on the copy here (this machine's own player is in the same one): the copy may follow it.
bool FullPlayerTraversalCannotShow(uint16_t serial);
void FullPlayerTraversalRetire();    // the partner left: whatever still plays on its copy is stopped
void FullPlayerTraversalForget(bool newWorld);   // game/partner_leftovers.h: a graph that failed for good is left where it is
bool FullPlayerTraversalRetired();   // no command or private graph of a copy is alive or being retired
// 4BE0D0 hook, first of all: an output of an animation node that plays on the copy here. Dropped.
// key: which output it is (the last ones of a tool that left the copy end its tail, world_animation.h PropTail).
bool FullPlayerTraversalMuted(uintptr_t entity, uint32_t key = 0);
// A VariableThePlayer of a device whose tool is being put into (or taken from) the copy's hand: answers the copy's body.
bool FullPlayerTraversalPropPlayer(uintptr_t entity, uintptr_t& body);
uintptr_t FullPlayerTraversalPropInHand();      // that tool's entity while the copy has it, 0: none. Script section only (copy_item_look.h)
const char* FullPlayerTraversalTwinCommand(const std::string& command);
// The trap of a ceiling vent (vent_ambush.h), CATHODE section held, frame pass. Take: this machine's own player plays the vent's own command for its victim,
// as the level's script would start it (nullptr: started). Taken: it still does; end: the rest of it is ended. The caller drops the command's outputs.
const char* FullPlayerTraversalTake(void* manager, uint32_t leaf, uint32_t parent);
bool FullPlayerTraversalTaken(bool end);
// The own player plays that command without a start of its own that 14B210 would report (the Alien's brain gave it): told to the partner's machine.
void FullPlayerTraversalTell(uint32_t leaf, uint32_t parent);
// Starts a CMD_PlayAnimation of the level on any character of this world, as its script would (frame trigger phase, CATHODE section held; npc_held.h).
const char* FullPlayerTraversalStartOn(void* manager, uintptr_t body, uint32_t leaf, uint32_t parent);
// Where the save stations of this level stand (CATHODE section held): the prompts of the level's device table that lie in one. The count.
unsigned FullPlayerTraversalStations(void* manager, float (*out)[3], unsigned capacity);
std::string FullPlayerTraversalJson();
}
