#include "game/exit_waits.h"
#include <cassert>
#include <cstdio>
using namespace aimp::exit_waits;

int main(){
    assert(TakesAway(0x2FF239BE,0x5F472BEB)&&TakesAway(0xCEA869BC,0xEFD4F4D9)&&!TakesAway(0xFFA484A0,0x5F472BEB)&&!TakesAway(0x2FF239BE,0x30B2F915));
    Own own;assert(!own.In(5));
    own.See(true,1000);own.See(true,1016);assert(own.In(1016)&&own.In(1016+kAfterMs-1)&&!own.In(1016+kAfterMs));
    own.See(false,1100);assert(own.In(1100));own.See(false,1016+kAfterMs);assert(!own.In(1016+kAfterMs)&&!own.seen);
    {Own wrap;wrap.See(true,0xFFFFFFF0u);assert(wrap.In(0x10)&&!wrap.In(0xFFFFFFF0u+kAfterMs));}
    // Only a way out that takes something away, only while the own scene runs, never beyond the limit.
    assert(Waits(true,false,true,0)&&Waits(true,false,true,kLimitMs-1)&&!Waits(true,false,true,kLimitMs));
    assert(!Waits(false,false,true,0)&&!Waits(true,true,true,0)&&!Waits(true,false,false,0));
    // Others go past it, its own volume's events stay behind it, and the order of the rest is kept.
    struct E {int volume;bool waits;};
    const auto next=[](const E* e,unsigned n){return Next(n,[&](unsigned i){return e[i].waits;},[&](unsigned i,unsigned j){return e[i].volume==e[j].volume;});};
    const E a[]={{1,true},{1,false},{2,false},{3,false}};assert(next(a,4)==2&&next(a,2)==2&&next(a,0)==0);
    const E b[]={{2,false},{1,true}};assert(next(b,2)==0);
    const E c[]={{1,true},{2,true},{2,false},{1,false}};assert(next(c,4)==4);
    std::puts("exit waits: ok");
}