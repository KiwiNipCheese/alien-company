#pragma once
#include <cstdint>
#include <string>

// The game's information screens in a connected session: the world runs on ([net] map_keeps_running, default 1: with
// two players the map may be dangerous, only the pause menu and the films stop the game).
//
// Retail AI.exe dde66521..., RVAs:
//   HUD input 421160 (button, pressed): 0xD opens or closes the "hub" screen (map, objectives, logs, missing persons; HUB.GFX): 406310 / 416400
//            ("ExitHub"). 0x14 is the pause button: 3821C0 while the world runs.
//   The hub's Flash movies call Pause_Game (407010: hub+1CE2 = 1, 374760(401)) once they are up and Unpause_Game (407040) when they go. While +1CE2
//            is set the hub's update (44CA80) asks for the halt again (44CB5C) whenever the world runs.
//   374760   request a halt: controller +0 |= mask; +4, the applied mask, follows next frame, and & 179FF stops the world.
//   37B770.. the save manager's questions (a save station's "overwrite?") and 1A5340, the script's popup: halt 4000 for as long as one is up.
//   1A7440   TutorialMessage with pause_game: 374800, a halt (800) for a time.
//   Crafting, radial menu, keypads, terminals, tuner and rewire ask for none.
// The host had the map open: its world stood still for 12 s, the friend's ran on, no door opened, nobody was told.
//
// Here those requests come to nothing while a partner is connected. What the halt did for the hub besides is done by this module: the own player gets
// neutral input (screen_gate.h; its action service and weapon controller), picks nothing up and changes no item (body+294, as retail's crafting
// screen does), and the cursor is wanted. The hub closes by itself when its player is grabbed, hurt, falls, goes down or dies, when a scene takes the
// player, for a film, for a load, and when the partner is gone (then the retail halt holds again).
// The partner's pause, the Steam overlay and a focus loss stop the world in the hub as they do elsewhere: the hub takes its retail halt.
// Escape: over an open container, keypad or terminal the game gives it only to the pause menu while the world runs, and that does not come over the map: until 0.10.31 the map
// stayed until the partner paused. And for its first 0.8 s the map takes no Escape at all. A press is kept until the map is gone: 150 ms for the game, then its way out
// is asked for, and after 1.5 s it is taken off the screen (Leaving). Tab on a keyboard never closed the map: the neutral input wiped it (full_player_input.h kMapSlot).
// map_keeps_running = 0: the hub halts as in retail, and that is told to the partner like the pause menu: both games stand still.
namespace aimp {
void RunningScreensInstall(uintptr_t base);            // Session tick; idempotent, the hooks
void RunningScreensAllow(bool connected);              // Session tick: a partner is here
void RunningScreensPhase(uintptr_t base);              // game thread, every frame and pause pass (PauseNativeTriggerPhase)
bool RunningScreensHubHalted(uintptr_t base);          // the hub is up and its halt stands: a pause like the menu's
bool RunningScreensResume(uintptr_t base);             // game thread: that halt is taken back (the partner resumed). False: there was none
bool RunningScreensFilm(uintptr_t base);               // game thread: a film begins now, the hub has to be gone first
const char* RunningScreensTwinCommand(const std::string& command);   // twin-hub:open|close
std::string RunningScreensJson();
}
