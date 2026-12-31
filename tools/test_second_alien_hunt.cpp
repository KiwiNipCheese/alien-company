// Hours of the second Alien by its own rules (src/game/second_alien_hunt.h).
#include "game/second_alien_hunt.h"
#include "game/second_alien_gate.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <string>
using namespace aimp::second_alien;
namespace {
void At(float (&a)[3], float x, float y, float z) { a[0] = x; a[1] = y; a[2] = z; }
In Base() {
    In in; in.world = 1; in.on = in.spot = true;
    in.players[0].there = in.players[1].there = true; At(in.players[0].at, 0, 0, 0); At(in.players[1].at, 40, 0, 0);
    in.story.there = in.story.hidden = true; At(in.story.at, 0, 5, 60); return in;
}
// A world that answers: asked for, it is there; withdrawn, it finds a vent after 6 s; let out, it leaves the vent after 4 s.
struct Sim {
    Hunt h; In in = Base(); Out out; uint32_t t = 1, ventAt = 0; bool stuck = false;
    void Step() {
        in.now = t; out = h.Step(in);
        if (out.come) { in.own.there = in.own.hidden = true; At(in.own.at, 20, 5, 50); }
        if (out.remove) in.own = {};
        if (in.own.there) {
            const bool want = out.withdraw;
            if (want == in.own.hidden || stuck) ventAt = 0; else if (!ventAt) ventAt = t; else if (t - ventAt >= (want ? 6000u : 4000u)) { in.own.hidden = want; ventAt = 0; }
        }
        // Always: it hunts nobody the story's Alien hunts, nobody who is down, and nothing at all outside a hunt.
        assert(out.prey || out.harmless); assert(out.harmless || !in.own.hidden);
        if (out.prey) { assert(h.phase == Phase::Hunting && out.prey != h.hunted && !in.players[out.prey - 1].down); }
        t += 100;
    }
    void Run(uint32_t ms) { for (const uint32_t end = t + ms; int32_t(end - t) > 0;) Step(); }
    bool Until(Phase p, uint32_t ms) { for (const uint32_t end = t + ms; int32_t(end - t) > 0;) { Step(); if (h.phase == p) return true; } return false; }
};
}
int main() {
    {   // Off, or no Alien of the story's: nothing, for an hour.
        Sim s; s.in.on = false; s.Run(3600000); assert(!s.h.arrivals && s.h.phase == Phase::Away);
        Sim n; n.in.story = {}; n.Run(3600000); assert(!n.h.arrivals);
        Sim g; g.in.gone = "a_film"; g.Run(3600000); assert(!g.h.arrivals);
        Sim p; p.in.spot = false; p.Run(3600000); assert(!p.h.arrivals && std::string(p.h.why) == "no_place_in_the_vents_yet");
    }
    {   // The first minute and a half are the story's; then it comes, rests, hunts, goes back. In an hour it hunts both the same.
        Sim s; s.Run(kFirstMs - 200); assert(!s.h.arrivals); assert(s.Until(Phase::Vents, 2000)); assert(s.Until(Phase::Hunting, kSettleInMs + 500));
        const auto from = s.t; assert(s.Until(Phase::Leaving, kHuntMs + 500) && s.t - from > kHuntMs - 500); assert(s.Until(Phase::Vents, 8000));
        const auto rest = s.t; assert(s.Until(Phase::Hunting, kRestMs + 500) && s.t - rest > kRestMs - 500);
        s.Run(3600000); const auto a = s.h.huntMs[1], b = s.h.huntMs[2]; assert(s.h.arrivals == 1 && !s.h.moved && a + b > 1400000 && a + b < 2600000 && (a > b ? a - b : b - a) <= kHuntMs + 1000);
    }
    {   // The story's Alien takes its prey: it changes to the other at once; with nobody left it goes.
        Sim s; assert(s.Until(Phase::Hunting, 200000)); const auto p = s.h.prey; s.in.story.target = p; s.Step(); assert(s.h.phase == Phase::Hunting && s.h.prey == 3 - p && s.h.switches == 1);
        s.in.players[2 - p].hides = true; s.in.story.target = uint8_t(3 - p); s.in.players[p - 1].hides = true; s.Step(); assert(s.h.phase == Phase::Leaving);
        // A flicker of its selection is not a change of mind.
        Sim f; f.in.story.target = 1; assert(f.Until(Phase::Hunting, 200000)); f.in.story.target = 0; f.Run(kStickMs - 500); assert(f.h.hunted == 1 && f.h.prey == 2);
    }
    {   // A catch, by either: away for a minute, and once after a player was down.
        for (const bool own : {false, true}) {
            Sim s; assert(s.Until(Phase::Hunting, 200000)); s.Step(); assert(s.out.prey && s.out.harmless && !s.out.withdraw); s.Run(6000); assert(s.out.prey && !s.out.harmless); (own ? s.in.own : s.in.story).grabs = true; s.Step(); assert(s.h.phase == Phase::Leaving && s.out.harmless);
            s.in.players[0].down = true; s.Run(6000); s.in.own.grabs = s.in.story.grabs = false; const auto at = s.t; s.Run(120000); assert(s.h.hunts[1] + s.h.hunts[2] == 1);
            s.in.players[0].down = false; const auto up = s.t; assert(s.Until(Phase::Hunting, 60000) && s.t - up >= kUpAgainMs && s.t - at > kCatchRestMs);
            assert(s.h.catches[own] == 1 && s.h.catches[!own] == 0);
        }
    }
    {   // A cupboard: a hidden player is not chosen; one who hides from it is searched for as long as one Alien alone would.
        Sim s; s.in.players[0].hides = s.in.players[1].hides = true; s.Run(600000); assert(!(s.h.hunts[1] + s.h.hunts[2]));
        Sim c; assert(c.Until(Phase::Hunting, 200000)); c.Run(5000); auto& p = c.in.players[c.h.prey - 1]; p.hides = true; At(c.in.own.at, p.at[0] + 3, 0, 0); c.in.own.hidden = false;
        const auto at = c.t; assert(c.Until(Phase::Leaving, 60000) && c.t - at >= kLockerMs && c.t - at < kLockerMs + 1000 && std::string(c.h.why) == "searched_a_cupboard_long_enough");
    }
    {   // Never both at one player for long.
        Sim s; assert(s.Until(Phase::Hunting, 200000)); s.in.own.hidden = s.in.story.hidden = false; s.ventAt = 0; At(s.in.own.at, 3, 0, 0); At(s.in.story.at, -3, 0, 0);
        const auto at = s.t; assert(s.Until(Phase::Leaving, 10000) && s.t - at >= kCrowdMs && s.t - at < kCrowdMs + 1000 && std::string(s.h.why) == "both_at_one_player");
    }
    {   // It does not come out near a player: neither at the start of a hunt nor when one walks under it.
        Sim s; s.Until(Phase::Vents, 200000); At(s.in.own.at, 10, 5, 0); s.Run(kSettleInMs + kMoveMs - 500); assert(s.h.phase == Phase::Vents && !(s.h.hunts[1] + s.h.hunts[2]));
        // It moves: gone there, in again farther away, and hunting after a few seconds.
        s.Run(1500); assert(s.h.moved == 1 && !s.in.own.there); assert(s.Until(Phase::Hunting, 2000 + kSettleMoveMs + 2000)); assert(s.in.own.hidden && s.h.arrivals == 2);
        // A player walks under it: it waits; a moment longer, and it is somewhere else. Never out there.
        At(s.in.players[0].at, 20, 0, 45); s.Step(); assert(s.out.harmless && s.out.withdraw && s.h.phase == Phase::Hunting); for (unsigned i = 0; i < 600 && s.h.moved == 1; ++i) { s.Step(); assert(s.in.own.hidden || !s.in.own.there); } assert(s.h.moved == 2);
        // No place farther away: it stays where it is.
        Sim n; n.Until(Phase::Vents, 200000); At(n.in.own.at, 10, 5, 0); n.in.spot = false; n.Run(300000); assert(n.h.phase == Phase::Vents && !n.h.moved);
    }
    {   // No way out of the vents: three other places, then it rests. Never an endless hop.
        Sim s; s.stuck = true; s.Run(3600000); assert(s.h.moved > 20 && s.h.moved < 90 && !s.h.huntMs[1] && !s.h.huntMs[2]); }
    {   // A film or a scene: gone at once. Something that only wants quiet: into the vents, and it stays in the world.
        Sim s; assert(s.Until(Phase::Hunting, 200000)); s.Run(6000); assert(!s.in.own.hidden); s.in.calm = "a_lift"; s.Step(); assert(s.h.phase == Phase::Leaving && s.out.harmless); s.Run(60000); assert(s.in.own.there && s.in.own.hidden);
        s.in.calm = nullptr; s.in.gone = "a_film"; s.in.scene = true; s.Run(300); assert(!s.in.own.there && s.h.phase == Phase::Away); s.in.gone = nullptr; const auto at = s.t; assert(s.Until(Phase::Arriving, 200000) && s.t - at >= kAgainMs - 500);
        // Seen, and it must go for a reason that can wait: it has ten seconds to reach a vent.
        Sim v; assert(v.Until(Phase::Hunting, 200000)); v.in.own.hidden = false; v.ventAt = 0; At(v.in.own.at, 5, 0, 0); v.in.gone = "x"; v.Step(); assert(!v.out.remove); v.Run(4000); assert(v.in.own.there); v.Run(8000); assert(!v.in.own.there);
        // Never out of its own grab.
        Sim g; assert(g.Until(Phase::Hunting, 200000)); g.in.own.grabs = true; g.in.gone = "a_film"; g.in.scene = true; g.Run(5000); assert(g.in.own.there);
    }
    {   // Another world: everything anew, the counts stay.
        Sim s; assert(s.Until(Phase::Hunting, 200000)); s.in.world = 2; s.in.own = {}; s.Step(); assert(s.h.phase == Phase::Away && s.h.hunts[1] + s.h.hunts[2] == 1); s.Run(kFirstMs - 300); assert(s.h.arrivals == 1); }
    {   // The clock wraps.
        Sim s; s.t = 0xFFFFFFFFu - 100000; assert(s.Until(Phase::Hunting, 200000)); s.Run(3600000); assert(s.h.hunts[1] > 3 && s.h.hunts[2] > 3); }
    {   // Alone, where the story has none: the same rules, both players in turn, away after a catch.
        Sim s; s.in.alone = true; s.in.story = {}; s.Run(kFirstMs - 200); assert(!s.h.arrivals); s.Run(3600000); assert(s.h.arrivals == 1 && s.h.hunts[1] > 5 && s.h.hunts[2] > 5);
        Sim c; c.in.alone = true; c.in.story = {}; assert(c.Until(Phase::Hunting, 200000)); c.Run(6000); c.in.own.grabs = true; c.Step(); c.in.own.grabs = false; const auto at = c.t; assert(c.Until(Phase::Hunting, 200000) && c.t - at >= kCatchRestMs - 200);
        Sim g; g.in.alone = true; g.in.story = {}; assert(g.Until(Phase::Hunting, 200000)); g.in.gone = "another_mission"; g.in.scene = true; g.Run(300); assert(!g.in.own.there); }
    {   // The gate: none in the world, and every answer is the game's.
        namespace g = aimp::second_alien_gate; uintptr_t out = 7;
        assert(!g::Spares(1, 2) && !g::Forbids(1, 2, 0) && g::SentTo(1, out) == -1);
        g::aliens[0] = 5; g::aliens[1] = 1; g::friendBody = 9; g::prey = 9; g::attacks = true; g::body = 1;
        assert(g::Spares(1, 8) && !g::Spares(1, 9) && !g::Spares(5, 8) && g::SentTo(1, out) == 1 && out == 9 && g::SentTo(5, out) == -1);
        assert(g::Forbids(1, 8, 0) && !g::Forbids(1, 9, 0) && !g::Forbids(5, 8, 0));
        g::holder = 1; g::othersUntil = 10000; assert(g::Forbids(5, 8, 9000) && !g::Forbids(5, 8, 10000) && !g::Forbids(1, 9, 9000) && !g::Forbids(33, 8, 9000));   // a Joe is not concerned
        g::prey = 0; assert(g::Spares(1, 9) && g::Forbids(1, 9, 0) && g::SentTo(1, out) == 1);
        g::prey = 9; g::attacks = false; assert(!g::Spares(1, 9) && g::Forbids(1, 9, 0));   // in the vents: a target, no attack
        g::friendBody = 0; assert(g::SentTo(1, out) == 0);
    }
    std::puts("second alien hunt: ok"); return 0;
}
