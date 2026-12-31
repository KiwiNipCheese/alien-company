// The second Alien and the user's saves (src/game/second_alien_policy.h).
#include "game/second_alien_policy.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp::second_alien;
int main() {
    // Only what no script ever spawns; the story's own Aliens of the same missions are never touched.
    assert(SpareIndex(0xB360341C, 0x183B2F86) == 1 && SpareIndex(0xB360341C, 0xB64CF528) == 0 && SpareIndex(0xB360341C, 0xF314C745) == 2);
    for (const uint32_t story : {0x137AE874u, 0x19D0FF24u, 0x53F20C5Eu, 0x650D983Au, 0x636C841Du, 0u}) assert(SpareIndex(0xB360341C, story) < 0);
    for (const auto& m : kMissions) assert(SpareIndex(kAlienLeaf, m.spare) >= 0 && SpareIndex(kAlienLeaf, m.story) < 0);
    assert(SpareIndex(0, 0) < 0 && SpareIndex(0x137AE874, 0x183B2F86) < 0);

    // No spare: no save ever waits, not even one frame.
    {SaveHold h; for (uint32_t t = 0; t < 100; ++t) assert(h.Ask(t, false) == Save::Go && !h.holding);}
    // It waits while the spare is there and goes in the very frame it is gone. The clock may wrap meanwhile.
    for (const uint32_t start : {1000u, 0u, 0xFFFFFFF0u}) {
        SaveHold h; for (uint32_t t = 0; t < 300; t += 16) assert(h.Ask(start + t, true) == Save::Wait);
        assert(h.holding && h.Ask(start + 320, false) == Save::Go && !h.holding);
        // The next save counts from its own beginning.
        assert(h.Ask(start + 90000, true) == Save::Wait && h.Ask(start + 90000 + kMaxHoldMs - 1, true) == Save::Wait);
        // A save is never lost over it.
        assert(h.Ask(start + 90000 + kMaxHoldMs, true) == Save::GaveUp && !h.holding);
        assert(h.Ask(start + 200000, true) == Save::Wait);
    }

    // A spare out of a save goes after half a second; one the mod has spawned itself stays; a guest touches nothing.
    {Leftover l; assert(!l.Due(1000, 1, true, false, false) && !l.Due(1000 + kSettleMs - 1, 1, true, false, false) && l.Due(1000 + kSettleMs, 1, true, false, false));}
    {Leftover l; for (uint32_t t = 0; t < 60000; t += 100) assert(!l.Due(t, 1, true, true, false) && !l.Due(t, 1, true, false, true) && !l.Due(t, 0, true, false, false));}
    // Spawned by the mod, saved, loaded: in the new world it is nobody's any more, and the settling starts anew.
    {Leftover l; assert(!l.Due(5000, 1, true, true, false)); assert(!l.Due(9000, 2, true, false, false) && l.Due(9000 + kSettleMs, 2, true, false, false));}
    {Leftover l; assert(!l.Due(0, 1, true, false, false)); assert(!l.Due(kSettleMs, 2, true, false, false));}
    // A guest whose session ends has the host's in its world: it goes too.
    {Leftover l; assert(!l.Due(0, 3, true, false, true) && !l.Due(100, 3, true, false, false) && l.Due(100 + kSettleMs, 3, true, false, false));}
    // Both loaded an old save and the host took its own out: the friend's goes after 6 s of play. A replica that binds in time stays.
    {Leftover l; assert(!l.Due(0, 1, true, false, true, kGuestSettleMs)); assert(!l.Due(100, 1, true, false, false, kGuestSettleMs) && !l.Due(100 + kGuestSettleMs - 1, 1, true, false, false, kGuestSettleMs) && l.Due(100 + kGuestSettleMs, 1, true, false, false, kGuestSettleMs));}
    {Leftover l; assert(!l.Due(0, 1, true, false, false, kGuestSettleMs)); for (uint32_t t = 4000; t < 60000; t += 500) assert(!l.Due(t, 1, true, false, true, kGuestSettleMs));}
    // Gone in between: a new one is a new sight.
    {Leftover l; assert(!l.Due(0, 1, true, false, false) && !l.Due(400, 1, false, false, false) && !l.Due(600, 1, true, false, false));}
    // Everywhere: not where the story has one, not before its first one; no pair twice, none that is a spare or a story's own.
    for (const int m : {0, 10, 21, 41, 42, 49, 62, 71, 101, 142, 301, 331, 999}) assert(!EverywhereMission(m));
    for (const int m : {61, 91, 121, 131, 160, 161, 211, 212, 221, 251, 253}) assert(EverywhereMission(m));
    for (unsigned i = 0; i < kEverywhereCount; ++i) { assert(SpareIndex(kAlienLeaf, kEverywhere[i].parent) < 0); for (const auto& m : kMissions) assert(m.story != kEverywhere[i].parent);
        for (unsigned j = 0; j < i; ++j) assert(kEverywhere[j].parent != kEverywhere[i].parent); }
    for (const auto& p : kVentPlaces) { bool named = false; for (const auto& e : kEverywhere) named = named || e.parent == p.parent; assert(named); }
    std::puts("second alien policy: ok"); return 0;
}
