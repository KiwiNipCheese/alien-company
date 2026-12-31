#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// NPC hearing of both players.
//
// Census (every process, read-only): the fresh stimulus events of the
// engine's typed queue [world+18] by type and source role (this process's own
// player, the remote player's full copy, an NPC, other), the publisher call
// sites (1772F0 / 574D0 return addresses), every NPC agent listener visit
// (330C30) and every hearing stimulus it delivers (HEARD_MOVEMENT 32F080,
// HEARD_COMBAT 32F120) with the target record's sense value before and after.
// Status block "hearing" (twin builds).
void NpcHearingInstall();
// Relay (net/hearing_wire.h HRN1): the motion tracker's noise is made for player
// array [0] only (282D90 noise tracking, 4467D0 tracker blip), so a client sends
// its own and the host republishes it for the copy (468B0 + 574D0) in the 52CE20
// after-hook frame pass (trigger_phase.h). Session tick (gameplay ready), packet
// ingress and reset; the census itself needs none of them.
void NpcHearingTick(uint64_t authority,const uint64_t* admitted,unsigned count);
bool NpcHearingReceive(uint64_t sender,const uint8_t* data,unsigned size);
void NpcHearingReset();
void NpcHearingTriggerPhase(uintptr_t base,void* manager,unsigned mode);
// Host, frame pass: a gunshot of the friend in its copy's name (own_acts.h). Null: published, else what refused it.
const char* NpcHearingPublishShot(const float at[3],float strength);
std::string NpcHearingJson();
}
