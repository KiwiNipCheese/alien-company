#pragma once
#include <cstdint>

// The way out of a wall vent with two players (archetype vent_y075, the only one of its kind in the 13 levels that have wall vents).
// In its opening stands CollisionBarrier_1, a barrier for players alone. The level's script takes it away when the player's climb in is over and when the
// player enters the inner box (it comes back from the tube), and puts it up when the player enters the box before the opening. Volumes of class P count this
// machine's own player only, and the outputs of the partner's climb are muted: here the barrier stood before the partner's copy. It is the second of two
// things that held the copy: 0.3 m before it the copy was too wide for the opening (copy_shape.h), so taking away the barrier alone changed nothing, and the narrow body alone stopped at the barrier.
//
// Now it is away as long as either player passes. The copy counts from its entering the inner box until it has left it, or kOutMs after it reached the
// box outside. What the own player's boxes do stays the script's, but its "up" is held back while the copy passes, and made good afterwards unless the own player is
// in the opening itself. The decisions, without the engine.
namespace aimp::vent_passage {
constexpr uint32_t kInner = 0x5091D87Au, kOuter = 0xA2BC2F1Du;                    // Box_dontFuckWithThis_loveNik_2, Box_1
constexpr uint32_t kBarrier = 0x6E1B7DB3u, kAway = 0x300D495Eu, kUp = 0x2B1E8456u;  // CollisionBarrier_1: disable, enable
constexpr uint32_t kOuterFilter = 0x57D19E06u, kEntered = 0x98678B2Bu;            // TriggerVolumeFilter_8.on_event_entered: its one link is that "up"
constexpr uint32_t kOutMs = 1000;
struct Act { uint32_t parent = 0; bool away = false; };
struct Vent {
    uint32_t parent = 0, outAt = 0; uint8_t inner = 0, outer = 0;                 // bit 1 the own player, bit 2 the copy
    bool passing = false, told = false;                                           // told: what the barrier was last asked for because of the copy
    bool Own() const { return (inner & 1) && !(outer & 1); }
};
struct Passages {
    static constexpr unsigned kMost = 8;
    Vent vents[kMost]{}; uint32_t opened = 0, closed = 0, held = 0;
    Vent* Of(uint32_t parent, bool make) {
        Vent* spare = nullptr;
        for (auto& v : vents) { if (v.parent == parent) return &v; if (!v.parent || (!v.inner && !v.outer && !v.passing && !v.told)) spare = spare ? spare : &v; }
        if (!make || !spare) return nullptr;
        *spare = {}; spare->parent = parent; return spare;
    }
    void Event(uint32_t leaf, uint32_t parent, bool copy, bool enter, uint32_t now) {
        if ((leaf != kInner && leaf != kOuter) || !parent) return;
        auto* v = Of(parent, enter); if (!v) return;
        const uint8_t bit = copy ? 2 : 1; auto& box = leaf == kInner ? v->inner : v->outer;
        const bool was = (box & bit) != 0; box = uint8_t(enter ? box | bit : box & ~bit);
        if (!copy) return;
        // A teleport enters both boxes in one frame, in either order: before the vent, not in it.
        if (leaf == kInner) { if (enter && !was) { v->passing = true; v->outAt = v->outer & 2 ? (now ? now : 1) : 0; } else if (!enter) v->passing = false; }
        else if (enter) v->outAt = now ? now : 1;
        else v->outAt = 0;                                                        // back into the opening, or away: the inner box decides
    }
    // The copy is no more (it left, or the level): nothing passes.
    void CopyGone() { for (auto& v : vents) { v.passing = false; v.outAt = 0; v.inner &= 1; v.outer &= 1; } }
    void Reset() { for (auto& v : vents) v = {}; }
    // What the barriers are asked for now; at most `most`.
    unsigned Take(uint32_t now, Act* out, unsigned most) {
        unsigned n = 0;
        for (auto& v : vents) {
            if (!v.parent || n >= most) continue;
            const bool want = v.passing && !(v.outAt && now - v.outAt >= kOutMs);
            if (want == v.told) continue;
            if (!want && v.Own()) continue;                                       // the own player is in the opening: its own script puts it up again
            v.told = want; ++(want ? opened : closed); out[n++] = {v.parent, want};
        }
        return n;
    }
    // The script puts the barrier up for the own player while the copy passes: not now.
    bool Holds(uint32_t leaf, uint32_t parent, uint32_t key) {
        if (leaf != kOuterFilter || key != kEntered) return false;
        for (auto& v : vents) if (v.parent == parent && v.told) { ++held; return true; }
        return false;
    }
};
}  // namespace aimp::vent_passage
