#include "game/player_baseline.h"
#include <cassert>
#include <cstdio>
#include <unordered_map>
int main() {
    using aimp::player_baseline::Resolve;
    constexpr uintptr_t base=0x400000, body=0x100000, table=base+0x1307A48;
    std::unordered_map<uintptr_t,uintptr_t> m{{table,body},{body,base+0xEF5D80},{body+0x50,1},{body+0x7C8,0x200000}};
    const auto read=[&](uintptr_t address,uintptr_t* out){auto it=m.find(address);if(it==m.end())return false;*out=it->second;return true;};
    assert(Resolve(base,1,read)==body);
    // Repeated clone attempts do not require any factory-trace records.
    for(int i=0;i<100;i++) assert(Resolve(base,1,read)==body);
    assert(!Resolve(base,2,read));assert(!Resolve(base,0,read));assert(!Resolve(0,1,read));
    m[body]=0;assert(!Resolve(base,1,read));m[body]=base+0xEF5D80;
    m[body+0x7C8]=0;assert(!Resolve(base,1,read));m[body+0x7C8]=0x200000;
    m[table]=0;assert(!Resolve(base,1,read));m[table]=body;
    m.erase(body+0x50);assert(!Resolve(base,1,read));m[body+0x50]=1;
    int reads=0;
    const auto replaced=[&](uintptr_t address,uintptr_t* out){if(address==table && ++reads==2){*out=body+0x42D0;return true;}return read(address,out);};
    assert(!Resolve(base,1,replaced));
    constexpr uintptr_t world=0x300000,manager=0x310000,array=0x320000;
    m[base+0x12F0C88]=world;m[world+8]=manager;m[manager+0x84]=1;m[manager+0x80]=array;m[array]=body;
    m[table]=0; // Controller slots can move after checkpoint reload.
    assert(Resolve(base,1,read,true)==body);
    assert(!Resolve(base,1,read));
    m[array]=body+0x42D0;assert(!Resolve(base,1,read,true));m[array]=body;
    int registryReads=0;
    const auto moved=[&](uintptr_t address,uintptr_t* out){if(address==manager+0x80 && ++registryReads==2){*out=array+4;return true;}return read(address,out);};
    assert(!Resolve(base,1,moved,true));
    std::puts("player baseline: repeat-spawn without trace history, stale/null identities and controller replacement PASS");
}
