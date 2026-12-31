#pragma once
#include <cstdint>
#include "net/avatar_wire.h"
namespace aimp {
void ClonePoseInstall();
bool ClonePoseBegin(uint32_t id,uintptr_t body);
bool ClonePoseActive();
bool ClonePoseLocalActive();
bool ClonePosePeerBegin(uint32_t id,uintptr_t body,uint64_t peer);
void ClonePoseStreamEnable(bool enabled);
bool ClonePoseStreamRead(avatar::Frame& out,uint32_t& generation);
bool ClonePosePeerBinding(uint32_t id,uintptr_t body,uint64_t& peer,uint64_t& stream,uint32_t& generation);
bool ClonePosePeerSightRead(uint32_t id,uintptr_t body,uint64_t peer,uint64_t stream,uint32_t generation,sight::Basis& out);
void ClonePoseClear();
void ClonePosePoll();
}
