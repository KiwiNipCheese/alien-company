#include "game/spawn_profile.h"
#include <cassert>
#include <map>
int main(){
    constexpr uintptr_t base=0x400000,body=0x3000000,profile=0x4000000;
    std::map<uintptr_t,uintptr_t> m{{body,base+0xEF5D80},{body+0x50,42},{body+0x64,profile},{profile+4,1}};
    auto read=[&](uintptr_t p,uintptr_t* out){auto i=m.find(p);if(i==m.end())return false;*out=i->second;return true;};
    uint32_t kind=99;assert(aimp::ReadSpawnProfile(base,body,42,read,kind)&&kind==1);
    m[profile+4]=2;assert(aimp::ReadSpawnProfile(base,body,42,read,kind)&&kind==2);
    assert(!aimp::ReadSpawnProfile(base,body,43,read,kind));
    m[body]=0;assert(!aimp::ReadSpawnProfile(base,body,42,read,kind));m[body]=base+0xEF5D80;
    m.erase(profile+4);assert(!aimp::ReadSpawnProfile(base,body,42,read,kind));
    m[body+0x64]=0;assert(!aimp::ReadSpawnProfile(base,body,42,read,kind));
    assert(!aimp::ReadSpawnProfile(base,0,42,read,kind));
}
