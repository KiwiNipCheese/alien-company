#pragma once
#include <cstdint>
#include <string>

// After a caught fault inside the engine: what its way out left locked is given back at the frame boundary ([ownership] script_lock_guard, script_lock_policy.h),
// and the log says where the fault went through and who caught it.
struct _CONTEXT;      // windows.h: not here, some headers must not come after it
namespace aimp {
void ScriptLockFault(uintptr_t base, const _CONTEXT& c);      // in the vectored handler: no CRT, no lock, no heap
void ScriptLockInstall();                                    // the frame boundary: 3A8460, the main thread's frame
// For a call of this mod's own into the engine that it catches itself: how often this thread holds the lock now, and, in the handler, back to that. Always on.
unsigned ScriptLockHeld();
void ScriptLockGiveBack(unsigned before);
std::string ScriptLockJson();
const char* ScriptLockTwinFault(const std::string& count);   // twin-engine-fault:<n>
}  // namespace aimp
