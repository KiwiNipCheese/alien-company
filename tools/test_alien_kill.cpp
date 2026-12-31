// The Alien's kill of a player that goes down, on its partner's screen (src/game/alien_kill.h), beside retail's order of steps.
#include "game/alien_kill.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
namespace ak = aimp::alien_kill;
namespace {
// The copy's action from the Alien's begin on, in tenths of a second: attached at 0.3, CHARACTER_KILLED at 3.2, its own game done with it at `done`, the host's end
// 0.1 s later. How long does it stand about while it is down and to be seen, and is the encounter called a fault?
struct Seen { int stands = 0; bool fault = false, kept = false; };
Seen Play(bool on, bool attaches, int done) {
    Seen s; uint8_t flags = 0x20; bool attached = false, cut = false;
    for (int t = 0; t < done + 1; ++t) {
        if (t == 3 && attaches) attached = true;
        if (t == 32 && attached) { if (ak::Keeps(on, {true, true, true}, flags, 0x21)) s.kept = true; else flags |= ak::kOver; }
        const bool kills = attached && !(flags & ak::kOver) && !cut, answers = kills;
        if (!answers && !s.fault) switch (ak::Judge(attached && on, true, uint32_t(t * 100), 3000)) {
            case ak::Half::NeverHeld: s.fault = cut = true; break;
            default: break; }
        if (attached && t < done && !kills) ++s.stands;
    }
    return s;
}
}
int main() {
    for (const int done : {38, 64}) {                                  // the picture was black after 3.8 s, or the host let go after 6 s
        const auto now = Play(true, true, done), before = Play(false, true, done);
        assert(now.kept && !now.stands && !now.fault);
        assert(!before.kept && before.stands == done - 32 && before.fault);      // 3 s
    }
    assert(Play(true, false, 64).fault);                               // one that never held anybody is still given up
    // Whom the last frame is kept for: the copy of a player that is down and alive. Nobody else, and nothing that was over before.
    assert(ak::Keeps(true, {true, true, true}, 0x21, 0x21) && !ak::Keeps(false, {true, true, true}, 0x21, 0x21) && !ak::Keeps(true, {true, true, true}, 0x26, 0x21));
    assert(!ak::Keeps(true, {false, true, true}, 0x21, 0x21) && !ak::Keeps(true, {true, false, true}, 0x21, 0x21) && !ak::Keeps(true, {true, true, false}, 0x21, 0x21));
    assert(!ak::Keeps(true, {true, true, true}, 0x21, 0x37));               // the Alien has been told to leave: neither waits for the other
    assert(ak::Judge(true, false, 9000, 3000) == ak::Half::Waits && ak::Judge(false, true, 3000, 3000) == ak::Half::Waits && ak::Judge(false, false, 9000, 3000) == ak::Half::Waits);
    std::puts("alien kill: ok");
}