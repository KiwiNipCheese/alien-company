#pragma once
#include "game/npc_position_native.h"
#include "net/alien_relocation.h"
namespace aimp {
bool AlienRelocationNativeInstall(uintptr_t base);
bool AlienRelocationNativeAvailable();
bool AlienRelocationNativeCapture(const NpcPositionActor&,alien_relocation::Event&);
void AlienRelocationNativeCaptured(const NpcPositionActor&,uint64_t revision);
bool AlienRelocationNativeSourceFailed(const NpcPositionActor&);
// No publication across an unfinished native transform/reset. The completed
// dependency survives journal acknowledgment for this enrolled source lifetime.
bool AlienRelocationNativeSourceBarrier(const NpcPositionActor&,uint32_t sampleMs,uint64_t& revision);
bool AlienRelocationNativeSourceIdle(const NpcPositionActor&);
bool AlienRelocationNativeEnrollSource(const NpcPositionActor&);
void AlienRelocationNativeClearSource();
}
