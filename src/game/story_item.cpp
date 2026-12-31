#include "game/story_item.h"
#include "core/config.h"
#include "game/copy_overlap.h"
#include "game/level_scripts.h"
namespace aimp {
const story_item::Item* StoryItem(uint32_t slot){
    if((slot!=1&&slot!=6)||!Config::Get().remoteStoryItems)return nullptr;
    return story_item::Of(copy_overlap::Level(level_scripts::Beats().level),slot);
}
}