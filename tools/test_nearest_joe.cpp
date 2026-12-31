#include "game/nearest_joe.h"
#include "game/teleport_guard.h"
#include <cassert>
#include <unordered_map>
using namespace aimp;
int main(){
    for(uint32_t mode:{1u,5u,6u,9u}){
        assert(TeleportRoleAllowed(false,6400,0,mode));
        assert(TeleportRoleAllowed(false,6400,1,mode));
        assert(TeleportRoleAllowed(true,776,0,mode)==(mode!=5&&mode!=9));
        assert(!TeleportRoleAllowed(true,776,1,mode));
        assert(!TeleportRoleAllowed(false,0,0,mode));
    }
    constexpr uintptr_t base=0x400000,player=0x20000000,a=0x21000000,b=0x22000000;
    std::unordered_map<uintptr_t,uint32_t> memory;
    auto read=[&](uintptr_t at,uint32_t* out){auto it=memory.find(at);if(it==memory.end())return false;*out=it->second;return true;};
    auto position=[&](uintptr_t body,float x,float y,float z){float v[]={x,y,z};for(unsigned i=0;i<3;++i)memcpy(&memory[body+0x70+4*i],&v[i],4);};
    auto actor=[&](uintptr_t body,unsigned slot,unsigned kind,float x){memory[base+0x1307A48+slot*0xB0]=uint32_t(body);
        memory[body]=base+0xEF5D80;memory[body+0x50]=slot+1;memory[body+0x64]=uint32_t(body+0x1000);
        memory[body+0x1004]=kind;memory[body+0x33C]=100;position(body,x,0,0);};
    memory[base+0x1307A48]=player;memory[player]=base+0xEF5D80;position(player,0,0,0);
    JoeTarget out;assert(!FindNearestJoe(base,player,read,out));
    actor(a,1,2,10);actor(b,2,2,3);assert(FindNearestJoe(base,player,read,out)&&out.body==b&&out.distance==3);
    memory[b+0x1004]=1;assert(FindNearestJoe(base,player,read,out)&&out.body==a); // Alien excluded
    memory[b+0x1004]=2;memory[b+0x33C]=0;assert(FindNearestJoe(base,player,read,out)&&out.body==a);
    memory[b+0x33C]=100;position(b,std::numeric_limits<float>::quiet_NaN(),0,0);
    assert(FindNearestJoe(base,player,read,out)&&out.body==a);
    position(b,3,0,0);memory[base+0x1307A48+3*0xB0]=b;
    assert(FindNearestJoe(base,player,read,out)&&out.body==a); // ambiguous registry excluded
    memory.erase(base+0x1307A48+3*0xB0);memory[b]=0;assert(FindNearestJoe(base,player,read,out)&&out.body==a);
    memory[base+0x1307A48]=a;assert(!FindNearestJoe(base,player,read,out)&&!out.body);
}
