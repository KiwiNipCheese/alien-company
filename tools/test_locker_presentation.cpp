// The partner's cupboard as this machine shows it (src/game/locker_presentation.h): the door's nodes, the positioned sounds.
#include "../src/game/locker_presentation.h"
#include "../src/game/full_player_audio_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
namespace lp = aimp::locker_presentation;

int main() {
    using aimp::full_player_audio::EventAllowed; using aimp::full_player_audio::WwiseId;
    static_assert(lp::kLatchOpen == WwiseId("Play_DOOR_DOOR_SML_C_Latch_Open") && lp::kLatchClose == WwiseId("Play_DOOR_DOOR_SML_C_Latch_Close"));
    static_assert(lp::kLowOpen == WwiseId("Play_DOORS_DOOR_SML_LOW_VENT_Lock_Open") && lp::kLowClose == WwiseId("Play_DOORS_DOOR_SML_LOW_VENT_Lock_Close"));
    static_assert(lp::kClothes == WwiseId("Play_Foley_NPC_Overalls_Medium"));
    // The authored ones are 2D: never on the copy. Every stand-in is positioned.
    for (const char* flat : {"play_hiding_locker_in", "play_hiding_locker_out", "play_hiding_locker_low_in", "play_hiding_locker_low_out",
                             "Player_HoldBreath_Inhale", "Player_HoldBreath_Exhale"}) assert(!EventAllowed(WwiseId(flat)));
    for (const auto& k : lp::kKinds) for (const auto* row : {k.in, k.out})
        for (unsigned i = 0; i < lp::kCues; ++i) { assert(EventAllowed(row[i].event)); assert(!i || row[i].atMs > row[i - 1].atMs); }
    // The three ways to hear it ([spawn] locker_sound): the names, what is positioned, and how far the 2D recording reaches.
    static_assert(lp::kIn == WwiseId("play_hiding_locker_in") && lp::kOut == WwiseId("play_hiding_locker_out"));
    static_assert(lp::kLowIn == WwiseId("play_hiding_locker_low_in") && lp::kLowOut == WwiseId("play_hiding_locker_low_out"));
    static_assert(lp::kBox == WwiseId("Play_DOOR_Locker_Trongbox") && lp::kBoxStop == WwiseId("Stop_DOOR_Locker_Trongbox"));
    assert(EventAllowed(lp::kBox) && EventAllowed(lp::kBoxStop) && !EventAllowed(lp::kFarClothes));
    for (const auto& k : lp::kKinds) for (const auto voice : {lp::Voice::Authored, lp::Voice::Strongbox, lp::Voice::Latch})
        for (const auto use : {lp::Use::In, lp::Use::Out, lp::Use::TornByAlien, lp::Use::TornByAndroid}) {
            const auto* cues = lp::Cues(k, voice, use); unsigned near_ = 0, far_ = 0; bool flat = false;
            for (unsigned i = 0; i < lp::kCues; ++i) { assert(!i || cues[i].atMs > cues[i - 1].atMs);
                const auto close = lp::Heard(cues[i].event, 1.f, 5.f), away = lp::Heard(cues[i].event, 5.1f, 5.f); near_ += close != 0; far_ += away != 0;
                assert(!away || EventAllowed(away)); assert(!close || EventAllowed(close) || lp::Authored(close)); flat = flat || lp::Authored(close);      // never in the head from afar
                assert(!lp::Authored(lp::Heard(cues[i].event, -1.f, 5.f)) && close != lp::kFarClothes && away != lp::kFarClothes); }
            assert(near_ && far_ && flat == (voice == lp::Voice::Authored)); if (voice == lp::Voice::Authored) assert(near_ == 1 && far_ == 1);
        }
    assert(lp::Cues(lp::kKinds[1], lp::Voice::Authored, lp::Use::In)[0].event == lp::kLowIn && lp::Cues(lp::kKinds[0], lp::Voice::Authored, lp::Use::In)[0].event == lp::kIn);
    { lp::Sounds first; lp::Progress still; first.Begin(lp::Cues(lp::kKinds[0], lp::Voice::Authored, lp::Use::In), 77); assert(first.Due(77, still) == lp::kIn); }     // at once
    // Torn open by who drags the hider out: five doors of its own each, positioned sounds, the Alien's stays open.
    for (const auto& k : lp::kKinds) {
        for (unsigned i = 0; i < 5; ++i) { assert(k.dragged[i] && k.dragged[i] != k.enter && k.dragged[i] != k.exit); for (unsigned j = 0; j < i; ++j) assert(k.dragged[i] != k.dragged[j]); }
        for (const auto& row : k.torn) for (unsigned i = 0; i < lp::kCues; ++i) { assert(!row[i].event || EventAllowed(row[i].event)); assert(!i || row[i].atMs > row[i - 1].atMs); }
        lp::Sounds torn; lp::Progress still; torn.Begin(k.torn[0], 0); assert(torn.Due(9000, still) && torn.Due(9000, still) == lp::kClothes && !torn.Due(9000, still) && !torn.Due(9999, still));
        assert(k.torn[1][2].event == k.out[2].event);
    }

    aimp::entity_path::Path spot; spot.count = 5;
    const uint32_t ids[] = {0x11111111u, 0x22222222u, 0x33333333u, lp::kDoorOwner, 0xDEF5FEC9u}; std::memcpy(spot.ids.data(), ids, sizeof(ids));
    const auto* door = lp::KindOf(spot); assert(door && !std::strcmp(door->name, "cupboard"));
    uint32_t pair[2]{}, want[2]{}; const uint32_t beside[] = {ids[0], ids[1], ids[2], door->enter};      // in the door, where the owner is
    assert(lp::PairBeside(spot, door->enter, pair) && aimp::trigger_policy::PathPair(beside, 4, want) && pair[0] == door->enter && pair[1] == want[1]);
    spot.ids[3] = lp::kTrolleyOwner; assert(!std::strcmp(lp::KindOf(spot)->name, "trolley"));
    spot.ids[3] = 0xEFB20D17u; assert(!lp::KindOf(spot));                                               // the level's shared instance is no cupboard
    spot.count = 2; assert(!lp::KindOf(spot) && !lp::PairBeside(spot, door->enter, pair));

    lp::Sounds s; lp::Progress none; assert(!s.Due(5, none));
    lp::Cue cues[lp::kCues] = {{100, lp::kLatchOpen}, {700, lp::kClothes}, {1200, lp::kLatchClose}};
    const uint32_t t = 0xFFFFFF00u;                                                                      // across the tick wrap
    s.Begin(cues, t); assert(!s.Due(t + 99, none) && s.Due(t + 100, none) == lp::kLatchOpen && !s.Due(t + 101, none));
    assert(s.Due(t + 5000, none) == lp::kClothes && s.Due(t + 5000, none) == lp::kLatchClose && !s.Due(t + 9000, none));   // late: each once, in order
    s.Begin(cues, t); assert(s.Due(t + 100, none)); s.Begin(cues, t + 200); assert(!s.Due(t + 299, none) && s.Due(t + 300, none) == lp::kLatchOpen);
    s.Stop(); assert(!s.Due(t + 9000, none));

    // The door's rest of the last use (2.31) is no progress; its own time is, and the sounds wait for it.
    lp::Progress d; d.Begin(pair); d.See(2.31f, 1000); d.See(2.31f, 1100); assert(d.advance == 0 && !d.Moving(1100));
    s.Begin(cues, 1000); assert(!s.Due(1050, d));
    d.See(0.f, 1500); d.See(0.05f, 1550); assert(d.Moving(1550) && !s.Due(1550, d));                      // started 0.5 s late
    d.See(0.15f, 1650); assert(s.Due(1650, d) == lp::kLatchOpen && !s.Due(1650, d));
    d.See(0.8f, 2300); assert(s.Due(2300, d) == lp::kClothes && !s.Due(2300, d));
    assert(s.Due(2600, d) == lp::kLatchClose);                                                            // it stopped moving: the clock
    d.Begin(pair); assert(d.advance == 0 && d.time < 0 && !d.Moving(2600));
    std::printf("locker presentation PASS\n"); return 0;
}
