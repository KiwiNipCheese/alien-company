// The second leg-up for the second player (game/second_turn.h).
#include "game/second_turn.h"
#include <cstdio>
using namespace aimp::second_turn;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
int main() {
    CHECK(Candidate(0xFC7987B5u, 0xFE677987u) == &Turns[0]);
    CHECK(!Candidate(0xFC7987B5u, 0x858E05D8u));          // his start is nobody's turn
    CHECK(!Candidate(0x1CF00940u, 0xFE677987u));
    CHECK(Again(true, true, false, 0));                    // the host is up, the friend below
    CHECK(Again(true, false, true, 0));                    // the other way round
    CHECK(!Again(true, true, true, 1));                    // both are up: he goes on
    CHECK(!Again(true, false, false, 0));                  // nobody went: not ours
    CHECK(!Again(false, true, false, 0));                  // alone, or not the host: retail
    CHECK(!Again(true, true, false, kMost));               // never for ever
    Owed o; const float up = -13.3f, below = -15.5f, level = Turns[0].level;
    CHECK(below < level && level < up);
    CHECK(!o.Step(true, false, false, 0, level, 1000) && !o.freeAt);                     // nothing was held back
    o.Hold(); for (uint32_t now = 1000; now < 200000; now += 500) CHECK(!o.Step(true, false, true, below, level, now));   // the friend is below: he waits
    CHECK(!o.Step(true, false, false, 0, level, 200000) && !o.Step(true, false, false, 0, level, 207000));                 // gone, not yet for long
    CHECK(!o.Step(true, false, true, below, level, 207500));                             // back, and below
    CHECK(!o.Step(true, false, true, up, level, 210000) && !o.Step(true, false, true, up, level, 217000) && o.Step(true, false, true, up, level, 218000));
    CHECK(!o.on && !o.Step(true, false, false, 0, level, 400000));                       // once
    o.Hold(); CHECK(!o.Step(true, true, true, up, level, 1000) && !o.Step(true, true, true, up, level, 90000) && o.on);     // the friend goes up: he ends it himself
    o.Hold(); CHECK(!o.Step(false, false, false, 0, level, 1000) && !o.Step(false, false, false, 0, level, 90000));        // the host is the one below
    o.Hold(); CHECK(!o.Step(true, false, false, 0, level, 0xFFFFFF00u) && o.Step(true, false, false, 0, level, 0x00002000u));   // the clock's end

    // The place where the lift sets a player down. Every point below was measured in the game.
    const Place& p = Places[0]; const float lv = Turns[0].level;
    CHECK(PlaceOf(p.boxLeaf, p.boxParent) == 0 && PlaceOf(p.boxLeaf, 1) == -1 && PlaceOf(0, p.boxParent) == -1);
    const float stuck[2][3] = {{73.557f, -13.186f, 21.211f}, {73.571f, -13.186f, 21.227f}};
    for (const auto& s : stuck) CHECK(Outside(p, s, lv));
    const float fine[][3] = {{74.094f, -13.188f, 22.067f}, {73.486f, -13.227f, 22.966f}, {73.004f, -13.270f, 24.543f}, {74.790f, -13.348f, 22.768f},     // set down, on the ledge
                             {72.528f, -15.164f, 21.911f}, {72.0f, -14.4f, 19.9f}, {70.969f, -15.279f, 19.976f}, {84.623f, -12.870f, 46.964f}};           // before the lift, and far away
    for (const auto& f : fine) CHECK(!Outside(p, f, lv));
    for (const auto& f : p.floors) {
        const float x = f[0] - p.at[0], z = f[2] - p.at[2], side = x * p.cosine - z * p.sine, ahead = x * p.sine + z * p.cosine;
        CHECK(!Outside(p, f, lv) && f[1] > lv && (ahead > 1.2f || side < -1.2f)); }                                                                    // clear of box and barrier
    CHECK(Floor(p, false, p.floors[0]) == p.floors[0] && Floor(p, true, p.floors[0]) == p.floors[1] && Floor(p, true, p.floors[1]) == p.floors[0]);

    // The box as the script sees it: `shut` once an exit reaches it. count: trigger_policy.h Count, who stands in it.
    struct Game { Ledge l; unsigned in = 0; bool up[2]{}, shut = false; int enters = 0;
        bool One() const { return up[0] != up[1]; }
        void Enter(int who) { const bool passes = !in; in |= 1u << who; if (!l.Keeps(true, passes, One()) && passes) ++enters; }
        void Exit(int who) { in &= ~(1u << who); const bool passes = !in; if (!l.Keeps(false, passes, One()) && passes) shut = true; } };
    for (int first = 0; first < 2; ++first) {
        const int second = 1 - first;
        Game live; live.Enter(first); live.up[first] = true; live.Exit(first);              // the first one walks off
        CHECK(!live.shut && live.l.held);                                                   // 0.10.34 shut it here, under the second one's feet
        live.Enter(first); live.Exit(first); CHECK(!live.shut);                             // it looks over the edge again
        live.Enter(second); live.up[second] = true; CHECK(!live.shut);
        live.Exit(second); CHECK(live.shut && !live.l.held && live.enters == 1);            // now the others may climb: one enter, one exit
        Game crowd; crowd.Enter(first); crowd.up[first] = true; crowd.Enter(second); crowd.up[second] = true;       // the first one never moved
        crowd.Exit(second); CHECK(!crowd.shut); crowd.Exit(first); CHECK(crowd.shut && crowd.enters == 1);
        Game mid; mid.Enter(first); mid.up[first] = true; mid.Enter(second); mid.Exit(first); CHECK(!mid.shut);     // it walks off during the other one's lift
        mid.up[second] = true; mid.Exit(second); CHECK(mid.shut); }
    Game solo; solo.Enter(0); solo.Exit(0); CHECK(solo.shut);                               // alone: retail
    // The friend is gone, or stands above already: the exit is given after 8 s, never while somebody stands there, and once.
    Ledge g; CHECK(g.Keeps(false, true, true) && g.held);
    CHECK(!g.Release(true, true, false, true, -15.2f, lv, 1000) && !g.Release(true, true, false, true, -15.2f, lv, 90000));     // below: waited for
    CHECK(!g.Release(true, true, false, false, 0, lv, 100000) && !g.Release(false, true, false, false, 0, lv, 107000) && !g.Release(true, true, false, false, 0, lv, 108500));
    CHECK(g.Release(true, true, false, false, 0, lv, 116500) && !g.held && !g.Release(true, true, false, false, 0, lv, 200000));
    Ledge b; CHECK(b.Keeps(false, true, true)); CHECK(!b.Release(true, true, true, true, -13.2f, lv, 1000) && b.Release(true, true, true, true, -13.2f, lv, 9000));   // both up, no word from the box
    Ledge f; CHECK(f.Keeps(false, true, true)); CHECK(!f.Release(true, false, true, false, 0, lv, 1000) && !f.Release(true, false, true, false, 0, lv, 90000));      // the host is below: he is lifted next
    // Set back: only once up, only after a while, again after a second, four times at most.
    Rescue r; CHECK(!r.Step(false, true, 1000) && !r.Step(false, true, 9000));
    CHECK(!r.Step(true, true, 10000) && !r.Step(true, true, 10600) && r.Step(true, true, 10700) && !r.Step(true, true, 11000) && r.Step(true, true, 11700));
    r.Taken(); CHECK(!r.Step(true, false, 12000) && !r.Step(true, true, 13000) && r.Step(true, true, 13700));
    r.Taken(); r.Taken(); r.Taken(); CHECK(!r.Step(true, true, 20000) && !r.Step(true, true, 30000));
    std::printf(failures ? "second_turn: %d failed\n" : "second_turn: ok\n", failures);
    return failures ? 1 : 0;
}
