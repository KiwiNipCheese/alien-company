#pragma once
#include "net/link_profile.h"

#include <windows.h>
#include <string>

struct IDXGISwapChain;

// Twin testbed runtime for tools/twin.py: two copies of the retail game run
// hidden on one PC so the connected multiplayer path can be exercised without
// a second machine or anyone at the keyboard.
//
// Entirely inert unless the launcher sets the environment variable
// AIMP_TWIN=<instance>. That gate is read in DllMain because the game's
// single-instance check, Steam start-up and window creation all run on the
// main thread before our BootThread is guaranteed to have run. Production
// behaviour is unchanged when AIMP_TWIN is absent.
namespace aimp::twin {

void EarlyAttach(HMODULE self);  // DllMain attach, after ProxyResolveAll()
bool Active();
bool HoldsBodies();            // [twin] hold_bodies: the level's characters are asked for and never made (game/load_watch.h)
bool Headless();
// [twin] native_net_capture = 1: attach the recording transport to the engine's
// native message layer (game/native_net_capture.h). Off unless set; never on
// without AIMP_TWIN.
bool NativeNetCapture();
// [twin] native_net_inject = 1: accept twin-native-apply:B<id>:<hex>
// (game/native_net_capture.h). Off unless set; never on without AIMP_TWIN.
bool NativeNetInject();
const char* Instance();          // "" when inactive
const char* ModuleDirectory();   // the instance's folder
bool KeepsFriendItems();         // [twin] keep_friend_items, or a relaunched child: what the last game kept with its saves stays (game/friend_saves.h)

void OnBoot();                   // BootThread, after Config::Load(): flush early log, start mute thread
void BeforePresent(IDXGISwapChain* swap);
// The same Present, after the mod's overlay: the requested and recorded screenshots.
void AfterOverlay(IDXGISwapChain* swap);  // Present thread, before the game's Present (frame cap, focus, saves, screenshots)

// Agent mailbox. Returns nullptr when the command is not a twin command.
//   twin-input:<id>   play aimp-agent\twin-input-<id>.txt as a scripted gamepad
//   twin-input-stop   neutral pad
//   twin-ping         "pong" (harness liveness)
//   twin-shot:<label> save the next frame as aimp-agent\shot-<label>.bmp
//   twin-aim:<id>     aim assist: the virtual pad's right stick turns the
//                     camera onto character <id>'s chest, LT (aim) held
//   twin-aim-fire:<id> the same, and one RT pulse once aligned
//   twin-aim-off      stop (status twin.aim shows errors, shots and the
//                     instance's own selected weapon slot)
//   twin-face:x,y,z   the same assist onto a world point, no LT (a save
//                     terminal's selection box)
//   twin-teleport:x,y,z  one native teleport of the local player during play
//                     (a lift ride's stand-in): teleport_queued, teleport_busy
//                     while the previous one still proves its landing (10 s,
//                     status teleport.state), teleport_refused:<guard>
//   twin-level-exit[:<LEVEL>]   the SwitchLevel lever (game/session_guards.h); default TECH_HUB
//   twin-link:<key>:<value>  change one [twin] link_* knob of the running UDP
//                     link (net/link_profile.h; key with or without link_,
//                     integers only: loss_ppm/reorder_ppm for fractions), e.g.
//                     twin-link:latency_ms:140 for a route change. Clock knobs
//                     act at attach only. twin-link:reset restores the ini.
//   twin-link-outage:<ms>    every datagram this instance sends is lost for ms
//   twin-debug-checkpoint:<section>  the retail debug-checkpoint jump
//                     (game/debug_checkpoint.h), e.g. M30_Pt01_FromAnesidora
//   twin-checkpoint:<name>  fire a Checkpoint entity by name ("_" also matches
//                     a space), e.g. CP01_SHUTTLE_BAY; with [twin]
//                     capture_saves its save write is kept
//   twin-debug-checkpoints  log both controller lists
//   twin-objective:primary:<id> | sub:<slot>:<id> | clear-sub:<slot> | clear-primary | mission:<n>
//                     this process's own objectives through the retail setters (game/objective_mirror.h)
const char* Command(const std::string& command);
// [twin] checkpoint_file = <path>: a captured save (tools/twin_capture.py)
// this instance serves as its session checkpoint, read from disk instead of
// Steam and loaded through the CHSV01 slot substitution exactly like a
// [net] checkpoint = MSSVnn source (game/checkpoint_slot.h). "" when unset or
// inactive.
const char* CheckpointFile();
std::string StatusJson();        // "null" when inactive

// [twin] arrival = x,y,z: once per loaded generation, after the coordinated
// native load and before this endpoint reports its world loaded (so before
// either side builds the other's remote player), move the local player to that
// proven floor point through the native teleport (game/player_teleport.h).
// The load barrier waits while this returns false; a failed or timed-out
// placement is reported in StatusJson().arrival and never retried. Always true
// when inactive or unconfigured.
bool ArrivalReady(uint32_t generation);
// True when this twin instance has a [twin] arrival placement (a scenario's staged spot): the
// load barrier then keeps it instead of the host's [net] arrival_spread point. False when inactive.
bool ArrivalConfigured();
// [twin] start_health = N: after ArrivalReady, the load barrier also waits for
// one native commit of N HP on this instance's own player (bounded at 30 s; a
// failure is reported in StatusJson().startHealth and never retried). Always
// true when inactive or unconfigured.
bool StartHealthReady(uint32_t generation);

// NPC ownership (game/npc_ownership.h). Passive replicas are the real path now
// ([net] npc_passive_replicas, default on); npc_remote_owned is retained only
// so old staged ini files parse and has no effect. Both read 0 unless the twin
// runtime is active, so production installs can never enable them.
//   [twin] npc_remote_owned = N        superseded, ignored
//   [twin] npc_ownership_census_s = N  once per process, a debug-register
//                                      census of who reads one replica's byte
// Locker-search QTE responder (net/hiding_search_wire.h, alien_hide_qte):
//   [twin] qte_response = hold | none (default none)
// hold: when this instance's relayed locker search starts its breath-hold QTE,
// the virtual pad holds LT and the left stick back until the hiding graph says
// it is safe to breathe, then lets go, as a player at the pad would. The
// authored graph (MonitorActionMap_Breathing_LT, Check_Win_QTE) still decides.
bool QteHold();
// The responder's pad: hold plays neutral for delayMs, then LT + stick back for
// at most maxMs; release returns the pad to neutral (stops any input script).
void QtePad(bool hold, unsigned delayMs = 200, unsigned maxMs = 60000);
void RawStick(float& x, float& y);   // the scripted pad's left stick, before the game's own maps
int NpcRemoteOwned();
int NpcOwnershipCensusSeconds();

// Two-PC conditions on one PC. All inert unless the twin runtime is active.
//   [twin] link_*            the Steam-like UDP link profile (net/link_profile.h),
//                            handed to the transport by Session before Init();
//                            the link_clock_* knobs are installed at attach
//                            (the mod's own GetTickCount import)
// The loot seed's twin knob is [debug] loot_seed_offset (game/loot_seed.h,
// LootSeedTwinOffset): that endpoint writes the barrier's agreed seed plus N.
// Returns the inactive (all-zero) profile unless the twin runtime is active.
const link_profile::Profile& LinkProfileSettings();

} // namespace aimp::twin
