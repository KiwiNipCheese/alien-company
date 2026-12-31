#pragma once
#include <cstdint>
namespace aimp {
// Read-only species proof. A shared Character vtable is not an Alien proof.
template<class Read> bool ReadSpawnProfile(uintptr_t base,uintptr_t body,uint32_t id,Read read,uint32_t& kind) {
    uintptr_t vt=0,actual=0,profile=0,value=0;
    if(!body||!id||!read(body,&vt)||vt!=base+0xEF5D80||
       !read(body+0x50,&actual)||actual!=id||!read(body+0x64,&profile)||!profile||
       !read(profile+4,&value))return false;
    kind=static_cast<uint32_t>(value);return true;
}
}
