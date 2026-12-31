#include "game/npc_walk_ahead.h"
#include <cstdio>
#include <limits>
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
using namespace aimp::npc_walk_ahead;
int main() {
    const float alien[kRows] = {.5f, 1.4f, 2.6f, 3.9f}, joe[kRows] = {.1f, .2f, .2f, .3f};
    CHECK(std::fabs(Distance(alien, true) - 4.9f) < .001f);
    CHECK(Distance(alien, false) == kBefore);                    // the option at 0: as before
    CHECK(Distance(joe, true) > .3f);
    const float none[kRows]{}; CHECK(Distance(none, true) >= kBefore);
    const float bad[kRows] = {1, 2, std::numeric_limits<float>::quiet_NaN(), 1}, wild[kRows] = {1, 2, 1e9f, 1}, minus[kRows] = {1, -1, 1, 1};
    CHECK(Distance(bad, true) == kBefore); CHECK(Distance(wild, true) == kBefore); CHECK(Distance(minus, true) == kBefore);
    Gaps g;
    CHECK(!g.Step(100)); CHECK(!g.Step(650)); CHECK(g.Step(800)); CHECK(!g.Step(1000));
    CHECK(g.steps == 4 && g.doubled == 1);
    g.Minute(); CHECK(g.steps == 0 && g.doubled == 0); CHECK(g.Step(1100));      // a pair over the end of the minute is still one
    Gaps late; CHECK(!late.Step(0xFFFFFFF0u)); CHECK(late.Step(0x20));            // the clock runs over
    std::printf("npc_walk_ahead: ok\n"); return 0;
}
