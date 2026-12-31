#pragma once
#include <cstdint>
#include <string>

// Spectate the partner instead of dying ([net] spectate, default 0).
//
// Retail has no way back from a dead player, so a player never dies while its partner is up. Health is host-decided:
// every death but the scripted GameOver entity ends in the health commit 3B4AD0 with 0, where the host
// (native_health_sync.cpp Health, through spectate_gate.h) commits half the maximum instead and marks the player down
// (spectate_policy.h Ledger). The second player's lethal outcome passes: both down is the normal game over.
// The Alien's drag-out of a cupboard plays to its end on both machines; its last leaf (CMD_Die) deals the blow, and the
// kill then drains like an Android's pull-out, with the victim's own cupboard reset (player_hiding_kill_native.cpp Finish).
//   the down player's machine   a grab's kill animation plays (it ends by its own events, not by the victim's
//                               health; after 6 s the view moves on and the body follows at its end), the body hides natively (38B140 + 3C0070: invisible, no gravity,
//                               no collision), its input stays neutral, and the view orbits the partner's copy through
//                               the retail FreeCamera ([[12F0C88]+58]+1F0, mode byte +221, selected actor +20C);
//                               after [net] spectate_return_s it is shown again and placed on a navmesh point beside
//                               the partner (join_arrival.h policy, player_teleport.h).
//   the partner's machine       the copy hides while its owner watches.
//   the host                    no damage, no grab and no NPC relation (candidate / enemy) for a player that is down or
//                               came back less than 3 s ago.
// SPC1 (net/spectate_wire.h) carries the host's decision and both players' phases.
namespace aimp {
void SpectateInstall();
// Session thread.
void SpectateTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay);
bool SpectateReceive(uint64_t sender,const uint8_t* data,unsigned size);
void SpectateReset();
// Host, [net] host_death_rejoin, every session tick: whether a game over may become a load of the last save (an admitted session whose
// saves are this game's own), and its steps. It outlives the session's channels: they retire for that load.
// alone: this host has played with a friend and has none at the moment: its death is a game over as well. hosts: this game is the host;
// a player that is dead for the engine all the same gets its last save, in the running game.
// client: this game follows a host: the level's own game over is never its to make (3A1460, spectate_policy.h Scripted).
void SpectateArrivalOver();                // test levers (kill-player:remote): the friend plays, its protection as an arrival ends now
void SpectateHosting(bool host);          // this game is the host's, with a partner in play or on its way in ([net] arrival_protected)
void SpectateGameOverTick(bool allowed,bool alone,bool hosts,bool client);
bool SpectateGameOverActive();
// Host: the level's script says that it is over for both (a clock has run out; game/death_clock.h): the game over of both. False: none is possible now. CATHODE lock held.
bool SpectateLevelOver(const char* what);
// Who is down as far as this machine knows, and whether a game over runs. Any thread.
struct SpectateDowns {bool own=false,partner=false,gameOver=false;};
SpectateDowns SpectateWhoIsDown();
// Host: that player (0 its own, 1 the friend's) may stand up beside the other now, as after a save station (game/player_keys.h). False: it is not down.
bool SpectateHelpUp(unsigned lane);
bool SpectateAnyDown();   // one of the two is down (as far as this machine knows), or a game over runs
// 52CE20 frame pass (door_trace.cpp ProcessTriggers): every native step.
void SpectatePhase(uintptr_t base,void* manager,unsigned mode);
// Twin only: twin-spectate:1|0, the spectator camera alone (this player stays where and what it is); twin-spectate:view:<yaw>,<pitch>,<distance>,<height>
// the same from one fixed side (degrees, metres), through walls, for pictures.
const char* SpectateTwinCommand(const std::string& command);
std::string SpectateJson();
// What the on-screen notice says about it (render/hud_notice.h). Any thread.
namespace hud_notice {struct Input;}
void SpectateHud(hud_notice::Input& out);
// Every script output (player_hiding_native.cpp, before the relays), CATHODE lock held: a save station's Checkpoint that
// finished saving is this machine's player using the station ([net] spectate_station). Never drops anything.
void SpectateStationOutput(uintptr_t entity,uint32_t key);
}