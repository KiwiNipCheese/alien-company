#include "game/authored_alien_policy.h"
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace aimp::authored_alien;
int main(){
    uint32_t live=123,id=10;unsigned reads=0;
    auto read=[&](uint32_t at,uint32_t* out){++reads;if(at!=0x1050)return false;*out=id;return true;};
    assert(ResolveBodyCache(0,10,read,live)&&!live&&!reads);
    assert(ResolveBodyCache(0x1000,10,read,live)&&live==0x1000);
    id=0;assert(ResolveBodyCache(0x1000,10,read,live)&&!live);
    assert(!Refusal(1,5,0,live,3,0)); // Exact reload case, no cache writes.
    id=11;assert(ResolveBodyCache(0x1000,10,read,live)&&!live);
    assert(!ResolveBodyCache(0x2000,10,read,live)&&!live);
    assert(!ResolveBodyCache(0xfffffff0,10,read,live)&&!live);
    id=10;assert(ResolveBodyCache(0x1000,10,read,live));
    assert(Refusal(1,5,0,live,3,0)); // Matching live tag still blocks duplication.
    assert(!Refusal(1,6,0,0,3,0x100));
    assert(!Refusal(5,6,0,0,3,0x100));
    assert(!Refusal(1,5,0,0,3,0x100));
    for(unsigned state=0;state<5;++state)assert(Refusal(1,state,0,0,3,0x100));
    assert(Refusal(1,7,0,0,3,0x100));
    assert(Refusal(3,6,0,0,3,0x100));
    assert(Refusal(1,6,123,0,3,0x100));
    assert(Refusal(1,6,0,123,3,0x100));
    assert(Refusal(0,6,0,0,3,0x100));
    assert(Refusal(0x101,6,0,0,3,0x100));
    assert(Refusal(1,6,0,0,0,0));
    assert(Refusal(1,6,0,0,3,2));
    assert(Candidate().path.count==6&&Candidate().path.ids[3]==0x0E1D6202&&Candidate().leaf==Candidate().path.ids[5]);
    std::puts("Authored Alien: inactive/prerequisite refusals passed. Native spawn/AI not exercised.");
}
