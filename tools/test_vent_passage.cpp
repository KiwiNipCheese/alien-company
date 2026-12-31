// The barrier in a wall vent's opening with two players (src/game/vent_passage.h).
#include "game/vent_passage.h"
#include <cassert>
#include <cstdio>
using namespace aimp::vent_passage;
int main() {
    constexpr uint32_t V = 0xA40364A0u, W = 0xB51AC0D7u; Act a[4];
    {   // The copy comes back from the tube: away at once, up again a second after it reached the box outside.
        Passages p; assert(p.Take(100, a, 4) == 0);
        p.Event(kInner, V, true, true, 1000); assert(p.Take(1000, a, 4) == 1 && a[0].parent == V && a[0].away); assert(!p.Take(1016, a, 4));
        p.Event(kOuter, V, true, true, 2000); assert(!p.Take(2000 + kOutMs - 1, a, 4)); assert(p.Take(2000 + kOutMs, a, 4) == 1 && !a[0].away && !p.Take(9000, a, 4));
        p.Event(kOuter, V, true, false, 9100); assert(p.Take(9100, a, 4) == 1 && a[0].away);          // back into the opening
        p.Event(kInner, V, true, false, 9900); assert(p.Take(9900, a, 4) == 1 && !a[0].away); }
    {   // Both come out, the own player first: its "up" is held back while the copy is behind it, and made good afterwards.
        Passages p; p.Event(kInner, V, false, true, 10); assert(!p.Take(10, a, 4)); p.Event(kInner, V, true, true, 500); assert(p.Take(500, a, 4) == 1 && a[0].away);
        p.Event(kOuter, V, false, true, 900); assert(p.Holds(kOuterFilter, V, kEntered) && !p.Holds(kOuterFilter, W, kEntered) && !p.Holds(kOuterFilter, V, 1) && !p.Holds(kInner, V, kEntered) && p.held == 1);
        p.Event(kOuter, V, true, true, 1500); assert(p.Take(1500 + kOutMs, a, 4) == 1 && !a[0].away && !p.Holds(kOuterFilter, V, kEntered)); }
    {   // The copy out first, the own player in the opening: nothing shuts before it.
        Passages p; p.Event(kInner, V, true, true, 10); assert(p.Take(10, a, 4) == 1); p.Event(kOuter, V, true, true, 100); p.Event(kInner, V, false, true, 300);
        assert(!p.Take(5000, a, 4)); p.Event(kOuter, V, false, true, 5100); assert(p.Take(5200, a, 4) == 1 && !a[0].away); }
    {   // The two boxes in either order within one frame (a teleport): the copy before the vent leaves the barrier up after a second.
        for (int order = 0; order < 2; ++order) { Passages p; p.Event(order ? kOuter : kInner, V, true, true, 50); p.Event(order ? kInner : kOuter, V, true, true, 50);
            assert(p.Take(50, a, 4) == 1 && a[0].away); assert(p.Take(50 + kOutMs, a, 4) == 1 && !a[0].away); } }
    {   // The copy goes away in the opening; other boxes; no parent; more vents than there is room for.
        Passages p; p.Event(kInner, V, true, true, 10); p.Take(10, a, 4); p.CopyGone(); assert(p.Take(20, a, 4) == 1 && !a[0].away);
        p.Event(0x1234u, V, true, true, 30); p.Event(kInner, 0, true, true, 30); assert(!p.Take(30, a, 4));
        for (uint32_t i = 1; i <= 20; ++i) p.Event(kInner, i, true, true, 40); unsigned n = 0, all = 0; while ((n = p.Take(40, a, 4)) != 0) all += n; assert(all == Passages::kMost); p.Reset(); assert(!p.Take(50, a, 4)); }
    std::puts("vent passage: ok"); return 0;
}
