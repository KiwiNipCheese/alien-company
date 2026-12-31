#pragma once
#include <cstdint>

namespace aimp {
// Adapter/probes only for the one independently created experimental clone.
void CloneRuntimeInstall();
void CloneRuntimeArm(uint32_t id, const uint32_t pair[2]);
void CloneRuntimeClear();
void CloneRuntimeCreated(uint32_t id, uintptr_t body);
void CloneRuntimePoll();
// The copy for its own exact script pair, 0 for every other one: for the native lookups that have no fallback here (copy_shot.h).
uintptr_t CloneRuntimeResolve(const uint32_t* pair);
uintptr_t CloneRuntimeBody();
}
