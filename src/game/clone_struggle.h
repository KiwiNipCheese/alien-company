#pragma once
#include <cstdint>
namespace aimp {
void CloneStruggleInstall();
bool CloneStruggleReady();
void CloneStruggleClear();
void CloneStrugglePoll();
bool CloneStrugglePulse(uint32_t id,uintptr_t body,uint32_t playerId,uintptr_t player);
}
