#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// The Alien's trap in a ceiling vent for both players ([net] vent_ambush; net/ambush_wire.h).
// Retail: the killtrap manager of the Alien's brain ([[body+34F0]+1C]) is updated by C1C0 each AI frame. It picks a vent on the way of the player
// the Alien hunts, sends the vent's node event 74 when the Alien waits there (drool, breathing; 75 ends it), and asks BB40 whether that player
// stands under it; B8F0 then gives both their part of the kill, and the vent's script deals the blow (CMD_Die).
//   host     tells the friend which vents are armed; asks BB40 for both players, whoever is hunted; the friend is taken only after its game has shown the drool
//   friend   posts the same events to its own vent; its replica Alien never takes anybody by itself; taken, its own player plays the vent's own
//            animation (its replica Alien plays the kill by NAC1, npc_native_action.h) and goes down by the host's word (SPC1), never by this script
// Covers every vent with such a node, by rule and in every level. Not irises and floor hatches: their grabs are box scripts without a warning.
void VentAmbushInstall(uintptr_t base);
void VentAmbushReset();
void VentAmbushTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool VentAmbushReceive(uint64_t sender, const uint8_t* data, unsigned size);
void VentAmbushPhase(uintptr_t base, void* manager, unsigned mode);      // door_trace.cpp ProcessTriggers
// 4BE0D0 hook, CATHODE section held: an output of the victim's animation this machine plays for the host's kill. Dropped.
bool VentAmbushOutput(uintptr_t entity);
// 530640 hook: the event a vent's node really gets. The kill of the partner's copy does not take hold of this machine's own player.
uint32_t VentAmbushEvent(const uint32_t* target, uint32_t type);
std::string VentAmbushJson();
}
