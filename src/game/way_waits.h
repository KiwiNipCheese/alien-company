#pragma once
// Ways that shut as soon as "the player" is through (way_catalog.h, tools/trigger-manifest/ways.py; [net] way_waits). With two players the other one may still be inside:
// a tram car shuts its doors and drives off behind the first one who gets out (live, HAB_SHOPPINGCENTRE: the ride with the trauma kit; both logs show
// the doors shut 5.3 s after they had opened), the reactor's door of the Solace falls shut behind the first one out while the ship's clock runs, and the penthouse lift's door locks.
// So the box that shuts such a way does not hear of the first one before nobody stands on the wrong side any more. There is no time limit, and none is
// needed: nothing of the story hangs on these boxes, a way that stays open harms nobody, and a partner who is gone, or stands up again beside this player, is on the wrong side no longer.
// No engine here. Unit test: tools/test_way_waits.cpp.
#include <cmath>
#include <cstdint>
#include "game/way_catalog.h"

namespace aimp::way_waits {
using way_catalog::Row;
inline const Row* Find(const way_catalog::Table& t, uint32_t leaf, uint32_t parent) {
    for (unsigned i = 0; i < t.count; ++i) if (t.rows[i].leaf == leaf && t.rows[i].parent == parent) return &t.rows[i];
    return nullptr; }
// Whether a body whose root is `p` stands in the place that would be shut.
inline bool Inside(const Row& r, const float (&p)[3]) {
    for (float v : p) if (!std::isfinite(v)) return false;
    if (p[1] > r.above) return true;
    const float x = p[0] - r.centre[0], y = p[1] - r.centre[1], z = p[2] - r.centre[2];
    const float a = x * r.axis[0] + z * r.axis[1], c = z * r.axis[0] - x * r.axis[1];
    return std::fabs(a) <= r.half[0] && std::fabs(y) <= r.half[1] && std::fabs(c) <= r.half[2]; }

enum class Say : uint8_t {
    Native = 0,      // the way has no say in it
    Pass,            // the box hears it
    Lend,            // the box hears it, as if this machine's own player had done it (the partner's copy is nobody the script knows)
    Hold };          // not now: Way::Step gives it when nobody is left to wait for
// One way of the loaded level.
struct Way {
    bool owed = false; uint32_t freeSince = 0, held = 0, released = 0;
    // copy: it was the partner's body. otherInside: the other of the two stands in the place. host: this machine decides, and a partner plays with it.
    // A car is each game's own: its script runs in both, and what it says to its doors counts only on the host (door_trace.cpp).
    Say Event(const Row& r, bool copy, bool enter, bool otherInside, bool host) {
        if (r.car) {
            if (enter) return copy ? Say::Lend : Say::Pass;                      // somebody is in it, whoever
            if (otherInside) { Hold(); return Say::Hold; }
            owed = false; return copy ? Say::Lend : Say::Pass; }
        if (!host || !enter) return Say::Native;
        if (otherInside) { Hold(); return Say::Hold; }
        owed = false; return Say::Native; }
    // Every frame. True, once: the box is told now. known: this machine's own player stands in the world.
    static constexpr uint32_t kFreeMs = 400;
    bool Step(bool known, bool anyInside, uint32_t now) {
        if (!owed) return false;
        if (!known || anyInside) { freeSince = 0; return false; }
        if (!freeSince) { freeSince = now ? now : 1; return false; }
        if (uint32_t(now - freeSince) < kFreeMs) return false;
        owed = false; freeSince = 0; ++released; return true; }
private:
    void Hold() { owed = true; freeSince = 0; ++held; }
};
// The walls that each game raises behind its own player only (class P, ways.py OWN). With [net] way_waits = 0 they are both players' again, as up to 0.10.37.
constexpr bool OwnWall(uint32_t leaf, uint32_t parent) { return parent == 0xE8FDD2F3u && (leaf == 0x536C8135u || leaf == 0x1C0BC89Eu); }
}  // namespace aimp::way_waits
