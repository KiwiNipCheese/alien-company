// PROGRESSION.ais is never written by a process that has not read it (src/game/progress_guard.h), and the game's own beginning comes before the mod's first load.
#include "game/progress_guard.h"
#include <cassert>
#include <cstdio>
int main() {
    using namespace aimp::progress_guard; using Do = Start::Do;
    {
        Guard g; assert(g.Write("CHSV00.ais", true) && !g.held && !g.passed);                   // only this one file
        assert(!g.Write("PROGRESSION.ais", true) && !g.Write("progression.AIS", true) && g.held == 2);
        g.Read("CHSV01.ais", 10240); g.Read("PROGRESSION.ais", 0); g.Read("PROGRESSION.ais", -1); g.Read(nullptr, 5);
        assert(!g.Write("PROGRESSION.ais", true) && g.held == 3);                                // a read that brought nothing is none
        g.Read("PROGRESSION.ais", 10240); assert(g.Write("PROGRESSION.ais", true) && g.passed == 1 && g.held == 3);
        Guard n; assert(n.Write("PROGRESSION.ais", false) && n.passed == 1 && n.Write("PROGRESSION.ais", true) && !n.held);   // a new player: the file is there after the first write, and made here
        assert(n.Write(nullptr, true));
    }
    {
        Start s; assert(s.Step(true, false, false, false, false, 0) == Do::Wait && s.Step(true, false, false, true, false, 100) == Do::Ask);
        assert(s.Step(true, false, false, false, false, 200) == Do::Wait && s.Step(true, false, false, true, false, 250) == Do::Wait);   // asked once
        assert(s.Step(true, false, true, false, false, 300) == Do::Go && !std::strcmp(s.why, "read") && s.Step(true, false, false, true, false, 9e9) == Do::Go);
        Start p; assert(p.Step(true, false, true, true, false, 5) == Do::Go && !p.asked);        // the player has pressed A already
        Start o; assert(o.Step(false, false, false, true, false, 5) == Do::Go && !std::strcmp(o.why, "off"));
        Start w; assert(w.Step(true, true, false, true, false, 5) == Do::Go);
        Start f; assert(f.Step(true, false, false, true, false, 5) == Do::Ask && f.Step(true, false, false, true, true, 50) == Do::Go && !std::strcmp(f.why, "not_read"));
        Start l; assert(l.Step(true, false, false, false, false, 1000) == Do::Wait && l.Step(true, false, false, false, false, 1000 + Start::kLimitMs - 1) == Do::Wait &&
            l.Step(true, false, false, false, false, 1000 + Start::kLimitMs) == Do::Go && !std::strcmp(l.why, "too_late"));
    }
    std::puts("progress guard: ok");
}
