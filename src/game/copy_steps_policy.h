#pragma once
#include "game/full_player_audio_policy.h"
#include <cstdint>

// The steps of the two players ([spawn] remote_steps; copy_steps.cpp). Pure: what is decided, tested offline.
//
// Retail AI.exe dde66521..., RVAs:
//   3C71B0  every frame, every character: a foot of the animation comes down (28D670: within 0.2 s of its plant, the feet in turn) -> 39FA90 and,
//           on its own, the noise the AI hears. Nothing here touches that noise.
//   39FA90  the sound component's step: FOOTSTEPS with the arguments Character_Type, Gender (never given), Surface_Type, Footwear_Type, Footstep_Type.
//           384580 picks the last one from body+184, the speed the body really moves with (38B430): below 0.3 m/s SCUFF, below 1 or crouched SNEAK,
//           below 3 WALK, else RUN.
//   2B6F00  asked once, when the ground under a step is another than under the step before: this pair of shoe and ground needs its bank FS_<shoe>_<ground>.
//   2B7010  every frame: ten slots for those banks (sound system +268, 1C each). A new pair takes the slot with the highest priority number: the distance
//           it was asked for from, 0 for a player, 100 for "may go". It knows one player: whatever is found or asked for next to a slot at 0 puts that slot
//           to 100, although its player still stands on that ground. Its bank goes with the next new pair, and nobody asks for it again before the ground changes.
//   2B6FC0  the pair has no loaded slot: FIRST_FOOTSTEPS instead, one quiet recording per ground, the same for every step.
// With two players walking about this is the usual state after a while, for the own steps too (tools/snapshot/step_banks_check.py plays it through).
namespace aimp::copy_steps {
using full_player_audio::WwiseId;
constexpr uint32_t kFootsteps = WwiseId("FOOTSTEPS"), kFirst = WwiseId("FIRST_FOOTSTEPS");
constexpr uint32_t kRun = WwiseId("RUN"), kWalk = WwiseId("WALK"), kSneak = WwiseId("SNEAK"), kScuff = WwiseId("SCUFF");
constexpr uint32_t kLoose = WwiseId("METAL_GRATE_LOOSE"), kSpaceboots = WwiseId("SPACEBOOTS");
inline bool IsStep(uint32_t event) { return event == kFootsteps || event == kFirst; }

// ---- the banks ----
constexpr unsigned kSlots = 10;
constexpr float kMayGo = 100.f;
struct Pair { uint32_t ground = 0, shoe = 0; bool operator==(const Pair& o) const { return ground == o.ground && shoe == o.shoe; } explicit operator bool() const { return ground && shoe; } };
struct Slot { Pair pair; float priority = kMayGo; };
// The slots of what the players stand on now stay at 0; one at 0 that no player stands on any more may go. Bit i of the result: players[i] has no slot.
inline unsigned Keep(Slot (&slots)[kSlots], const Pair* players, unsigned count) {
    unsigned missing = 0;
    for (unsigned p = 0; p < count; ++p) {
        if (!players[p]) continue;
        bool found = false;
        for (const auto& s : slots) found |= s.pair == players[p];
        if (!found) missing |= 1u << p;
    }
    for (auto& s : slots) {
        if (!s.pair.ground) continue;
        bool wanted = false;
        for (unsigned p = 0; p < count; ++p) wanted |= players[p] && s.pair == players[p];
        if (wanted) s.priority = 0; else if (s.priority == 0) s.priority = kMayGo;
    }
    return missing;
}
// When a missing bank is asked for again: not in the frame its step asked for it, and not for ever for a pair no bank exists of.
struct Ask {
    static constexpr uint32_t kWaitMs = 250, kAgainMs = 500; static constexpr unsigned kTimes = 3;
    Pair pair; uint32_t since = 0, asked = 0; unsigned times = 0; bool gone = false;
    bool Step(const Pair& now, bool missing, uint32_t ms) {
        if (!(now == pair)) { *this = {}; pair = now; }
        if (!missing || !now) { gone = false; times = 0; return false; }
        if (!gone) { gone = true; since = ms; return false; }
        if (uint32_t(ms - since) < kWaitMs || times >= kTimes || (times && uint32_t(ms - asked) < kAgainMs)) return false;
        asked = ms; ++times; return true;
    }
};

// A slot has its pair, but the load of its bank failed (the callback 45C7A0 leaves the bank neither loading (+C) nor loaded (+D)). Nobody asks again: 2B7010
// finds the pair in its slot, and Ask above does not miss it. Every step there is the general sound until the ground is another one
// (8 of 8). Such a slot is emptied; then it is missing, and asked for like any other.
enum class Bank { Absent, Loading, Failed, Loaded };
constexpr Bank StateOf(bool slotLoaded, bool bankThere, bool loading, bool loaded) {
    return slotLoaded || (bankThere && loaded) ? Bank::Loaded : bankThere && loading ? Bank::Loading : Bank::Failed;
}
struct Failed {
    static constexpr uint32_t kWaitMs = 250; static constexpr unsigned kTimes = 6;      // 0.25, 0.5, 1, 2, 4, 8 s; a bank that never loads is left alone then
    Pair pair; uint32_t since = 0; unsigned times = 0; bool waiting = false;
    bool Step(const Pair& now, Bank state, uint32_t ms) {
        if (!(now == pair)) { *this = {}; pair = now; }
        if (!now || state != Bank::Failed) { waiting = false; if (state == Bank::Loaded) times = 0; return false; }
        if (!waiting) { waiting = true; since = ms; return false; }
        if (times >= kTimes || uint32_t(ms - since) < (kWaitMs << times)) return false;
        ++times; waiting = false; return true;
    }
};

// ---- the arguments of a step (456580's parameters: pairs {name, id} from +24, their number at +BD) ----
constexpr unsigned kParams = 0xC4, kPairs = 0x24, kPairCount = 0xBD;
constexpr unsigned kGround = 2, kShoe = 3, kGait = 4, kArguments = 5;
// What the partner's step is posted as. wanted: a gait asked for by a stand-in, 0 = none.
// Running over loose grating is the one recording of the NPC branch that is 2D (every shoe but the space boots): it would play in the head of whoever is
// anywhere in the level. The walking one of the same bank is positioned.
inline uint32_t Gait(uint32_t event, uint32_t ground, uint32_t shoe, uint32_t gait, uint32_t wanted) {
    if (wanted) gait = wanted;
    return event == kFootsteps && gait == kRun && ground == kLoose && shoe != kSpaceboots ? kWalk : gait;
}

// ---- 2D recordings of the partner's own body and what plays at it instead ----
struct StandIn { uint32_t event; uint32_t gait; uint32_t plays; };   // gait: a native step of that kind; plays: this positioned event
constexpr StandIn kStandIns[] = {
    {WwiseId("Play_Foley_Player_Land_Normal"), kRun, 0}, {WwiseId("Play_Foley_Player_Land_Medium"), kRun, 0}, {WwiseId("Play_Foley_Player_Land_Injured"), kRun, 0},
    {WwiseId("play_ladder_footstep"), kSneak, 0}, {WwiseId("play_ladder_clothing_and_rucksack"), 0, WwiseId("Play_Foley_NPC_Overalls_Slow")},
    {WwiseId("Play_Player_MANTLE_1m"), 0, WwiseId("Play_Foley_NPC_Overalls_Medium")}, {WwiseId("Play_Player_MANTLE_1_5m"), 0, WwiseId("Play_Foley_NPC_Overalls_Medium")},
    {WwiseId("Play_Fabric_Vent_Transition"), 0, WwiseId("Play_Foley_NPC_Overalls_Medium")},
    {WwiseId("Play_Foley_Player_Arm_Fast"), 0, WwiseId("Play_Foley_NPC_Arm_Fast")}, {WwiseId("Play_Foley_Player_Arm_Slow"), 0, WwiseId("Play_Foley_NPC_Arm_Slow")},
    {WwiseId("Play_Foley_Player_Generic_Fast"), 0, WwiseId("Play_Foley_NPC_Overalls_Fast")}, {WwiseId("Play_Foley_Player_Generic_Medium"), 0, WwiseId("Play_Foley_NPC_Overalls_Medium")},
    {WwiseId("Play_Foley_Player_Generic_Slow"), 0, WwiseId("Play_Foley_NPC_Overalls_Slow")},
    {WwiseId("PLAY_FOLEY_PLAYER_CROUCH"), 0, WwiseId("Play_Foley_NPC_Overalls_Slow")}, {WwiseId("PLAY_FOLEY_PLAYER_UNCROUCH"), 0, WwiseId("Play_Foley_NPC_Overalls_Slow")},
};
constexpr unsigned kStandInCount = sizeof(kStandIns) / sizeof(kStandIns[0]);
inline int StandInFor(uint32_t event) { for (unsigned i = 0; i < kStandInCount; ++i) if (event && kStandIns[i].event == event) return int(i); return -1; }
constexpr uint32_t kStaleMs = 200;       // asked for this long ago (the world stood still): no longer heard
constexpr uint32_t kStepApartMs = 120;   // the animation's own step sounded just now: no second one

// ---- what is counted ----
struct Count {
    uint32_t steps = 0, run = 0, walk = 0, sneak = 0, scuff = 0, general = 0, silent = 0;
    void Add(uint32_t event, uint32_t gait, uint32_t playing) {
        ++steps; ++(gait == kRun ? run : gait == kWalk ? walk : gait == kSneak ? sneak : scuff);
        if (event == kFirst) ++general; if (!playing) ++silent;
    }
    Count Since(const Count& o) const { return {steps - o.steps, run - o.run, walk - o.walk, sneak - o.sneak, scuff - o.scuff, general - o.general, silent - o.silent}; }
};
}