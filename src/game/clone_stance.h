#pragma once
#include <cstdint>
namespace aimp {
void CloneStanceInstall(uintptr_t imageBase);
bool CloneStanceQueue(uint32_t id,uintptr_t body);
void CloneStanceTick(uintptr_t actor);
void CloneStancePoll();
void CloneStanceClear();
}
