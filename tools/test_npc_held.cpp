// npc_held.h: when a character who waits for his release gets his place back.
#undef NDEBUG
#include "../src/game/npc_held.h"
#include <cassert>
#include <cstdio>
using namespace aimp::npc_held;
int main() {
    Look loose; loose.there = loose.own = true; const uint32_t t = 1000;
    { Policy p; assert(!p.Tick(loose, t) && !p.Tick(loose, t + kSettleMs - 1) && p.Tick(loose, t + kSettleMs)); assert(!p.Tick(loose, t + kSettleMs + 250) && p.Tick(loose, t + kSettleMs + kAgainMs)); }
    { Policy p; auto l = loose; l.playerM = 2; assert(!p.Tick(l, t) && !p.Tick(l, t + kSettleMs) && p.Tick(l, t + kBesideMs)); }                 // not from in front of a face at once
    for (auto stop : {&Look::released, &Look::holds, &Look::busy}) { Policy p; auto l = loose; l.*stop = true; for (uint32_t k = 0; k < 60000; k += 250) assert(!p.Tick(l, t + k)); }
    for (auto needed : {&Look::there, &Look::own}) { Policy p; auto l = loose; l.*needed = false; for (uint32_t k = 0; k < 60000; k += 250) assert(!p.Tick(l, t + k)); }
    { Policy p; auto l = loose; p.Tick(l, t); l.busy = true; p.Tick(l, t + 2900); l.busy = false; assert(!p.Tick(l, t + 3100) && !p.Tick(l, t + 6000) && p.Tick(l, t + 6100)); }   // the wait begins anew behind a scene
    { Policy p; auto l = loose; p.Tick(l, t); assert(p.Tick(l, t + 3000)); l.released = true; for (uint32_t k = 3250; k < 60000; k += 250) assert(!p.Tick(l, t + k)); assert(p.asked == 1); }
    std::puts("npc_held ok"); return 0;
}
