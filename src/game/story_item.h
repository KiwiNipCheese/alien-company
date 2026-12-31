#pragma once
#include <cstdint>
// Things of the story that sit in a weapon's slot ([spawn] remote_story_items; 0: as up to 0.10.36).
// LV-426 is Marlow's story: its scripts give the player a radio scanner in the motion tracker's slot and, at the charge, a detonator in the
// revolver's. The partner is told only the slot, and the game's own "equip this slot" (39C150) knows one thing a slot: so the partner's copy
// pulled out the revolver of the main story, and pressing the detonator fired it. There the copy's slot is built from
// the story's own composite instead. It is one of its own and no script of the level hangs on it: the copy's press sets nothing off.
// The level decides, not a word from the partner: these two levels give nothing else in the two slots, and no other level of the campaign places
// either thing (level exports of all 19; all of them have the composites).
namespace aimp::story_item {
struct Item {uint32_t slot,usual,composite;const char* name;};      // usual: what 39C150 builds for the slot
inline constexpr Item kItems[]={{1,0xAA5918B1u,0x541A731Fu,"detonator"},{6,0x3290A93Du,0x645D3630u,"radio scanner"}};
inline const Item* Of(bool here,uint32_t slot){if(here)for(const auto& i:kItems)if(i.slot==slot)return &i;return nullptr;}
// What to build where the game asks for `usual`.
inline uint32_t Composite(const Item* item,uint32_t usual){return item&&item->usual==usual?item->composite:usual;}
}
namespace aimp {
const story_item::Item* StoryItem(uint32_t slot);      // in this level, with the switch; nullptr: the slot's usual thing
}