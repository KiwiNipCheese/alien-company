// A first load whose characters never come (src/game/load_watch_policy.h): what it waits for, and when that is said.
#include "game/load_watch_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
int main() {
    using namespace aimp::load_watch;
    {   // In the engine's own order.
        Record r; r.flag = true; r.players = 1; assert(Reason(r) == Waits::NothingNamed);
        r.named = true; assert(Reason(r) == Waits::Model); r.model = true; assert(Reason(r) == Waits::Animations); r.animations = true; assert(Reason(r) == Waits::SharedAnimations);
        r.shared = true; assert(Reason(r) == Waits::ScriptObject);
        r.flag = false; assert(Reason(r) == Waits::Acknowledgement); r.acknowledged = 1; assert(Reason(r) == Waits::Body); r.acknowledged = 2; assert(Reason(r) == Waits::TooManyAcknowledgements);
        for (int i = 0; i <= int(Waits::Unread); ++i) assert(std::strlen(Name(Waits(i))) > 5);
    }
    {   // An ordinary load, the longest that ever ended by itself, and one that does not end.
        Watch w; for (uint64_t t = 0; t < 22500; t += 33) assert(!w.Step(1, 9, 0, t)); assert(!w.Step(1, 9, 1, 22500) && w.over && !w.Ms(22500));
        for (uint64_t t = 22500; t < 300000; t += 500) assert(!w.Step(1, 3, 1, t) && !w.Step(1, 3, 0, t));      // afterwards one that is late, or bodies that go, are nothing
        unsigned n = 0; uint64_t at[4]{}; for (uint64_t t = 300000; t < 500000; t += 33) if (w.Step(2, 9, 0, t)) at[n++] = t - 300000;
        assert(n == 3 && at[0] >= 30000 && at[0] < 30050 && at[1] >= 60000 && at[1] < 60050 && at[2] >= 100000 && at[2] < 100050);
        assert(w.Step(3, 9, 0, 500000) == false && !w.Step(3, 0, 0, 520000) && !w.Step(3, 9, 0, 540000) && w.Ms(540000) == 0);        // nothing asked for: it begins anew
    }
    {   // A game that stood still for a minute says it once, not three times.
        Watch w; assert(!w.Step(1, 9, 0, 0) && w.Step(1, 9, 0, 70000) && !w.Step(1, 9, 0, 70033) && w.Step(1, 9, 0, 100001) && !w.Step(1, 9, 0, 999999));
    }
    std::puts("load watch: ok");
}
