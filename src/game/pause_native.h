#pragma once
#include <cstdint>
#include <string>

// The retail pause menu, read and driven natively (net/pause_sync.h has the policy).
// Retail AI.exe dde66521..., RVAs:
//   1358298  application event queue (VA 1758298). 58FB90 = post(const {int type,int arg}*):
//            append under its lock, dispatch to listeners at once. 6542B0 (Steam
//            GameOverlayActivated) posts 1 (shown) / 2 (hidden); 612924 (WndProc) posts 4
//            on a fullscreen focus loss.
//   3867B0   listener: event 1 -> 3821C0 on [12F194C] (unless ChallengeMapOverlay is up);
//            386810: events 3/4 -> 3821C0.
//   12F194C  the pause controller (pointer): +0 requested pause mask, +4 applied mask (the
//            world update halts while +4 & 179FF), +0D request flags (bit 0 pause: 3821C0,
//            bit 1 resume: 374860 from the menu's resume).
//   3821C0   request the pause menu: if (+4 & 179FF) is 0 or 2000, [1759B44]+4A6C is 0 and
//            [1640F27] is set, open the "pause_menu" screen (410420) with 405FA0.
//   134A78C  UI screen registry (pointer); 410420 = find(name) under its lock (screens at
//            +38, count +3C, each screen's name at +34).
//   405FA0   open a menu screen: +0C active (vtable +24), +30 = 1 (called only by 3821C0).
//   405FE0   the pause menu's resume (406F50, 4155D0): controller resume flag, then if
//            +0C: vtable +58, +30 = 0, vtable +28 (deactivate).
// "Paused" here = the pause_menu screen is active and open (+0C and +30).
namespace aimp {

enum class PauseNativeOp : uint8_t { None = 0, Open = 1, Close = 2 };

struct PauseNativeSnapshot {
    bool available = false;       // retail code bytes verified
    bool menuKnown = false;       // the pause_menu screen was found
    bool menuOpen = false;        // its +0C and +30
    uint32_t screen = 0;
    uint8_t active = 0, open = 0;
    uint32_t requested = 0, applied = 0;   // controller +0 / +4
    uint8_t flags = 0;                     // controller +0D
    bool halted = false;                   // applied & 179FF: the world update stands still
    uint32_t opens = 0, closes = 0, closeSkipped = 0, gamePasses = 0, presentRuns = 0, faults = 0, lookups = 0;
    const char* queued = "none";
    const char* lastOp = "none";
    const char* lastResult = "none";
};

// The world halt alone, without the menu ([net] wait_for_friend, net/load_wait.h): retail asks for one with 374760 (or the
// bits into the controller's requested mask +0) and takes it back with 374830, as the movie player does with 10. Bit 100 is
// in the world-paused mask 179FF and nobody in retail asks for or tests it alone. False: not recognised, or no controller yet.
bool PauseNativeHalt(uintptr_t base, bool on);
// The credits' own halt (bit 2), taken back with 374830. In a world they hold nothing of the partner's copy can go, and no script pass runs. True: it was there.
bool PauseNativeCreditsLetGo(uintptr_t base);

// Queue one native menu operation (false while another waits). It runs in the next
// game-thread trigger pass, or from Present when no such pass ran for a while (a
// paused world may skip them).
bool PauseNativeQueue(PauseNativeOp op);
// What halts the world right now: the controller's applied mask (+4).
uint32_t PauseNativeApplied(uintptr_t base);
// door_trace.cpp ProcessTriggers (frame and pause passes, game thread).
void PauseNativeTriggerPhase(uintptr_t base);
// Session::Tick (Present): read the menu and controller; run a stranded queued op.
void PauseNativePoll(uintptr_t base);
PauseNativeSnapshot PauseNativeRead();
std::string PauseNativeJson();

} // namespace aimp
