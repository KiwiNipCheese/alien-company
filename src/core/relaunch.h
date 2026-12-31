#pragma once
#include <cstddef>
#include <string>

namespace aimp { struct Config; }

// Automatic recovery after a death.
//
// A connected session that reached gameplay at least once and then became
// terminal with "restart required" (a death, a lost peer, any failed channel)
// cannot run a second load cycle in this process. Each game process therefore
// relaunches itself after a short grace: same exe, working directory and
// command line minus Steam's "+connect_lobby <id>", the inherited environment
// plus AIMP_RELAUNCH (parent pid, relaunch history for the cap, role, the
// partner's id, reason). The child waits for the parent to exit before the
// game's single-instance check, reconnects to the remembered partner directly
// (Steam: by SteamID, no lobby or Join Game click; UDP: static udp_peer), and
// both load the coordinated checkpoint again.
//
// Never relaunches before the first admission (bad build, wrong save, absent
// peer would loop), after a deliberate stop (F10 / multiplayer-stop), more
// than [net] relaunch_cap times inside relaunch_window_s, with
// [net] auto_relaunch = 0, or while a Steam Cloud save write is in flight.
namespace aimp::relaunch {

// DllMain attach, right after twin::EarlyAttach (kernel32 only). A relaunched
// child waits here, bounded, until its parent process has exited.
void EarlyAttach();
// BootThread, after Config::Load and the twin boot: log what EarlyAttach saw.
void OnBoot();
// End of Config::Load (boot and F7 reload): a relaunched child reconnects to
// the remembered partner on the same side (see relaunch_model ChooseOverrides).
void ApplyConfigOverrides(Config& cfg);
// Session::Tick, every presented frame.
void Tick();

// Agent mailbox; nullptr when the command is not ours.
//   kill-player:local   the host's own player dies (native HP0 commit)
//   kill-player:remote  the host kills its copy of the client; the death reaches
//                       the client's real player through the terminal health exchange
//   copy-health:<N>     the host's copy of the client takes N HP (1..its maximum)
//                       through the same native commit; lane 1 carries it to the
//                       client (twin scenario attack_after_heal: "the client healed")
// Host authority and admitted gameplay only (twin scenario `death`).
const char* Command(const std::string& command);
std::string StatusJson();

// Status console text; false when there is nothing to say.
bool ConsoleText(char* first, size_t firstSize, char* second, size_t secondSize);

bool Pending();               // an automatic restart of this game is counting down (F10 cancels it)
bool Relaunched();            // this process was started by an automatic relaunch
const char* RecordedRole();   // "host" | "client": the side this process was relaunched on; "" for any other start
bool SuppressConnectLobby();  // a relaunched process never re-joins the old lobby

} // namespace aimp::relaunch
