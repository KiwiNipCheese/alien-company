#pragma once
#include <cstdint>
namespace aimp {
void ClonePhysicsInstall();
bool ClonePhysicsBegin(uint32_t id, uintptr_t body, float yaw);
bool ClonePhysicsActive();
void ClonePhysicsEnd();
void ClonePhysicsPoll();
}
