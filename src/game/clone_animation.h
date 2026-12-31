#pragma once
#include <cstdint>
namespace aimp {
void CloneAnimationInstall();
void CloneAnimationBegin(uint32_t sourceId, uintptr_t sourceBody, uint32_t cloneId, uintptr_t cloneBody);
void CloneAnimationEnd();
void CloneAnimationInvalidate();
void CloneAnimationPoll();
}
