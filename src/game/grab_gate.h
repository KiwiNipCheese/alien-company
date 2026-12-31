#pragma once
#include <atomic>
#include <cstdint>

// The one question the health commit asks about a grab ([net] grab_counts_when_shown, net/grab_shown.h): does this deadly blow wait? Header only, "no" until
// npc_paired_native.cpp publishes its answer, so native_health_sync.cpp does not link against it. by: the attacker's body, as 3C44F0 hands it to the commit 3B4AD0.
namespace aimp::grab_gate {
using KeepsFn = bool (*)(uintptr_t victim, uintptr_t by);
inline std::atomic<KeepsFn> keeps{nullptr};
inline bool Keeps(uintptr_t victim, uintptr_t by) { const auto f = keeps.load(std::memory_order_acquire); return f && victim && by && f(victim, by); }
}
