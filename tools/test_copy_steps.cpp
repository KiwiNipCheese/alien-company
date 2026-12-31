// The rules for the steps of the two players (src/game/copy_steps_policy.h). Pure; the retail code they answer runs in tools/snapshot/step_banks_check.py.
#include "../src/game/copy_steps_policy.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp::copy_steps;

int main() {
    static_assert(kFootsteps == 0x8E31CC26u && kFirst == 0x6C66DC41u && kRun == 0x2A72B9A8u && kWalk == 0x7DB16DBEu && kSneak == 0xABF3E36Bu && kScuff == 0x8B012044u, "ids");
    const Pair metal{1, 9}, grate{2, 9}, carpet{3, 9}, none{};
    {   // both players' banks stay, what a player has left may go, an NPC's distance is not touched
        Slot s[kSlots]; s[0] = {metal, 100}; s[1] = {grate, 0}; s[2] = {carpet, 0}; s[3] = {{1, 8}, 24.f};
        const Pair players[2] = {metal, grate};
        assert(Keep(s, players, 2) == 0 && s[0].priority == 0 && s[1].priority == 0 && s[2].priority == kMayGo && s[3].priority == 24.f && s[4].priority == kMayGo);
    }
    {   // missing: named by player; a player without a step yet asks for nothing and frees nothing of the other
        Slot s[kSlots]; s[0] = {metal, 0};
        const Pair own[2] = {metal, grate}, alone[2] = {metal, none}, nobody[2] = {none, none};
        assert(Keep(s, own, 2) == 2 && Keep(s, alone, 2) == 0 && s[0].priority == 0);
        assert(Keep(s, nobody, 2) == 0 && s[0].priority == kMayGo);
    }
    {   // asked again: not at once, three times at most, and anew once it was there or the ground is another
        Ask a; unsigned asked = 0;
        assert(!a.Step(metal, true, 1000) && !a.Step(metal, true, 1200) && a.Step(metal, true, 1250) && !a.Step(metal, true, 1700) && a.Step(metal, true, 1750));
        for (uint32_t t = 1751; t < 20000; t += 10) asked += a.Step(metal, true, t);
        assert(asked == 1 && !a.Step(metal, false, 20000) && !a.Step(metal, true, 20010) && a.Step(metal, true, 20260));
        assert(!a.Step(grate, true, 20300) && a.Step(grate, true, 20550));
        Ask wrap; assert(!wrap.Step(metal, true, 0xFFFFFFF0u) && wrap.Step(metal, true, 0xFFFFFFF0u + 250u));      // the tick count turns over
        Ask nothing; assert(!nothing.Step(none, true, 1) && !nothing.Step(none, true, 9999));
    }
    {   // a bank whose load failed: not one still loading, once per wait, longer each time, and never for ever
        static_assert(StateOf(false, true, true, false) == Bank::Loading && StateOf(false, true, false, false) == Bank::Failed && StateOf(false, false, false, false) == Bank::Failed, "states");
        static_assert(StateOf(true, true, false, false) == Bank::Loaded && StateOf(false, true, false, true) == Bank::Loaded, "states");
        Failed f;
        for (uint32_t t = 0; t < 5000; t += 10) assert(!f.Step(metal, Bank::Loading, t) && !f.Step(metal, Bank::Absent, t) && !f.Step(metal, Bank::Loaded, t));
        assert(!f.Step(metal, Bank::Failed, 6000) && !f.Step(metal, Bank::Failed, 6240) && f.Step(metal, Bank::Failed, 6250));
        assert(!f.Step(metal, Bank::Absent, 6300) && !f.Step(metal, Bank::Failed, 6500) && !f.Step(metal, Bank::Failed, 6990) && f.Step(metal, Bank::Failed, 7000));
        unsigned more = 0; for (uint32_t t = 7010; t < 90000; t += 10) more += f.Step(metal, Bank::Failed, t);
        assert(more == Failed::kTimes - 2 && !f.Step(metal, Bank::Loaded, 90000) && !f.Step(metal, Bank::Failed, 90010) && f.Step(metal, Bank::Failed, 90260));
        assert(!f.Step(grate, Bank::Failed, 90300) && f.Step(grate, Bank::Failed, 90550) && !f.Step(none, Bank::Failed, 99999));
        // Emptied it is missing, and the same rule as before asks for it.
        Slot s[kSlots]; s[0] = {metal, 0}; const Pair alone[2] = {none, metal}; assert(Keep(s, alone, 2) == 0); s[0].pair = {}; assert(Keep(s, alone, 2) == 2);
    }
    {   // only the 2D recording is replaced, and a stand-in's gait goes through the same rule
        const uint32_t trainers = WwiseId("TRAINERS"), solid = WwiseId("METAL_SOLID");
        assert(Gait(kFootsteps, kLoose, trainers, kRun, 0) == kWalk && Gait(kFootsteps, kLoose, WwiseId("BOOTS"), kRun, 0) == kWalk);
        assert(Gait(kFootsteps, kLoose, kSpaceboots, kRun, 0) == kRun && Gait(kFirst, kLoose, trainers, kRun, 0) == kRun);
        assert(Gait(kFootsteps, solid, trainers, kRun, 0) == kRun && Gait(kFootsteps, kLoose, trainers, kSneak, 0) == kSneak);
        assert(Gait(kFootsteps, solid, trainers, kScuff, kRun) == kRun && Gait(kFootsteps, kLoose, trainers, kScuff, kRun) == kWalk);
    }
    // Stand-ins: only for events the copy may not post, each once, and what plays is allowed there.
    using aimp::full_player_audio::EventAllowed;
    for (unsigned i = 0; i < kStandInCount; ++i) {
        const auto& s = kStandIns[i];
        assert(!EventAllowed(s.event) && StandInFor(s.event) == int(i) && (s.gait != 0) != (s.plays != 0));
        if (s.plays) assert(EventAllowed(s.plays));
    }
    for (uint32_t e : {0u, kFootsteps, WwiseId("PLAY_PLAYER_FOOTSTEP_TRIGGER"), WwiseId("Player_Breath"), WwiseId("Play_Foley_Player_Land_Fatal")}) assert(StandInFor(e) == -1);
    Count c; c.Add(kFootsteps, kRun, 5); c.Add(kFirst, kWalk, 0); const Count at = c; c.Add(kFootsteps, kScuff, 1);
    assert(c.steps == 3 && c.run == 1 && c.walk == 1 && c.scuff == 1 && c.general == 1 && c.silent == 1 && c.Since(at).steps == 1 && c.Since(at).general == 0);
    std::printf("copy steps PASS: banks of both players kept, asked for again, 2D run and body sounds replaced\n");
    return 0;
}
