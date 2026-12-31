#pragma once
#include <atomic>
#include <string>

namespace aimp {

// Thread-safe logging to <dll dir>/aimp.log plus the debugger output stream.
// Every hook in this project runs on the game's render thread, so the logger
// must never assume single-threaded access.
void LogInit();
void LogShutdown();
void LogWrite(const char* level, const char* fmt, ...);

// The last line before the process dies (core/crash_record.h), then everything on the disk. Takes no lock: its owner may be the thread that died.
void LogLastLine(const char* line, unsigned length);

std::string ModuleDir();

// Floor for steady-state diagnostic summaries (the per-second player copy,
// equipment and ownership readbacks, ~1.5 KB/s of aimp.log). 0 keeps each
// site's own period (twin testbed, [debug] agent=1); Config::Load sets 30 s
// for a player build. Events, warnings and errors are never throttled.
inline std::atomic<unsigned> g_diagnosticFloorMs{0};
inline unsigned DiagnosticPeriodMs(unsigned ownMs)
{
    const unsigned floor = g_diagnosticFloorMs.load(std::memory_order_relaxed);
    return ownMs > floor ? ownMs : floor;
}

} // namespace aimp

#define AIMP_INFO(...)  ::aimp::LogWrite("INFO", __VA_ARGS__)
#define AIMP_WARN(...)  ::aimp::LogWrite("WARN", __VA_ARGS__)
#define AIMP_ERR(...)   ::aimp::LogWrite("ERR ", __VA_ARGS__)
