// The own player's light and hands (src/game/own_equipment.h): when a new light is built, when an empty item slot is ended.
#include "game/own_equipment.h"
#include "game/inventory_held.h"
#include <cassert>
#include <map>
#include <cstdio>
using namespace aimp::own_equipment;
int main(){
    {Lasts l;assert(!l.Step(true,0,1000)&&l.since==1&&!l.Step(true,1000,1000)&&l.Step(true,1001,1000)&&!l.Step(false,1002,1000)&&!l.Step(true,5000,1000));
     Lasts w;assert(!w.Step(true,0xFFFFFFF0u,100)&&w.Step(true,0x60u,100));}
    {   // Slot 9 or the take-out mark, no item there and none on its way. The current item says nothing: it may be the one that never came.
        Hands h;assert(!h.Empty());h.slot=9;assert(h.Empty());h.slot=1;h.redraw=1;assert(h.Empty());h.current=5;assert(h.Empty());
        for(auto part:{&Hands::drawn,&Hands::item,&Hands::pendingFlag}){Hands x=h;x.*part=1;assert(!x.Empty());}
        Hands x=h;x.asked=1;assert(!x.Empty());x=h;x.busy=true;assert(!x.Empty());x=h;x.redraw=0;assert(!x.Empty());}
    {   // A light that is gone for a second: a new one, not twice within 10 s, five times in a world.
        Rebuild r;uint32_t t=100;assert(!r.Step(false,1,t)&&!r.Step(true,1,t)&&!r.Step(true,1,t+kDeadMs-1)&&r.Step(true,1,t+kDeadMs)&&!r.Step(true,1,t+kDeadMs+1));
        t+=kDeadMs;assert(!r.Step(true,1,t+5000));unsigned built=1;for(uint32_t at=t;at<t+600000;at+=100)built+=r.Step(true,1,at);
        assert(built==kBuildsPerWorld);
        assert(!r.Step(true,2,t+600000)&&r.Step(true,2,t+600000+kDeadMs)&&r.built==1);}   // another world counts anew
    {   // An item that no row of this inventory has: its old pointer names an empty row or another item's; only a row that has it counts.
        std::map<uintptr_t,uint32_t> memory;const auto word=[&](uintptr_t at){return memory[at];};
        assert(aimp::inventory_held::RowFree(0x1000,word));memory[0x104C]=0x5000;assert(aimp::inventory_held::RowFree(0x1000,word));
        memory[0x5000]=0x2000;assert(aimp::inventory_held::RowFree(0x1000,word));memory[0x5000]=0x1000;assert(!aimp::inventory_held::RowFree(0x1000,word));}
    std::puts("own equipment: light and hands PASS");return 0;
}
