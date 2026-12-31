// held_source.h: when a player whom its level holds is sent from its body.
#undef NDEBUG
#include "../src/game/held_source.h"
#include <cassert>
#include <cstdio>
using namespace aimp::held_source;
int main() {
    Look l; l.playing = true; l.action = kWalks; l.since = 10000;
    // The friend is in at 10000, the last sample came before that: silent from the start, sent after kSilentMs, for as long as it lasts.
    l.native = 9900; assert(!Sends(l, 10000) && !Sends(l, 10000 + kSilentMs - 1) && Sends(l, 10000 + kSilentMs) && Sends(l, 400000));
    l.native = 0; assert(!Sends(l, 10100) && Sends(l, 10000 + kSilentMs));                     // no sample ever in this game
    // It plays: a sample every frame, down to 5 fps. Then its level holds it, then lets it go.
    for (uint32_t t = 20000; t < 60000; t += 200) { l.native = t; assert(!Sends(l, t) && !Sends(l, t + 199)); }
    assert(Sends(l, l.native + kSilentMs)); l.native += kSilentMs; assert(!Sends(l, l.native));
    l.native = 20000; l.action = kAuthored; assert(Sends(l, 30000));
    // Not ours: a grab or a death, a cupboard, nobody there, not in yet (the admission has its own rule).
    l.action = 0xEAE278; assert(!Sends(l, 30000)); l.action = 0; assert(!Sends(l, 30000)); l.action = kWalks;
    l.hiding = true; assert(!Sends(l, 30000)); l.hiding = false; l.playing = false; assert(!Sends(l, 30000)); l.playing = true; l.since = 0; assert(!Sends(l, 30000));
    // The clock runs over.
    l.since = 0xFFFFFF00u; l.native = 0xFFFFFF80u; assert(!Sends(l, 0xFFFFFFF0u) && Sends(l, 0x00000400u));
    std::puts("held_source ok"); return 0;
}
