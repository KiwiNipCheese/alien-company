// Harder for two, by the game's own difficulty sets (src/game/coop_difficulty_policy.h).
#include "game/coop_difficulty_policy.h"
#include <cassert>
#include <cstdio>
using namespace aimp::coop_difficulty;
int main() {
    // The game's numbers, in its own order: EASY, MEDIUM, HARD, NIGHTMARE, NOVICE.
    const float dealt[] = {0.45f, 0.70f, 1.00f, 1.25f, 0.33f}, menaces[] = {-2, -1, 0, 1, -3}, near_[] = {10, 5, 0, 0, 15};
    const auto of = [](const float (&v)[5]) { return [&v](unsigned s) { return v[s]; }; };
    const auto is = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    // Level 0 changes nothing, on any difficulty.
    for (unsigned s = 0; s < kSets; ++s) assert(Harder(s, Steps(0), of(dealt)) == dealt[s] && Harder(s, Steps(0), of(menaces)) == menaces[s]);
    // On MEDIUM: half way to HARD, HARD, NIGHTMARE.
    assert(is(Harder(1, Steps(1), of(dealt)), 0.85f) && is(Harder(1, Steps(2), of(dealt)), 1.00f) && is(Harder(1, Steps(3), of(dealt)), 1.25f));
    assert(is(Harder(1, Steps(1), of(menaces)), -0.5f) && is(Harder(1, Steps(3), of(menaces)), 1));
    // NOVICE is the easiest although it is the last: its next one is EASY.
    assert(is(Harder(4, Steps(2), of(dealt)), 0.45f) && is(Harder(4, Steps(3), of(dealt)), 0.70f) && is(Harder(4, Steps(2), of(near_)), 10));
    // Past NIGHTMARE: half of its own last step, no more.
    assert(is(Harder(3, Steps(2), of(dealt)), 1.375f) && is(Harder(2, Steps(3), of(dealt)), 1.375f) && is(Harder(3, Steps(3), of(dealt)), 1.50f));
    // Every level is at least as hard as the one before, whatever the difficulty.
    for (unsigned s = 0; s < kSets; ++s) for (int l = 1; l <= 3; ++l) {
        assert(Harder(s, Steps(l), of(dealt)) > Harder(s, Steps(l - 1), of(dealt)));
        assert(Harder(s, Steps(l), of(near_)) <= Harder(s, Steps(l - 1), of(near_)));
    }
    assert(Steps(-5) == 0 && Steps(9) == 2.0f && Harder(7, 1.0f, [](unsigned) { return 3.0f; }) == 3.0f);
    // A table that is something else is left alone.
    float row[kNpc]{}; assert(!PlausibleRow(row)); row[kDealt] = 0.7f; row[kReceived] = 1.45f; assert(PlausibleRow(row)); row[3] = 1e9f; assert(!PlausibleRow(row));
    std::puts("coop difficulty: ok"); return 0;
}
