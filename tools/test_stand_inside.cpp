// Which way back a downed player has (src/game/stand_inside_policy.h), on a made-up floor: a corridor, a ward behind a door, a hall.
#include "game/stand_inside_policy.h"
#include "game/spectate_policy.h"
#include "render/hud_notice_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
namespace si = aimp::stand_inside;
using si::Vec; using si::Way;
namespace {
// The ward x 0..12, z 0..8; the corridor x -10..-0.8, z 3..5; between them the door at x -0.4, z 4: its floor is there only while it is open.
struct Floor { bool open = false, hall = false; unsigned asked = 0;
    static bool In(float v, float a, float b, float e) { return v >= a - e && v <= b + e; }
    bool operator()(Vec p, Vec e, Vec& out) { ++asked; if (std::fabs(p.y) > e.y) return false;
        const auto at = [&](float x0, float x1, float z0, float z1) { if (!In(p.x, x0, x1, e.x) || !In(p.z, z0, z1, e.z)) return false;
            out = {std::fmin(std::fmax(p.x, x0), x1), 0, std::fmin(std::fmax(p.z, z0), z1)}; return true; };
        return at(0, hall ? 200.f : 12.f, 0, hall ? 200.f : 8.f) || at(-10, -0.8f, 3, 5) || (open && at(-0.8f, 0, 3.2f, 4.8f)); } };
si::Flood flood;
Way Run(Floor& floor, Vec from, Vec to, si::Door door) {
    flood.Begin(from, to, &door, 1, floor); for (int frame = 0; frame < 2000 && flood.way == Way::Looking; ++frame) flood.Step(floor, 400); return flood.way; }
}
int main() {
    const Vec ward{9, 0, 6}, corridor{-8, 0, 4}, at{-0.4f, 0, 4};
    Floor f; assert(Run(f, ward, corridor, {at, true, true, true, true}) == Way::Shut && flood.door == 0 && flood.count > 150 && flood.count < 500);
    f = {}; assert(Run(f, corridor, ward, {at, true, true, true, true}) == Way::Shut);                    // from either side
    f = {}; assert(Run(f, ward, corridor, {at, true, true, true, false}) == Way::Undecided);              // locked from the start: today's rule
    f = {}; assert(Run(f, ward, corridor, {at, true, true, false, false}) == Way::Open);                  // shut, not locked: one walks through
    f = {}; f.open = true; assert(Run(f, ward, corridor, {at, true, false, true, true}) == Way::Open);    // locked open
    f = {}; assert(Run(f, ward, corridor, {{5, 9, 4}, true, true, true, true}) == Way::Undecided);        // a door of another floor
    f = {}; assert(Run(f, ward, corridor, {at, false, true, true, true}) == Way::Undecided);              // a door that cannot be read
    f = {}; f.hall = true; assert(Run(f, ward, corridor, {at, true, true, true, true}) == Way::Open && !std::strcmp(flood.reason, "too_large_for_a_shut_room"));
    f = {}; assert(Run(f, {50, 40, 50}, corridor, {at, true, true, true, true}) == Way::Undecided);       // no floor where it lies
    {   // The sync's replay after a load (unlocked, locked 0.7 s later) is no lock; one behind a player is.
        si::Lock d; assert(!d.Step(true, 1000) && !d.Step(false, 2000) && !d.Step(true, 2700) && !d.since);
        assert(!d.Step(false, 9000) && !d.Step(false, 11000) && d.Step(true, 14000) && d.since && !d.Step(true, 15000) && d.since && !d.Step(false, 16000) && !d.since);
        si::Lock found; assert(!found.Step(false, 5000) && found.Step(true, 9000) && found.since); }
    // The return itself: no teleport, and only after the way has been looked at.
    namespace sp = aimp::spectate; using I = sp::Own::In::Inside; sp::Own own; sp::Own::In in; in.now = 1000; in.down = true; in.downSerial = 1; in.partner = in.point = true; in.returnMs = 5000;
    own.Step(in); in.now = 2000; own.Step(in); assert(own.phase == sp::Phase::Watching);
    in.now = 7100; in.inside = I::Looking; auto o = own.Step(in); assert(!o.finished && !o.teleport);
    in.inside = I::Yes; o = own.Step(in); assert(o.finished && !o.teleport && own.phase == sp::Phase::Up && !std::strcmp(own.reason, "returned_inside"));
    {   // Struck while the other one, told to get up, still looks for the way: it goes down like at any other time (Ledger::AboutUp), no game over.
        sp::Ledger g; g.Lethal(1, true, false, 1000); g.Release(1, 20000); assert(si::kLookMs + 3000 < sp::kBackMs);
        assert(g.Lethal(0, true, false, 20000 + si::kLookMs + 1500) == sp::Verdict::Downed && !g.Stranded(20000 + si::kLookMs + 1600));
        assert(g.Returned(1, 1, 20000 + si::kLookMs + 1700, sp::kInsideGraceMs) && !g.NobodyLeft(1, 30000)); }
    {   // The host learns only a second later that its friend stood up inside: the protection grows, but not for one that has been struck down again.
        sp::Ledger g; g.Lethal(1, true, false, 1000); assert(!g.Longer(1, 12000) && g.Returned(1, 1, 2000) && !g.Shielded(1, 5100));
        assert(sp::kInsideAskMs < sp::kGraceMs && g.Longer(1, 12000) && g.Shielded(1, 11900) && !g.Shielded(1, 12100)); }
    sp::Ledger l; l.Lethal(1, true, false, 1000); assert(l.Returned(1, 1, 2000, sp::kInsideGraceMs) && l.Shielded(1, 11000) && !l.Shielded(1, 12100));
    aimp::hud_notice::Input h; h.stoodInside = true; assert(aimp::hud_notice::Text(h).find("locked door") != std::string::npos);
    std::puts("stand inside: ok");
}
