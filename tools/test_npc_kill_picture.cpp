#include "net/npc_kill_picture.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp::npc_kill_picture;
int main(){
    for(uint32_t t:{1000u,0u,0xFFFFFC00u}){
        Prey p;assert(p.Tell(5,1000,false,t)==1000&&p.Tell(5,1000,true,t)==1000);
        assert(p.Tell(5,0,true,t+50)==1&&p.Tell(5,0,true,t+2000)==1);        // held: alive for the friend
        assert(p.Tell(5,0,false,t+2050)==0&&p.Tell(5,0,true,t+2100)==0);     // dropped: dead, and never alive again
        assert(p.Tell(6,0,true,t+2200)==1);                                   // another life in the slot
        for(uint32_t k=0;k<=MostMs;k+=50)assert(p.Tell(6,0,true,t+2200+k)==(k<MostMs?1u:0u));
        Prey q;assert(q.Tell(7,0,false,t)==0&&q.Tell(7,0,true,t+1)==0);      // an ordinary death
    }
    std::puts("npc_kill_picture: a held victim lives for the friend until it is dropped");return 0;
}
