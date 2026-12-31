#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Handing the other player an item ([net] give_items, default 0; key [net] give_key, default G; on a pad the use button held; net/give_item_wire.h, GIV1).
// Close to the partner and looking at them: the item in the hand, spare rounds for the gun in the hand, or crafting parts when it is empty. Both
// inventories change by the game's own grant (3AA4E0: the receiver's limits hold) and debit (38DEA0, 38E580). Who gives takes it out first and
// gets back what the other could not carry, or everything without an answer. A line on both screens says what happened.
void GiveItemPhase(uintptr_t base, void* manager, unsigned mode);      // door_trace.cpp ProcessTriggers
void GiveItemPromptUsed();                                            // door_trace.cpp UiStart: a prompt answered this press of the use button
void GiveItemReset();
void GiveItemTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool GiveItemReceive(uint64_t sender, const uint8_t* data, unsigned size);
std::string GiveItemNotice();                                         // render/hud_notice.cpp; empty: nothing to say
std::string GiveItemJson();
const char* GiveItemTwinCommand();                                    // twin-give-partner: the key, without a key
}  // namespace aimp
