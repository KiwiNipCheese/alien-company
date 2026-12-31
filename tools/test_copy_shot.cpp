// Who hurts the partner's copy, and whose blows have the player's difficulty bonus (src/game/copy_shot.h).
#include "game/copy_shot.h"
#include <cassert>
#include <cstdio>
#include <cstring>
int main() {
    using namespace aimp::copy_shot;
    // An NPC simulated here: both kinds of hit, as before.
    assert(Hurts(true, true, Source::HostNpc) && Hurts(true, false, Source::HostNpc) && Hurts(false, true, Source::HostNpc));
    // The copy's own blast, a blast without a known thrower (it names the victim), a script's damage: on the host only.
    assert(Hurts(true, false, Source::Self) && Hurts(true, true, Source::Self) && !Hurts(false, false, Source::Self) && !Hurts(false, true, Source::Self));
    // Nobody: a B25 only. 3CDCF0 hands the place of the source on without a test.
    assert(Hurts(true, false, Source::Nobody) && !Hurts(true, true, Source::Nobody) && !Hurts(false, false, Source::Nobody));
    // No friendly fire, no replica's shot, nothing unknown.
    for (const bool host : {true, false}) for (const bool pellets : {true, false})
        assert(!Hurts(host, pellets, Source::OtherPlayer) && !Hurts(host, pellets, Source::ReplicaNpc) && !Hurts(host, pellets, Source::Unknown));
    constexpr uintptr_t Copy = 0x5000, Joe = 0x4000, Own = 0x6000;
    assert(LendsBonus(Copy, Copy, Joe, false));
    assert(!LendsBonus(Copy, Joe, Copy, true) && !LendsBonus(Copy, Own, Joe, false) && !LendsBonus(0, 0, Joe, false));
    assert(!LendsBonus(Copy, Copy, Copy, true) && !LendsBonus(Copy, Copy, Own, true) && !LendsBonus(Copy, Copy, 0, false));
    assert(!std::strcmp(SourceName(Source::Self), "itself") && !std::strcmp(SourceName(Source::Unknown), "unknown"));
    std::puts("copy shot: ok");
    return 0;
}
