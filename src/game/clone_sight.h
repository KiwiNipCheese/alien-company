#pragma once
#include <cstdint>
#include "game/sight_points.h"
namespace aimp {
void CloneSightInstall();
bool CloneSightBegin(uint32_t id,uintptr_t body);
bool CloneSightActive();
void CloneSightClear();
void CloneSightPoll();
bool CloneSightSourceRead(uintptr_t body,uint32_t id,uint32_t link,sight::Basis& out);
struct CloneSightSnapshot {bool active=false,peer=false;uint32_t applied=0,rejected=0,captured=0,captureRejected=0,sourceAgeMs=0xffffffffu;};
CloneSightSnapshot CloneSightGetSnapshot();
}
