#pragma once
#include <cstdint>
namespace aimp {
void ClonePlayerAttackInstall();
bool ClonePlayerAttackCameraReady();
bool ClonePlayerAttackSelectorReady();
void ClonePlayerAttackClear();
void ClonePlayerAttackPoll();
bool ClonePlayerAttackActive();
bool ClonePlayerAttackArm(uint32_t id,uintptr_t body,uint32_t playerId,uintptr_t player);
void ClonePlayerAttackPrepareBreakout(uintptr_t body,uintptr_t action,uint32_t counter,uint32_t threshold);
}
