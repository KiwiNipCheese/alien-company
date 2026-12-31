// Offline: the host's wait for its friend at the start of a level (net/load_wait_policy.h) and what the screen says.
#include "net/load_wait_policy.h"
#include "net/arrival_cover_policy.h"
#include "game/roster_settle.h"
#include "render/hud_notice_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace aimp::load_wait;

int main() {
    Policy p; In in; in.capMs = 180000;
    in.now = 10000; assert(!p.Step(in));                                        // nobody ever asked
    in.asked = true; in.askedAt = 10000; assert(p.Step(in) && p.holds == 1);      // the image is taken: stand still
    for (in.now = 10050; in.now < 60000; in.now += 50) { in.askedAt = in.now; assert(p.Step(in)); }
    in.asked = false; in.askedAt = in.now; assert(!p.Step(in) && !std::strcmp(p.ended, "friend_loaded_or_gone") && p.lastMs == 50000);
    in.asked = true; assert(p.Step(in) && p.holds == 2);                          // the next level
    // The load channel stopped asking without a word (the session ended): released within kAskedMs.
    in.now += kAskedMs - 1; assert(p.Step(in));
    in.now += 1; assert(!p.Step(in) && !std::strcmp(p.ended, "nobody_asks"));
    // The host player goes on: not again for the same load, though it is still asked for.
    in.askedAt = in.now; assert(p.Step(in)); in.cancel = true; assert(!p.Step(in) && p.phase == Phase::Spent);
    in.cancel = false;
    for (int i = 0; i < 100; ++i) { in.now += 500; in.askedAt = in.now; assert(!p.Step(in)); }
    in.asked = false; assert(!p.Step(in) && p.phase == Phase::Idle); in.asked = true; in.askedAt = in.now; assert(p.Step(in));
    // The cap.
    const auto began = in.now;
    while (in.now - began < 180000) { assert(p.Holding()); in.now += 1000; in.askedAt = in.now; p.Step(in); }
    assert(!p.Holding() && !std::strcmp(p.ended, "waited_long_enough"));
    // Off.
    Policy off; In o; o.now = 5; o.asked = true; o.askedAt = 5; o.capMs = 0; assert(!off.Step(o) && !off.holds);

    aimp::hud_notice::Input hud; hud.waitsForFriend = true; hud.partnerReconnects = true;
    assert(aimp::hud_notice::Text(hud).find("Press Enter") != std::string::npos);
    hud = {}; hud.followsHost = true; assert(aimp::hud_notice::Text(hud).find("next level") != std::string::npos);
    hud.changesPlayer = true; assert(aimp::hud_notice::Text(hud).find("Changing clothes") != std::string::npos);
    hud = {}; hud.hostClearsUp = true; assert(aimp::hud_notice::Text(hud).find("getting ready") != std::string::npos);
    hud = {}; hud.hostWatches = true; assert(aimp::hud_notice::Text(hud).find("film") != std::string::npos);
    hud = {}; hud.hostPaused = true; assert(aimp::hud_notice::Text(hud).find("paused") != std::string::npos);
    hud = {}; hud.hostNeedsLoad = true; assert(aimp::hud_notice::Text(hud).find("save load or level") != std::string::npos);
    hud = {}; hud.needsLoad = true; assert(aimp::hud_notice::Text(hud).find("can join again") != std::string::npos);
    hud.down = true; hud.returnInMs = 1000; assert(aimp::hud_notice::Text(hud).find("down") != std::string::npos);
    {   // The friend's side (net/arrival_cover_policy.h): covered from its own arrival until it stands beside the host.
        namespace ac = aimp::arrival_cover;
        ac::Policy c; ac::In i; i.now = 1000; c.Step(i); assert(!c.Covering() && !c.halting);
        i.want.arriving = true; c.Step(i); assert(c.Covering() && c.covers == 1 && !c.halting);
        i.want.halt = true; c.Step(i); assert(c.halting);
        i.want.halt = false; i.now += 5000; c.Step(i); assert(c.Covering() && !c.halting);            // the image's load: covered, not halted
        i.want.halt = true; c.Step(i); assert(!c.halting);                                             // given up once is given up
        i.want = {}; i.want.admitting = true; i.now += 5000; c.Step(i); assert(c.Covering() && !c.halting);
        i.now += 1200; i.want.admitting = false; c.Step(i); assert(!c.Covering() && !std::strcmp(c.ended, "arrived_or_given_up") && c.phase == ac::Phase::Off);
        // The partner's body never comes: three seconds, and not again for this arrival.
        i.want.arriving = true; c.Step(i); assert(c.Covering() && c.covers == 2);
        i.want = {}; i.want.admitting = true; i.now += 10; c.Step(i); i.now += ac::kAdmitMs - 1; c.Step(i); assert(c.Covering());
        i.now += 1; c.Step(i); assert(!c.Covering() && c.phase == ac::Phase::Spent); i.now += 60000; c.Step(i); assert(!c.Covering());
        i.want = {}; c.Step(i); assert(c.phase == ac::Phase::Off);
        // Everything that fails says nothing any more: at once, halt and all.
        i.want.arriving = i.want.halt = true; c.Step(i); assert(c.Covering() && c.halting); i.want = {}; ++i.now; c.Step(i); assert(!c.Covering() && !c.halting);
        // The cap, whatever the load channel says; the world runs again and may be walked in, as before 0.10.16.
        i.want.arriving = i.want.halt = true; c.Step(i); const auto began = i.now;
        while (i.now - began < ac::kCapMs) { assert(c.Covering() && c.halting); i.now += 500; c.Step(i); }
        assert(!c.Covering() && !c.halting && c.phase == ac::Phase::Spent); i.now += 100000; c.Step(i); assert(!c.Covering() && !c.halting);
        // Never an admission alone (a player who was not covered), and never when it is off.
        ac::Policy n; ac::In o2; o2.now = 5; o2.want.admitting = true; n.Step(o2); assert(!n.Covering()); o2.want.arriving = o2.want.halt = true; o2.allowed = false; n.Step(o2); assert(!n.Covering() && !n.halting);
        hud = {}; hud.arriving = true; assert(aimp::hud_notice::Text(hud).find("Joining") != std::string::npos);
    }
    {   // When a loaded level's list of NPCs is complete (game/roster_settle.h).
        using namespace aimp::roster_settle; Tracker t;
        assert(!t.Settled(7, 2, 100, 10, Rule::Quick)); assert(!t.Settled(7, 2, 599, 100, Rule::Quick) && t.Settled(7, 2, 600, 40, Rule::Quick));
        assert(!t.Settled(7, 2, 600, 39, Rule::Quick) && t.Settled(7, 2, 1100, 12, Rule::Quick));       // few frames: the full second
        assert(!t.Settled(7, 2, 1099, 500, Rule::Full) && t.Settled(7, 2, 1100, 11, Rule::Full));
        assert(t.Settled(7, 2, 350, 18, Rule::Passing) && !t.Settled(7, 2, 349, 18, Rule::Passing));
        assert(!t.Settled(8, 2, 5000, 900, Rule::Full) && !t.Settled(8, 2, 5999, 2000, Rule::Full) && !t.Settled(8, 3, 9000, 3000, Rule::Passing));   // another NPC, another world
    }
    std::puts("load wait: ok"); return 0;
}
