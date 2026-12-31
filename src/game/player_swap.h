#pragma once
// Clothes and space suits. The level script replaces its player inside the level: CATHODE DespawnPlayer (Torrens
// M01_Pt01/BIND_GetChangedFinish, every SuitCupboard), then another player Character is created. What a session has of the player
// hangs on the old body, and the copy is entry 1 of the game's own player list ([[12F0C88]+8]+80): with entry 0 gone the
// copy would be "the player" to the game itself. So the despawn waits until the partner's copy is out of the way. Then each game
// runs its own script and the players are linked again (net/local_swap.h, [net] player_swap_mode = local). The way back from
// there, and the only one with `image`: both games retire the
// copy and every channel as for a level change (net/load_channel.cpp, transition.swap), the host's despawn runs in a world
// without a copy, and the host serves a fresh image of its world (same level, same generation) which the client loads.
#include <cstdint>
#include <string>
namespace aimp {
void PlayerSwapInstall(uintptr_t base);
void PlayerSwapPolicy(bool hold);          // session thread, every tick: hold the next despawn
bool PlayerSwapHeld(uint32_t* heldMs = nullptr);
bool PlayerSwapRelease(const char* why);   // the held despawn runs in the next frame trigger phase
void PlayerSwapDiscard(const char* why);
// The DespawnPlayer this game's script last came to; the same one run here although no script asked, behind a black picture that the
// script's own fade-in after the spawn lifts (and the watch on fades nobody drives, should none come).
bool PlayerSwapPair(uint32_t out[2]);
bool PlayerSwapFollow(const uint32_t key[2]);
bool PlayerSwapSettled();                  // nothing held or running, and the new player stands
bool PlayerSwapPlayerThere();              // the game's player list has an own player (none between a despawn and the next spawn)
bool PlayerSwapOwnStands();                // ... and every native owner names it
bool PlayerSwapRuns();                     // from the release (or a despawn nobody held) until the new player stands, or nobody came
bool PlayerSwapStands();                   // the last held or passed swap is over and its new player stands
bool PlayerSwapDark();                     // the picture is black, or its fade-in has not begun to show anything
bool PlayerSwapBirth();                    // character_spawn.cpp: this native player request keeps the world
bool PlayerSwapSecondBody();               // the level asked for its player twice in one load, and the second one does not stand yet
void PlayerSwapWorldEnds();                // a level load was asked for
bool PlayerSwapWorldLoaded();              // the newest own player came with a level load (or one is running): another world
void PlayerSwapPhase(uintptr_t base, void* manager, unsigned mode);
// The engine's screen fade: 0 clear, 1 black, 2 fading in, 3 fading out. WatchFade: the next world of this game comes out of an image
// the host made of its own; a fade that then stands there for good is ended (player_swap_policy.h Blackout).
uint32_t PlayerSwapFade();
bool PlayerSwapEndFade(const char* why);   // what the end of a fade-in does (state 0, value 1); false: none stands
void PlayerSwapWatchFade(bool here = false);   // here: this world, not the next one (the cover of an arrival has just gone: net/arrival_cover.cpp)
std::string PlayerSwapJson(const std::string& more = "");   // more: further members, each with its comma
}