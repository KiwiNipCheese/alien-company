#pragma once
#include "game/npc_position_native.h"
#include "net/alien_traversal_wire.h"
namespace aimp {
bool AlienTraversalNativeInstall(uintptr_t base);
bool AlienTraversalNativeAvailable();
// Native source queue: acknowledge only after the channel pins its encoded
// event. Repeated polling never updates a source clock or a request lease.
bool AlienTraversalNativeCapture(const NpcPositionActor&,alien_traversal::Event&);
void AlienTraversalNativeCaptured(uint64_t revision,uint32_t sequence);
bool AlienTraversalNativeSourceFailed(const NpcPositionActor&);
// Recording enrollment never resets a live request or fabricates its begin.
// Called while the exact source is held quiet by the native decision owner.
bool AlienTraversalNativeSourceIdle(const NpcPositionActor&);
bool AlienTraversalNativeEnrollSource(const NpcPositionActor&);
void AlienTraversalNativeClearSource();
}
