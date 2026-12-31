#include "game/npc_eyes_policy.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp;
using namespace aimp::npc_eyes;
static entity_path::Path Of(std::initializer_list<uint32_t> ids){entity_path::Path p;for(const auto i:ids)p.ids[p.count++]=i;return p;}
int main(){
    // Two Joes as the engine names them (npc-sync.json: TECH_COMMS, ENG_REACTORCORE): the pair comes out of the path.
    const auto joe=Of({0x4AF05BFE,0x7560F209,0x6B437243,0xA401A2F7,0x1571CE30,0xB360341C}),heavy=Of({0x4AF05BFE,0x2248EB89,0xCB134BE8,0x15342DB6,0x4EE45009,0xB360341C});
    assert(door_binding::ParentHash(joe)==0x4727195B&&door_binding::ParentHash(heavy)==0xDD29D5DD);
    // Its eyes are beside its NPC_Logic, with the gate in them.
    assert(GateParent(joe)==door_binding::ParentHash(Of({0x4AF05BFE,0x7560F209,0x6B437243,0xA401A2F7,0xF83B9F33,0xEE88F36C})));
    assert(GateParent(heavy)==door_binding::ParentHash(Of({0x4AF05BFE,0x2248EB89,0xCB134BE8,0x15342DB6,0x61D5B90A,0xEE88F36C})));
    assert(GateParent(joe)&&GateParent(heavy)&&GateParent(joe)!=GateParent(heavy)&&GateParent(joe)!=0x4727195B);
    // A human, another archetype, no path: no eyes.
    assert(!GateParent(Of({0x4AF05BFE,0x7560F209,0xA401A2F7,0xB355218A,0xB360341C}))&&!GateParent(Of({0x4AF05BFE,0x1571CE30,0x12345678}))&&!GateParent(Of({0x1571CE30,0xB360341C}))&&!GateParent({}));
    // Calm: never. Aggressive on the host: once, after it has its eyes.
    {Eyes e;for(uint32_t t=1000;t<9000;t+=16)assert(!e.Due(1,1,true,t)&&!e.Due(kUnknown,1,true,t));assert(e.Due(2,1,true,9000));e.Turned(true);for(uint32_t t=9016;t<20000;t+=16)assert(!e.Due(2,1,true,t));}
    {Eyes e;assert(!e.Due(2,1,true,1000)&&!e.Due(2,1,true,1000+Eyes::kSettleMs-1)&&e.Due(2,1,true,1000+Eyes::kSettleMs));}
    // The game has done it itself here (a script, a loaded save): nothing to do, also when the replica is calm again later.
    {Eyes e;assert(!e.Due(2,2,true,1000)&&!e.Due(2,1,true,9000));}
    // Dead: dark by itself. Refused: again, not for ever.
    {Eyes e;assert(!e.Due(2,1,false,1000)&&!e.Due(2,1,false,9000));}
    {Eyes e;unsigned n=0;e.Due(1,1,true,0);for(uint32_t t=1000;t<60000;t+=16)if(e.Due(2,1,true,t)){++n;e.Turned(false);}assert(n==Eyes::kTries);}
    // A clock that wraps.
    {Eyes e;assert(!e.Due(2,1,true,0xFFFFFFF0u)&&e.Due(2,1,true,Eyes::kSettleMs));}
    puts("npc eyes ok");
}
