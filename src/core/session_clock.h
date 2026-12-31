#pragma once
#include <cstdint>

// The session clock: the mod's own GetTickCount import, frozen while a connected game
// is paused ([net] pause_sync, net/pause_sync.h Clock).
//
// Every connected-path deadline in the mod (peer receipts, native application,
// freshness windows, leases, ordered-event ages: ~580 GetTickCount call sites behind
// session_timeouts.h and frame_window.h) reads GetTickCount through this DLL's import
// table. Install() redirects that one slot to the mapped clock, chaining to whatever
// the slot held (kernel32, or the twin's skewed clock, core/twin.cpp InstallModClock),
// so a pause of any length is a span no deadline counts: they all resume where they
// stood. GetTickCount64, QueryPerformanceCounter (transport, link probe, the agent
// mailbox, status.json tickMs) and the game's own clocks are untouched and keep real time.
//
// Thread-safe: any thread may call the mapped clock; only Session::Tick freezes/thaws.
namespace aimp::session_clock {

bool Install();               // idempotent; true once the import is redirected
bool Installed();
void SetFrozen(bool frozen);  // the Session tick thread only
uint32_t OffsetMs();          // how far the mapped clock lags its base now (frozen spans so far)

struct Snapshot {
    bool installed = false, frozen = false;
    uint32_t frozenForMs = 0;     // the current freeze so far
    uint32_t totalFrozenMs = 0;   // every finished freeze
    uint32_t freezes = 0;
    uint32_t longestMs = 0;
};
Snapshot Read();

} // namespace aimp::session_clock
