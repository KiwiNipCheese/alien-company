#pragma once
#include <cstdint>
#include <cstring>
namespace aimp::inventory_held {
struct Definition {const char* name;uint32_t limit;};
inline constexpr Definition Definitions[]={
    {"flare",6},{"flare_box",10},{"pipe_bomb",3},{"molotov_cocktail",3},{"emp_mine",3},{"smoke_bomb",3},
    {"flashbang",3},{"noisemaker",3},{"wide_area_chem_light",10},{"explosive_mine",10},{"incendiary_mine",10},{"chem_light",10},
    {"small_medikit",6}
};
inline constexpr unsigned Count=sizeof(Definitions)/sizeof(Definitions[0]);
// An item definition is one object for the whole process, and +4C points at the row of the inventory that has it. A load that restores an
// inventory without the item leaves the old pointer where it was: the row is empty or somebody else's by then. That is not an item in an
// inventory. (It counted as damage: after a game over that took a found noisemaker from the host, its own equipment could not be read
// any more, no State went out, and no friend could come in.)
template<class Word> bool RowFree(uintptr_t item,Word word){const auto row=word(item+0x4C);return !row||word(row)!=item;}
// Leaves the hand by a throw (3D4830): the flare and the six bombs, not the boxes, mines on the floor or the medikit.
inline constexpr bool Throwable(unsigned index){return index==0||(index>=2&&index<=7);}
template<class Copy> int Index(uintptr_t base,uintptr_t item,Copy copy){
    uint32_t vt=0,name=0,limit=0;uint8_t craft=0,vanish=1;
    if(!item||!copy(item,&vt,4)||(vt!=base+0xEF3980&&vt!=base+0xEF4050)||!copy(item+8,&name,4)||!name||
       !copy(item+0x1C,&limit,4)||!copy(item+0x21,&craft,1)||craft||!copy(item+0x39,&vanish,1)||vanish)return -1;
    char text[32]{};unsigned n=0;for(;n<sizeof(text);++n)if(!copy(name+n,text+n,1))return -1;else if(!text[n])break;
    if(n==sizeof(text))return -1;for(unsigned i=0;i<Count;++i)if(!std::strcmp(text,Definitions[i].name)&&limit==Definitions[i].limit){
        uint32_t kind=0;if(i==12&&(vt!=base+0xEF4050||!copy(item+0xC,&kind,4)||kind!=7))return -1;
        if(i!=12&&vt!=base+0xEF3980)return -1;return int(i);}return -1;
}
}
