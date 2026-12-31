#include "game/clone_animation.h"
#include "core/log.h"

namespace aimp {
// The 0.8.75 experiment invalidated animation data and distorted the pose.
// Deliberately no hooks, pointer reads, native calls, or rollback writes here.
// Track count and skeleton name are not a complete compatibility/lifetime contract.
void CloneAnimationInstall() {
    AIMP_WARN("clone animation: 0.8.75 clip mirror disabled after pose corruption and crash; Num8 translation only");
}
void CloneAnimationBegin(uint32_t, uintptr_t, uint32_t, uintptr_t) {}
void CloneAnimationEnd() {}
void CloneAnimationInvalidate() {}
void CloneAnimationPoll() {}
}
