#pragma once
#include <cstdint>
namespace aimp {
// Opt-in recording of genuine engine spawns. Does not replay descriptors.
void CharacterSpawnTraceEnable();
void CharacterSpawnTracePoll();
// Forget recorded creations so the next one is reported as #1.
void CharacterSpawnTraceRearm();
// Body address recorded for a request id, or 0 if none was captured.
uintptr_t CharacterSpawnTraceBodyForId(uint32_t id);
}
