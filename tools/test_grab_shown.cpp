#include "net/grab_shown.h"
#include "game/grab_gate.h"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace aimp;
using grab_shown::Grab;
using Do = grab_shown::Ledger::Do;
static unsigned asked = 0;
static bool Answer(uintptr_t victim, uintptr_t by) { ++asked; return victim == 5 && by == 7; }
int main() {
    constexpr uint32_t kLimit = 2242;
    const Grab a{0x1000, 0x2000, 7}, next{0x1000, 0x2000, 8}, none{};       // the same memory, the next attack
    {   // Shown: the outcome falls once, a round trip late.
        grab_shown::Ledger l;
        assert(!l.Keeps(none, true, false, 0));
        assert(l.Keeps(a, true, false, 1000) && l.Waits(a.attacker) && l.Keeps(a, true, false, 1010));
        assert(l.Step(a.attacker, a, false, false, 1100, kLimit) == Do::Nothing);
        assert(l.Step(0x3000, {0x3000, 0x4000, 1}, true, false, 1100, kLimit) == Do::Nothing);      // somebody else's
        assert(l.Step(a.attacker, a, true, false, 1240, kLimit) == Do::Falls && l.waitedMs == 240 && !l.Waits(a.attacker));
        assert(!l.Keeps(a, true, true, 1240));                              // and the late blow itself is let through
        assert(l.Step(a.attacker, a, true, false, 1250, kLimit) == Do::Nothing);
    }
    {   // Shown before it kills: nothing waits.
        grab_shown::Ledger l; assert(!l.Keeps(a, true, true, 1000) && !l.Waits(a.attacker));
    }
    {   // "Cannot", or no word in time: no outcome, however often its action still strikes on its way out. The next grab counts again.
        grab_shown::Ledger l;
        assert(l.Keeps(a, true, false, 1000) && l.Refuse(a) && !l.Waits(a.attacker));
        assert(l.Keeps(a, true, false, 1100) && !l.Waits(a.attacker) && l.Keeps(a, true, true, 1200) && l.Keeps(a, false, false, 1200));
        assert(l.Step(a.attacker, a, true, true, 9000, kLimit) == Do::Nothing);
        assert(l.Step(a.attacker, none, false, false, 9100, kLimit) == Do::Nothing);
        assert(!l.Keeps(a, false, false, 9200));                            // forgotten once it had left that action
        assert(l.Keeps(next, true, false, 9300) && l.Step(next.attacker, next, true, false, 9400, kLimit) == Do::Falls);
    }
    {   // The refusal comes before the kill.
        grab_shown::Ledger l; assert(!l.Refuse(a) && l.Keeps(a, true, false, 1000) && !l.Waits(a.attacker));
        assert(l.Keeps(next, true, false, 1100) && l.Waits(a.attacker));    // another grab of the same Alien is another grab
    }
    {   // The grab ends without a word (the Alien burnt, dead, gone): void.
        grab_shown::Ledger l; l.Keeps(a, true, false, 1000);
        assert(l.Step(a.attacker, none, false, false, 1100, kLimit) == Do::Void && !l.Waits(a.attacker));
        l.Keeps(a, true, false, 2000); assert(l.Step(a.attacker, next, true, false, 2100, kLimit) == Do::Void);
    }
    {   // Nobody tells the friend of its grabs: as before the option. Its row goes in the middle: it falls after the limit, so nobody is stuck in it for good.
        grab_shown::Ledger l; assert(!l.Keeps(a, false, false, 1000));
        l.Keeps(a, true, false, 0xFFFFFF00u);                               // over the clock's wrap
        assert(l.Step(a.attacker, a, false, true, 0xFFFFFF00u + kLimit, kLimit) == Do::Nothing);
        assert(l.Step(a.attacker, a, false, true, 0xFFFFFF01u + kLimit, kLimit) == Do::Falls);
        l.Keeps(a, true, false, 1); l.Refuse(next); l.Reset(); assert(!l.Waits(a.attacker) && !l.Keeps(next, false, false, 2));
    }
    // Vents: only an Alien outside and a victim inside.
    assert(grab_shown::OutOfReach(true, true, false) && !grab_shown::OutOfReach(true, true, true) && !grab_shown::OutOfReach(true, false, false) &&
           !grab_shown::OutOfReach(false, true, false));
    // The gauge: level 2 is 1500, it falls by 100 a second; at its level for exactly the rest, never above level 3 (3000), never lowered.
    const auto more = [](float now) { return grab_shown::Retreat(now, 1500.f, 100.f, 4000); };
    assert(std::fabs(more(0) - 1900.f) < .01f && std::fabs(more(1000) - 900.f) < .01f && more(1900) == 0 && more(5000) == 0 && grab_shown::Retreat(0, 0, 100, 4000) == 0);
    // The gate says no until somebody answers.
    assert(!grab_gate::Keeps(5, 7)); grab_gate::keeps = &Answer;
    assert(grab_gate::Keeps(5, 7) && !grab_gate::Keeps(5, 8) && !grab_gate::Keeps(0, 7) && !grab_gate::Keeps(5, 0) && asked == 2);
    std::puts("grab_shown ok");
}
