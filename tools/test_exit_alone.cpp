// The host takes a level exit alone (src/net/exit_alone.h): the partner's copy goes first, then the level.
#include "net/exit_alone.h"
#include <cassert>
#include <cstdio>
int main() {
    using aimp::exit_alone::Pending; using Do = Pending::Do; constexpr uint32_t limit = 60000;
    Pending p; assert(p.Step(true, 3, 1000, limit) == Do::Nothing && !p.Begin("", 3, 1000) && !p.Begin(nullptr, 3, 1000) && !p.active);
    // The order: no switch as long as the copy is there, exactly one once it is gone.
    assert(p.Begin("Production\\BSP_LV426_Pt01", 3, 1000));
    for (uint32_t t = 1000; t < 1300; t += 33) assert(p.Step(false, 3, t, limit) == Do::Wait);
    assert(p.Step(true, 3, 1300, limit) == Do::Go && !std::strcmp(p.level, "Production\\BSP_LV426_Pt01") && p.Step(true, 3, 1333, limit) == Do::Nothing);
    // A copy that does not go: not for ever, also across the wrap of the clock.
    assert(p.Begin("A", 3, 0xFFFFFF00u) && p.Step(false, 3, 0xFFFFFF00u + limit - 1, limit) == Do::Wait && p.Step(false, 3, 0xFFFFFF00u + limit, limit) == Do::GoLate && !p.active);
    // Another world meanwhile: the exit of the old one is not taken there.
    assert(p.Begin("B", 3, 5000) && p.Step(true, 4, 5100, limit) == Do::Forget && p.Step(true, 4, 5200, limit) == Do::Nothing);
    char lengthy[80]; std::memset(lengthy, 'x', 79); lengthy[79] = 0; assert(!p.Begin(lengthy, 3, 1) && !p.active);
    std::puts("exit alone: ok");
}
