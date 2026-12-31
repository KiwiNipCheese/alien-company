#pragma once
// An NPC who lifts a player onto a ledge and goes on with his own people as soon as that one is up (LV-426, BSP_LV426_PT01: Heyst's second
// leg-up). With two players the other one is still below then, and nobody is left to lift him. While exactly one of the two has gone, the
// host drops the NPC's going on and lets him stand ready again; his standing ready opens the prompt on both machines (a beat of his own).
// The entities come from tools/trigger-manifest/beats.py TURNS, which checks them here. Unit test: tools/test_second_turn.cpp.
#include <cstdint>
namespace aimp::second_turn {
struct Turn {
    uint32_t doneLeaf, doneParent, doneKey;    // the output that lets him go on
    uint32_t againLeaf, againParent, againPin; // what brings him back to his place
    uint32_t wentLeaf, wentParent, wentKey;    // the beat (class Taken) of a player who goes up
    float level;                               // world height between his place and the ledge: a player above it needs no lift
    const char* name; };
inline constexpr Turn Turns[] = {
    // M13_Pt01/ANIM_Heyst_BoostPlayer.finished, TriggerBindCharacter_1.trigger, CMD_HolsterWeapon_5.success
    {0xFC7987B5u, 0xFA9A35CFu, 0xFE677987u, 0x1CF00940u, 0xFA9A35CFu, 0xD9D0CA29u, 0x0938B6CDu, 0xFA9A35CFu, 0x6ED77CAFu, -14.4f, "Heyst's second leg-up"}};
constexpr unsigned kMost = 4;                  // a turn that does not come about this often is given up: the story goes on without it
inline const Turn* Candidate(uint32_t leaf, uint32_t key) {
    for (const auto& t : Turns) if (t.doneLeaf == leaf && t.doneKey == key) return &t;
    return nullptr; }
// host: this machine decides and a friend plays with it. own, partner: who has gone up in this world. used: turns given so far.
inline bool Again(bool host, bool own, bool partner, unsigned used) { return host && own != partner && used < kMost; }
// His going on, held back by Again, is given back when the one he waits for needs him no more: the friend is gone, or stands above already (a
// friend who joins again is set down beside the host). Else his own people stay below for good. The friend who does go up lets him go on himself.
constexpr uint32_t kGiveBackMs = 8000;
struct Owed {
    bool on = false; uint32_t freeAt = 0;
    void Hold() { on = true; freeAt = 0; }
    // own, went: who has gone up (the host, the friend). there: the friend's body is in this world, at height y.
    bool Step(bool own, bool went, bool there, float y, float level, uint32_t now) {
        if (!on || !own || went || (there && y < level)) { freeAt = 0; return false; }
        if (!freeAt) freeAt = now ? now : 1;
        if (uint32_t(now - freeAt) < kGiveBackMs) return false;
        on = false; return true; }
};
// The place where that lift sets a player down (0.10.34). The level shuts a barrier for players on that very spot as soon as "the
// player" has walked off it, so that nobody stands where the crew climbs up. With two players the first one's walking off shut it before the second was
// lifted: the lift let him go inside a solid box, its nearest side is the one towards the drop, and it pushed him out there, behind the ledge's own
// invisible wall, for good. So the box that shuts it (and lets the crew climb) is not told that anybody has left before both are up.
//   Ledge::Keeps   host: whether this enter or exit of the box is kept from the script.
//   Ledge::Release host: nobody is left to wait for (Owed's rule), so the exit that was kept is given now.
//   Rescue         every machine, its own player: found behind that wall all the same, it is set back onto the ledge.
struct Place {
    uint32_t boxLeaf, boxParent;               // the box around the spot
    uint32_t upLeaf, upParent, upKey;          // the beat (class Taken) of a player who has been set down there
    float at[3], sine, cosine;                 // the barrier's middle and its turn: +z leads away from the drop
    float floors[2][3]; };                     // where a player stood on the ledge, 1.8 m and 2.5 m from the middle
inline constexpr Place Places[] = {
    // M13_Pt01/PTB_PlayerLeaveVicinityOfBoost, ANIM_Plyr_BoostedUp.finished; CollisionBarrier_4 (half sizes 0.75, 1, 0.75), walls CollisionBarrier_1 and _3
    {0xBECB0F55u, 0xFA9A35CFu, 0xF31F4236u, 0xFA9A35CFu, 0xFE677987u, {74.216f, -13.185f, 22.117f}, 0.6354f, 0.7722f,
     {{74.824f, -13.478f, 23.915f}, {73.012f, -13.258f, 24.339f}}}};
static_assert(sizeof(Places) / sizeof(Places[0]) == sizeof(Turns) / sizeof(Turns[0]));
inline int PlaceOf(uint32_t leaf, uint32_t parent) {
    for (unsigned i = 0; i < sizeof(Places) / sizeof(Places[0]); ++i) if (Places[i].boxLeaf == leaf && Places[i].boxParent == parent) return int(i);
    return -1; }
struct Ledge {
    bool held = false; uint32_t kept = 0, released = 0; Owed owed;
    // passes: the ordinary count of both players lets it through (trigger_policy.h Count). one: only one of the two has been set down up there.
    bool Keeps(bool enter, bool passes, bool one) {
        if (!passes) return false;
        if (enter) { if (held) ++kept; return held; }                          // the script has had its enter: one enter, one exit
        held = one; if (held) { ++kept; owed.Hold(); } else owed.on = false;
        return held; }
    // empty: neither stands in the box. Both up and the box left without a word: as if nobody were waited for. The rest is Owed::Step's.
    bool Release(bool empty, bool own, bool partner, bool there, float y, float level, uint32_t now) {
        if (!held) return false;
        if (!empty) { owed.freeAt = 0; return false; }
        const bool both = own && partner;
        if (!owed.Step(own, partner && !both, there && !both, y, level, now)) return false;
        held = false; ++released; return true; }
};
constexpr uint32_t kOutsideMs = 700, kRescueAgainMs = 1000; constexpr unsigned kRescues = 4;
// Behind the ledge's wall (0.46 to 0.66 m behind the middle), at the ledge's height: no way leads there and none back.
inline bool Outside(const Place& p, const float at[3], float level) {
    const float x = at[0] - p.at[0], z = at[2] - p.at[2], side = x * p.cosine - z * p.sine, ahead = x * p.sine + z * p.cosine;
    return at[1] > level && at[1] < p.at[1] + 1.2f && side > -2.f && side < 2.f && ahead < -0.85f && ahead > -3.f; }
struct Rescue {
    uint32_t since = 0, asked = 0; unsigned done = 0;
    bool Step(bool up, bool outside, uint32_t now) {
        if (!up || !outside || done >= kRescues) { since = 0; return false; }
        if (!since) since = now ? now : 1;
        if (uint32_t(now - since) < kOutsideMs || (asked && uint32_t(now - asked) < kRescueAgainMs)) return false;
        asked = now ? now : 1; return true; }
    void Taken() { ++done; since = 0; }
};
// Of the two known floors the one further from the partner, who may stand on one.
inline const float* Floor(const Place& p, bool there, const float partner[3]) {
    auto far2 = [&](const float* f) { const float x = f[0] - partner[0], z = f[2] - partner[2]; return x * x + z * z; };
    return there && far2(p.floors[1]) > far2(p.floors[0]) ? p.floors[1] : p.floors[0]; }
}  // namespace aimp::second_turn
