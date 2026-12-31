// The engine's clock and its debt (src/game/engine_clock.h): retail's own arithmetic (372FA0) beside it, so that the slow motion after a film drawn at
// 3000 frames a second shows without the correction and not with it.
#include "game/engine_clock.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
namespace {
namespace ec = aimp::engine_clock;
struct Engine {
    ec::Clock clock; double sum = 0, game = 0, real = 0; bool repair = true; unsigned repairs = 0;
    void Frame(double took, bool halted) {
        real += took; double debt = 0;
        if (repair && ec::Forgive(clock, real, sum, debt)) ++repairs;
        double step = ec::Due(clock, real, sum);
        if (step < 1.0 / 360) step = 1.0 / 360;
        else if (step > 0.25) { clock.offset = sum - real; clock.base = sum; step = 1.0 / 30; }
        sum += step; if (!halted) game += step;
    }
    double Play(double seconds, double frame) { const double g = game, r = real; while (real - r < seconds) Frame(frame, false); return (game - g) / (real - r); }
};
}
int main() {
    for (const double film : {1 / 3000.0, 1 / 1000.0, 1 / 400.0, 1 / 250.0, 1 / 60.0})
        for (const bool repair : {false, true}) {
            Engine e; e.repair = repair;
            assert(std::fabs(e.Play(10, 1 / 85.0) - 1) < .01);
            for (const double end = e.real + 63; e.real < end;) e.Frame(film, true);
            const double after = e.Play(5, 1 / 85.0);
            if (!repair && film < 1 / 380.0) assert(after < .3);          // 24 % of the speed, for minutes
            else assert(std::fabs(after - 1) < .03);
            if (film >= 1 / 250.0) assert(!e.repairs);                    // any film under this mod's limit: nothing to do
        }
    // Uneven frames owe a little now and then and pay it back by themselves.
    Engine e; for (int i = 0; i < 4000; ++i) e.Frame(i % 4 ? .001 : .030, false);
    assert(!e.repairs && std::fabs(e.game - e.real) < ec::kDebt);
    // A hitch above 250 ms is retail's own case.
    e.Frame(3, false); assert(!e.repairs && std::fabs(e.Play(5, 1 / 60.0) - 1) < .02);

    ec::Speed s; double ratio = -1; int windows = 0;
    for (int i = 0; i <= 1000; ++i) windows += s.Frame(i * .01, i * .0024, false, 5, ratio);
    assert(windows == 1 || windows == 2); assert(std::fabs(ratio - .24) < .01);
    ec::Speed halted; for (int i = 0; i <= 2000; ++i) assert(!halted.Frame(i * .01, i % 300 < 299 ? i * .01 : 0, i % 300 == 0, 5, ratio));   // a halt breaks the window
    puts("engine_clock: slow after a fast film without the correction, normal with it PASS");
}