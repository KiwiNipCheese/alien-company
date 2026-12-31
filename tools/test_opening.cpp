// Offline: when a mission's opening keeps a joining friend out of the host's world (net/opening_policy.h).
#include "net/opening_policy.h"
#include "render/hud_notice_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace aimp::opening;

int main() {
    const auto& t = kOpenings[0];
    // A save's bytes.
    std::vector<uint8_t> save(0x100000);
    std::memcpy(save.data(), "IAAC", 4);
    assert(!SaveOpens(save.data(), unsigned(save.size())));
    std::memcpy(save.data() + 0x240, &t.leaf, 4); std::memcpy(save.data() + 0x244, &t.parent, 4);
    assert(SaveOpens(save.data(), unsigned(save.size())) && !SaveOpens(save.data(), 0x247) && !SaveOpens(nullptr, 0x100000));
    save[0x244] ^= 1; assert(!SaveOpens(save.data(), unsigned(save.size())));
    save[0x244] ^= 1; save[0] = 'X'; assert(!SaveOpens(save.data(), unsigned(save.size())));

    // Any other world lets a friend in at once, a brand-new one after a moment.
    {Policy p; In in; in.now = 1000; assert(!p.Step(in)); in.generation = 3; assert(!p.Step(in));
     in.world.young = true; assert(p.Step(in)); in.world.young = false; assert(!p.Step(in)); in.busy = in.stands = true; assert(!p.Step(in));}

    // Mission 1 as the runs have it: save, film, film, 28 s of waking up, free.
    Policy p; In in; in.now = 5000; in.generation = 1; in.world.young = true;
    const auto run = [&](uint32_t ms) { bool held = true; for (uint32_t i = 0; i < ms; i += 250) { in.now += 250; held = p.Step(in) && held; } return held; };
    assert(p.Step(in) && !std::strcmp(p.state, "young_world"));
    // The save read from the menu: the player stands in a level that still loads for 6 s, long enough to be "free".
    in.world = {t.leaf, t.parent, false}; in.loading = true; assert(run(6000) && !std::strcmp(p.state, "loading"));
    in.stands = true; assert(run(1000) && !std::strcmp(p.state, "loading")); in.stands = in.loading = false;
    assert(run(1000));                      // CP_GameStart is written, no film yet
    in.stands = true; assert(run(110000));                                        // cutscene_00
    in.stands = false; in.busy = true; assert(run(750));                          // the level's other inputs
    in.stands = true; assert(run(110000));                                        // cutscene_01
    in.stands = false; assert(run(28000) && !std::strcmp(p.state, "scene"));      // the pod
    in.busy = false; assert(run(kFreeMs - 250));
    in.now += 500; assert(!p.Step(in) && !std::strcmp(p.state, "over_player_free"));
    // Over for good in this world, whatever its player does next, also with the same save still named.
    in.busy = true; assert(!p.Step(in)); in.stands = true; assert(!p.Step(in));
    // The same save loaded again: from the start.
    in.generation = 2; in.stands = false; assert(p.Step(in));

    // The pause menu in the free seconds starts them again.
    in.busy = false; run(3000); in.stands = true; assert(run(60000)); in.stands = false; assert(run(kFreeMs - 250)); in.now += 500; assert(!p.Step(in));

    // A scene that never ends does not keep the friend out for ever; films do not count towards that.
    Policy q; In k; k.generation = 1; k.world = {t.leaf, t.parent, false}; k.now = 100; k.stands = true;
    for (int i = 0; i < 1200; ++i) { k.now += 1000; assert(q.Step(k)); }
    k.stands = false; k.busy = true; unsigned seconds = 0; while (q.Step(k)) { k.now += 1000; ++seconds; assert(seconds < 200); }
    assert(seconds >= kBusyCapMs / 1000 && seconds <= kBusyCapMs / 1000 + 2 && !std::strcmp(q.state, "over_waited_long_enough"));

    // Nor a load that never reports its end.
    Policy l; In n; n.generation = 1; n.world = {t.leaf, t.parent, false}; n.now = 100; n.loading = true; seconds = 0;
    while (l.Step(n)) { n.now += 1000; ++seconds; assert(seconds < 400); }
    assert(seconds >= kLoadCapMs / 1000 && seconds <= kLoadCapMs / 1000 + 2);

    // Nobody asked for a while (the friend was away): two free moments far apart are not one long one.
    Policy g; In m; m.generation = 1; m.world = {t.leaf, t.parent, false}; m.now = 100; assert(g.Step(m));
    m.now += 60000; assert(g.Step(m)); m.now += kFreeMs; assert(!g.Step(m));

    aimp::hud_notice::Input hud; hud.hostOpening = true; assert(aimp::hud_notice::Text(hud).find("beginning") != std::string::npos);
    hud = {}; hud.friendAwaitsOpening = true; assert(aimp::hud_notice::Text(hud).find("can walk") != std::string::npos);
    std::puts("opening: ok"); return 0;
}
