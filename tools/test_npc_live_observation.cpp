#include "game/npc_live_observation.h"
#include <cassert>
#include <unordered_map>
using namespace aimp;
int main(){
    constexpr uint32_t base=0x400000,actor=0x2000000,exec=0x2100000,manager=actor+0x2CD0;
    std::unordered_map<uint32_t,uint32_t> mem;
    mem[actor]=base+0xEF5D80;mem[actor+0x50]=7;mem[actor+0x34D8]=exec;mem[actor+0x2CD0]=actor;
    mem[exec]=base+0xEEDF24;mem[exec+0xC]=actor;mem[exec+0x10]=7;
    for(unsigned i=0;i<3;++i){auto v=0x2200000+i*0x100;mem[exec+0x44+i*4]=v;mem[v]=0;mem[v+4]=0;}
    for(unsigned i=0;i<2;++i){auto s=0x2300000+i*0x100;mem[manager+4+i*12]=s;mem[manager+8+i*12]=0;mem[s]=s;}
    auto read=[&](uint32_t at,uint32_t* out){auto it=mem.find(at);if(it==mem.end())return false;*out=it->second;return true;};
    auto capture=[&](NpcObservation& out){return ReadNpcObservation(base,actor,7,exec,read,out);};
    NpcObservation out;assert(capture(out));assert(out.contexts[0]==0&&out.requests[0]==0);
    auto empty=out.fingerprint;
    auto vec=mem[exec+0x44];mem[vec]=0x2400000;mem[vec+4]=0x2400004;mem[0x2400000]=0x2500000;
    mem[0x2500004]=2;mem[0x2500010]=0x2600000;mem[0x2600000]=base+0xEBF208;
    // No tail fields exist in this fixture. Reading a guessed +2C would fail.
    assert(capture(out));assert(out.contexts[0]==1&&out.topNode[0]==0xEBF208&&out.topState[0]==2);
    assert(out.fingerprint!=empty);
    const uint32_t sentinel=mem[manager+4],node=0x2700000,req=0x2800000;
    mem[manager+8]=1;mem[sentinel]=node;mem[node]=sentinel;mem[node+8]=req;
    mem[req+0xC]=2;mem[req+0x10]=3;mem[req+0x14]=manager;
    assert(capture(out));assert(out.idleRequests==1&&out.requests[0]==1);
    mem[req+0x10]=9;assert(capture(out));assert(out.movementRequests==1&&out.idleRequests==0);
    mem[req+0x10]=10;assert(capture(out));assert(out.barriers==1);
    auto good=mem;
    auto bad=[&](uint32_t at,uint32_t value){mem=good;mem[at]=value;out.fingerprint=42;assert(!capture(out));assert(out.fingerprint==42);};
    bad(exec,base+0xEFDF24);bad(exec+0xC,actor+4);bad(exec+0x10,8);bad(actor+0x50,8);
    bad(actor+0x34D8,exec+4);bad(actor+0x2CD0,actor+4);bad(vec+4,0x2400002);
    bad(vec+4,0x2400104);bad(vec+4,0x2300000);bad(0x2500010,0);bad(manager+8,65);
    bad(manager+8,0);bad(manager+8,2);bad(node,node);bad(node+8,0);bad(req+0x14,manager+4);
    mem=good;mem.erase(req+0xC);assert(!capture(out));
    // Secondary queue is independently read and tagged by position, not guessed role.
    mem=good;auto secondary=mem[manager+16];mem[manager+20]=1;mem[secondary]=node+0x100;
    mem[node+0x100]=secondary;mem[node+0x108]=req;
    assert(capture(out));assert(out.requests[0]==1&&out.requests[1]==1&&out.barriers==2);
    // Count bounds permit exactly 64 contexts and reject 65 without unbounded reads.
    mem=good;mem[vec+4]=0x2400100;
    for(unsigned i=0;i<64;++i)mem[0x2400000+i*4]=0x2500000;
    assert(capture(out));assert(out.contexts[0]==64);
}
