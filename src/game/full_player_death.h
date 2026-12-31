#pragma once
#include <cstdint>
namespace aimp {
// Keep native actor death; isolate the two local-session publications only.
bool FullPlayerDeathInstall(uintptr_t base);
// This process's own player (not the copy) reached the native game-over or death
// report in the current spawn generation. A host's own death is never a rejoin
// ([net] death_rejoin retires only a dead copy: load_channel.cpp HostCanSuspend).
bool FullPlayerLocalDeathSeen();
}
