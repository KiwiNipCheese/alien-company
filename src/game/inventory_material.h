#pragma once
#include <cstdint>
#include <cstring>
namespace aimp::inventory_material {
struct Definition {const char* name;uint32_t limit;bool crafting;};
inline constexpr Definition Definitions[]={
    {"torch_battery",6,false},{"gasoline",3,true},{"high_voltage_battery",3,true},{"explosive",3,true},
    {"pipe",3,true},{"sharp_blade",6,true},{"gel",6,true},{"adhesive",6,true},{"scrap",100,true}
};
inline constexpr unsigned Count=sizeof(Definitions)/sizeof(Definitions[0]);
// Native catalog Component objects, not weapon/Health/IED subclasses. Name,
// capacity and crafting metadata are from retail DATA/GBL_ITEM.BML.
template<class Copy> int Index(uintptr_t base,uintptr_t item,Copy copy){
    uint32_t vt=0,name=0,limit=0;uint8_t craft=0,vanish=1;
    if(!item||!copy(item,&vt,4)||vt!=base+0xEF3920||!copy(item+8,&name,4)||!name||
       !copy(item+0x1C,&limit,4)||!copy(item+0x21,&craft,1)||!copy(item+0x39,&vanish,1)||vanish)return -1;
    char text[32]{};unsigned n=0;for(;n<sizeof(text);++n)if(!copy(name+n,text+n,1))return -1;else if(!text[n])break;
    if(n==sizeof(text))return -1;
    for(unsigned i=0;i<Count;++i)if(!std::strcmp(text,Definitions[i].name)&&limit==Definitions[i].limit&&craft==unsigned(Definitions[i].crafting))return int(i);
    return -1;
}
}
