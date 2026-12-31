#pragma once
#include <cstdint>
#include <string>

// The engine's clock and its debt: slow motion after a film.
//
// Retail AI.exe dde66521..., RVAs. 3DDAE0 runs once per frame: real time since the start (QueryPerformanceCounter) goes to 373050, or to 373280 while the
// world is halted ([12F194C]+4 & 179FF; a film is bit 10). Both ask 372FA0 (clock 12410E0, seconds, flag) for the frame's step:
//     due  = (seconds + offset[+10] - base[+18]) * rate[+8] + base - 12410B0        (12410B0: the clock's own sum of all steps)
//     step = due, but at least 1/360 s (EF3298) and at most 1/4 s; a due above 1/4 s sets offset and base anew, so that nothing is caught up.
// There is no such thing for the other direction. A frame shorter than 1/360 s adds more than it took: a film drawn at 3000 frames a second (no vsync, a halted
// world costs nothing) puts 12410B0 minutes ahead of the real time, and from then on `due` is below zero and every step is 1/360 s until the real time has
// caught up: 24 % of the normal speed at 85 frames a second, for longer than ten minutes. At 60 frames a second (vsync) no debt arises.
// The scale the engine also knows (12410C8, switched by 12410D8) is only ever switched off (3468D0); nothing in AI.exe switches it on.
//
// Here: a debt above kDebt is forgiven the way retail forgives the opposite, by setting offset and base anew.
namespace aimp {
namespace engine_clock {
constexpr double kDebt = 0.05;           // seconds; what single short frames owe is paid back within a few frames, as in retail
struct Clock { double rate = 1, offset = 0, base = 0; };
inline double Due(const Clock& c, double seconds, double sum) { return (seconds + c.offset - c.base) * c.rate + c.base - sum; }
// True: the clock is ahead of the real time by more than kDebt; `c` is set so that the next step counts from now.
inline bool Forgive(Clock& c, double seconds, double sum, double& debt) {
    const double due = Due(c, seconds, sum);
    if (!(due < -kDebt) || !(c.rate > 0)) return false;
    debt = -due; c.offset = sum - seconds; c.base = sum; return true;
}
// The speed the game runs at, over windows of real time in which the world was never halted: 1 is normal.
struct Speed {
    double real = 0, game = 0; bool open = false;
    // One frame. halted: the world stands still in it. True once per full window: `ratio` is that window's.
    bool Frame(double realNow, double gameNow, bool halted, double window, double& ratio) {
        if (halted || !open || gameNow < game) { open = !halted; real = realNow; game = gameNow; return false; }
        if (realNow - real < window) return false;
        ratio = (gameNow - game) / (realNow - real); real = realNow; game = gameNow; return true;
    }
};
}
void EngineClockInstall();
// Present, before the session's tick: the speed watch, the film's lines in the log, the limit of a film's frame rate.
void EngineClockFrame();
std::string EngineClockJson();           // status.json "engineClock"
const char* EngineClockTwinCommand(const std::string& command);   // twin-clock-ahead:<ms>, twin-clock-fix:<0|1>
}