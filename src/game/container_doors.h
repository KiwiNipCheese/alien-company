#pragma once
#include <cstdint>
#include <string>

// The doors of loot containers for both players (net/container_wire.h; [net] container_doors, default 1): when the partner opens a cupboard,
// a box or a drawer, this machine's own container is made to tell its housing "opened" ("closed"), as its own script would. Its prompt, its
// items and whether it is empty are never touched.
namespace aimp {
// Every script output, CATHODE section held (player_hiding_native.cpp PrivateOutput). True: dropped.
bool ContainerDoorsOutput(uintptr_t base, uintptr_t entity, uint32_t key);
void ContainerDoorsReset();
void ContainerDoorsTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool ContainerDoorsReceive(uint64_t sender, const uint8_t* data, unsigned size);
void ContainerDoorsPhase(uintptr_t base, void* manager, unsigned mode);      // door_trace.cpp ProcessTriggers
std::string ContainerDoorsJson();
}
