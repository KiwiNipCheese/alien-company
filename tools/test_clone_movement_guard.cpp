#include "game/clone_movement_guard.h"
#include <map>
#include <cassert>
#include <limits>
#include <cstdio>
int main(){
    constexpr uintptr_t base=0x400000,body=0x20000000,player=0x30000000,table=base+0x1307A48;
    std::map<uintptr_t,uint32_t> memory;
    for(unsigned i=0;i<18;++i)memory[table+i*0xB0]=0;
    memory[table]=player;memory[table+0xB0]=body;
    memory[body]=memory[player]=base+0xEF5D80;
    memory[body+0x50]=20;memory[player+0x50]=1;
    memory[body+0x7C8]=123;memory[player+0x7C8]=456;
    memory[body+0x54]=0xB222F72F;memory[body+0x58]=0xA1A00014;
    memory[body+0x2CF0]=0;memory[body+0x294]=0;memory[body+0x33C]=1000;
    auto read=[&](uintptr_t p,uint32_t* out){auto it=memory.find(p);if(it==memory.end())return false;*out=it->second;return true;};
    aimp::CloneMovementIdentity captured,live;
    assert(aimp::ReadCloneMovementIdentity(base,body,20,read,captured));
    auto valid=[&]{return aimp::ReadCloneMovementIdentity(base,body,20,read,live) && captured.Same(live);};
    assert(valid());
    auto reject=[&](uintptr_t p,uint32_t value){auto old=memory[p];memory[p]=value;assert(!valid());memory[p]=old;assert(valid());};
    reject(table,body);reject(table+0xB0,0);reject(table+2*0xB0,body);
    reject(body+0x50,21);reject(body+0x7C8,456);reject(body+0x7C8,789);
    reject(body+0x54,1);reject(body+0x58,1);reject(body+0x2CF0,5);
    reject(body+0x2CF0,9);reject(body+0x2CF0,6);reject(body+0x294,0x01000000);
    reject(body+0x33C,1000u<<16);reject(player+0x50,2);reject(player+0x7C8,789);
    memory[body+0x33C]=630;assert(valid()); // Nonfatal damage need not stop movement.
    const auto original=memory;memory.erase(body+0x294);assert(!valid());memory=original;
    assert(!aimp::ReadCloneMovementIdentity(base,player,1,read,live));
    const float origin[3]={1,2,3};float cur[3]={1.75f,2,3};
    assert(aimp::CloneRootInTestRange(origin,cur));
    cur[0]=59;assert(!aimp::CloneRootInTestRange(origin,cur));
    cur[0]=1;cur[1]=3;assert(!aimp::CloneRootInTestRange(origin,cur));
    cur[1]=2;cur[2]=std::numeric_limits<float>::quiet_NaN();assert(!aimp::CloneRootInTestRange(origin,cur));
    cur[2]=std::numeric_limits<float>::infinity();assert(!aimp::CloneRootInTestRange(origin,cur));
    assert(memory==original); // All guard operations are read only.
    puts("clone movement guard: ownership, lifetime, damage/death, paired/mode changes, read failure, displacement/nonfinite PASS");
}
