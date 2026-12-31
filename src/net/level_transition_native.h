#pragma once
// The native and registry side of a carried level transition, behind one seam so the load channel's
// transition cycle runs against doubles offline (tools/test_load_channel.cpp). Production:
// src/net/level_transition_native.cpp (level_registry, checkpoint_identity, session_guards).
#include "game/level_manifest.h"
#include "net/level_state.h"
#include "net/load_wire.h"
#include "net/opening_policy.h"
#include <string>

namespace aimp::level_transition_native {
// The destination named by the host's level manager entry ("Production\TECH_Hub"): a registered
// session level other than the active one, whose installed archive this endpoint accepts. Fills
// `target` and the transition identity (CheckpointTransitionIdentityRead). "verified" or a refusal.
const char* Target(const char* nativeName,const level_manifest::Manifest*& target,load_wire::Identity& next);
// Make `target` the active level (game/active_level.h). Only while every channel is retired.
bool Activate(const level_manifest::Manifest& target);
// The level this game is in (a swap of the player inside it, game/player_swap.h): its native name, entry and identity.
const char* Current(char (&nativeName)[64],const level_manifest::Manifest*& target,load_wire::Identity& next);
// The level of the world this game has loaded, as its own level manager has it (not the plan): the registered level, or null (none, not
// known, one this mod has no tables for). FollowWorld makes it the active one; only while every channel is retired.
const level_manifest::Manifest* WorldLevel();
bool FollowWorld(char (&nativeName)[64],const level_manifest::Manifest*& target,load_wire::Identity& next);
// The host's held swap: whether the last private object made beside the old player is gone, its script's despawn runs
// (queued), and whether the new player stands.
bool SwapReady();
// Whether this game's newest world came with a level load: false when only its player Character was replaced.
bool WorldLoaded();
// The pause controller's applied mask: what halts this game's world (image_wait_policy.h).
uint32_t WorldHalt();
// The checkpoint this game's world came from or last saved (the image buffer's header token), and whether the world has only just
// come (opening_policy.h).
// The level of the save a load has just brought becomes the active one (game/fresh_checkpoint.h).
const char* LoadedLevel();
opening::World OpeningWorld(uint32_t generation,uint32_t now);
// The host's own player asked for a save: held until the partner's copy is gone (game/own_load.h).
bool OwnLoadWaits(uint32_t& heldMs);
bool OwnLoadTitle();      // ... and it is the way to the title: no world follows
bool OwnLoadTitleStays(const char* why);   // the copy never goes: the menu is not entered (own_load.h OwnLoadTitleGiveUp)
bool OwnLoadGo(const char* why);
void SwapRun();
bool SwapSettled();
// This game's screen is fading or black (the engine's fade, which outlives a load); watch the one the host's image may bring.
bool ScreenFades();
void WatchFade();
// The shadow run of one load instead of two (net/level_state.h, game/level_state_native.h). StateShadow: [net] level_state and a game
// whose save functions are known. The others only while it is on.
bool StateShadow();
bool StateNative();                                    // the save functions are known (one load for real, whatever level_state says)
void StateCapture();                                   // host: written at its own switch
bool StateTake(level_state::Frozen& out);              // ... and here it is, once
void StateApply(level_state::Frozen&& state);          // friend: taken over at its own switch
void StateForget();
const char* StateResult();
bool StateRead(level_state::Raw& out);
std::string PictureJson();                             // game/mission_picture.h
// Queue the native switch (SessionGuardsSwitchLevel) and read its outcome:
// "idle", "queued", "requested", or "failed:<reason>".
const char* Switch(const char* nativeName);
const char* SwitchState();
}
