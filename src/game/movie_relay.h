#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Cutscene movies (.usm) watched together ([net] movie_relay; policy and MOV1 wire in net/movie_sync.h, the movies
// per level in movie_catalog.h). Retail AI.exe dde66521..., RVAs:
//
//   10D4C0  MoviePlayer trigger (entity vtable E00718, interface E00380 at +14, slot +284; thiscall interface,
//           TriggerInfo handle*, message*; ret 8): saves and tears down every UI screen (10D140, buffer inside the
//           entity), loads the movie-only UI, fires start (4D2270), then 441B70 on the UI screen "movie_player"
//           (410420) with the file name, its own script pair and the parameters skippable (default 1) and
//           enable_debug_skip (default 0). Nothing plays when that screen is missing.
//   movie_player screen (vtable EFC9D8): +D4 active, +D5 paused, +D6 skippable, +D8 skipped already posted,
//           +E0 playback started, +F4/+F8 the script pair it reports to. 432B70 starts playback once the Flash file
//           is loaded and requests pause mask 10 on the pause controller [12F194C] (374760): it is in the world-halt
//           mask 179FF, so the whole simulation stands still while UI, Present and the trigger queue go on.
//   452D30  its per-frame update (slot +6C, float dt, ret 4): with +D4 and +D6 set and the skip button's flag
//           [134A7D0]+11, calls Flash CancelPlayingMovie and posts 0x200021 (skipped) to the pair once (+D8).
//   424C20  MovieFinishedPlaying (a cancel reaches it too): +D4 = 0, releases mask 10 (374830), posts 0x200004 (end).
//   10D600  MoviePlayer event (slot +280): 0x21 fires skipped (4D22D0) and sets interface +C; 4 fires end
//           (4D22A0) unless skipped and trigger_end_on_skipped (default 1) is 0, then restores the UI (10CFC0). So a skipped
//           movie fires skipped and end, a finished one end only.
//   1B4A00  LogicOnce trigger (entity E62738, interface E62398 at +14, slot +284): interface +C = fired.
void MovieRelayInstall();
// From the 4BE0D0 output hook (player_hiding_native.cpp): counts a catalog movie's outputs.
void MovieRelayNoteOutput(uintptr_t entity,uint32_t key);
// Session::Tick. Sends MOV1 and decides; live: both players in gameplay. retiring: this host still removes its last partner's copy, or is
// between two worlds of one session (LoadChannelSnapshot::transitioning).
void MovieRelayTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay,bool retiring);
bool MovieRelayReceive(uint64_t sender,const uint8_t* data,unsigned size);
void MovieRelayReset();
// 52CE20 after-original, outside immediate triggers (frame and pause passes): native starts, levers, the status probes.
void MovieRelayPhase(uintptr_t base,void* manager,unsigned mode);
// A movie plays on either machine: the session clock stands still (net/pause_channel.cpp).
bool MovieRelayHoldsClock();
// Host: a movie (or its fade) runs here: a joining client's fresh image waits for its end (its script state is
// mid-movie, and the end output would never fire on the client).
bool MovieRelayHoldsImage();
// twin-movie:start (trigger the first catalog movie's chain at its head, as this game's own script would) / twin-movie:skip (this
// process's player presses skip).
const char* MovieRelayScript(const char* command);
std::string MovieRelayJson();
}  // namespace aimp
