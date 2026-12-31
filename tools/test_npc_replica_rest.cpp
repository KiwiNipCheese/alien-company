#include "game/npc_replica_rest.h"
#include <cassert>
#include <cstdio>
using namespace aimp;
int main() {
    const float chair[3]{7.35f, 18.45f, 71.54f}, elsewhere[3]{9.0f, 18.26f, 71.54f}, sways[3]{7.45f, 18.45f, 71.5f};
    npc_replica_rest::Landings l;
    assert(!l.Rests(chair, .93f));
    l.SetDown(chair); assert(!l.Rests(chair, .93f));
    l.SetDown(sways); assert(!l.Rests(chair, .93f));
    l.SetDown(chair); assert(l.Rests(chair, .93f) && l.Rests(sways, .93f));      // the third time: it stays
    assert(!l.Rests(chair, 2.5f));                                                // too far off to be "beside"
    assert(!l.Rests(elsewhere, .9f));                                             // its host has gone: the drive follows again
    l.SetDown(elsewhere); assert(!l.Rests(elsewhere, .9f) && !l.Rests(chair, .9f));
    l.SetDown(elsewhere); l.SetDown(elsewhere); assert(l.Rests(elsewhere, .9f));
    l.Stays(); assert(!l.Rests(elsewhere, .9f));                                  // it could stand there after all
    // The live case, a look every 500 ms for four minutes: 480 times before, three now.
    npc_replica_rest::Landings p; unsigned set = 0;
    for (unsigned i = 0; i < 480; ++i) if (!p.Rests(chair, .93f)) { p.SetDown(chair); ++set; }
    assert(set == 3);
    // A host that walks on: every place is another one, nothing rests.
    npc_replica_rest::Landings w;
    for (unsigned i = 0; i < 20; ++i) { const float at[3]{float(i) * .8f, 0, 0}; assert(!w.Rests(at, .9f)); w.SetDown(at); }
    std::puts("npc_replica_rest ok");
}
