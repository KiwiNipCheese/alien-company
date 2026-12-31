#pragma once
#include "net/own_acts_policy.h"
#include <cstdint>
#include <string>

// What a player's own game did, told to the other one as it was (net/own_acts_wire.h OAC1: the friend's own screen decides).
//   Throws  ([net] friend_throws)     the partner's copy throws with its owner's start, speed and burn time, once for every throw of its owner, also
//           when its own hand never does (full_player_thrown.cpp CreateThrow/CreatePlace, own_acts_policy.h Throws). Where the owner's item went off or
//           draws the NPCs is where this one does (full_player_explosion.cpp Start, suspicious_items.cpp Notify). Both ways, each game decides for itself.
//   Shots   ([net] friend_shot_noise, host)   a shot of the friend its copy does not fire is heard all the same (npc_hearing.cpp).
//   Hidden  ([net] friend_hidden_bit)  copy_hidden.h; here only what decides whether this player's own sample must go on from inside.
//   Cover   a bullet that struck this player: was a wall between, on this screen? One log line, nothing else.
namespace aimp {
// Session thread, while gameplay is open; packet ingress; every end of a session.
void OwnActsTick(uint64_t authority, const uint64_t* admitted, unsigned count);
bool OwnActsReceive(uint64_t sender, const uint8_t* data, unsigned size);
void OwnActsReset();
// 52CE20, the frame's own pass (door_trace.cpp).
void OwnActsPhase(uintptr_t base, void* manager, unsigned mode);

// full_player_thrown.cpp, script section held. The own player's: a number for the next throw, and what left the hand.
uint32_t OwnActsSerial();
void OwnActsThrew(uint32_t serial, uint32_t item, own_acts_wire::Way way, const float matrix[12], const float velocity[3], float remaining);
bool OwnActsFollows();                                                 // the partner tells its throws and this game follows them
own_acts::Throws::Hand OwnActsHand(uint32_t item, own_acts_wire::Act& out);
void OwnActsHandFailed(uint32_t serial);
bool OwnActsTwinNoHand();                                              // twin only: the copy's hand gets nothing out
float OwnActsTwinShift();                                              // twin only: the copy's own throw starts this many metres beside

// The own item went off / draws NPCs here. The partner's: where its owner saw that; false: not told (yet).
void OwnActsWentOff(uint32_t serial, uint32_t ammo, const float at[3]);
bool OwnActsBlastPlace(uint32_t serial, uint32_t ammo, float at[3]);
void OwnActsRests(uint32_t serial, const float at[3]);
bool OwnActsRestPlace(uint32_t serial, float at[3]);

// npc_hearing.cpp: the noise of a gunshot is about to be published. False: not this one (it was heard already).
bool OwnActsShotHeard(bool copy, uint32_t slot, float loudness, const float at[3]);

// full_player_ownership.cpp Struck: an NPC's bullet struck the own player.
void OwnActsStruck(uintptr_t shooter, uintptr_t body, uint32_t shooterId, uint32_t ammo);

const char* OwnActsTwinCommand(const std::string& command);            // twin-own-acts:<nohand|shift|mute>:<n>
std::string OwnActsJson();
}
