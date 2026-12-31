// game/story_item.h: on LV-426 the revolver's slot holds the detonator and the tracker's the radio scanner; nowhere else.
#include "game/story_item.h"
#include "game/copy_overlap.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace aimp;
int main(){
    const auto at=[](const char* level,uint32_t slot){return story_item::Of(copy_overlap::Level(level),slot);};
    for(const char* level:{"BSP_LV426_PT01","BSP_LV426_PT02"}){
        assert(!std::strcmp(at(level,1)->name,"detonator")&&!std::strcmp(at(level,6)->name,"radio scanner"));
        for(uint32_t slot:{0u,2u,3u,4u,5u,7u,8u,9u,10u,255u})assert(!at(level,slot));
        assert(story_item::Composite(at(level,1),0xAA5918B1u)==0x541A731Fu&&story_item::Composite(at(level,6),0x3290A93Du)==0x645D3630u);
        assert(story_item::Composite(at(level,1),0x12345678u)==0x12345678u);      // the game asks for something else: it gets that
    }
    for(const char* level:{"HAB_SHOPPINGCENTRE","TECH_COMMS","BSP_TORRENS","SOLACE","",static_cast<const char*>(nullptr)})for(uint32_t slot=0;slot<11;++slot)assert(!at(level,slot));
    assert(story_item::Composite(nullptr,0xAA5918B1u)==0xAA5918B1u);
    std::puts("story_item ok");
}