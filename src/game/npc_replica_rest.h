#pragma once
#include "net/npc_position_wire.h"

// Friend: a character whose host stands where its replica cannot. Set down on the host's place, the engine moves it off again (a chair, somebody else there), and as
// it then stood further off than the drive walks, it was set down again after every pause: one person in HAB_SHOPPINGCENTRE 847 times, twice a second, 0.93 m each. After kTries times on the same place it stays where it got to, until its host goes somewhere else.
// Pure, tested offline (tools/test_npc_replica_rest.cpp).
namespace aimp::npc_replica_rest {
constexpr unsigned kTries = 3;
constexpr uint32_t kStaysMs = 2000; // on its place for so long after it was set down: it can stand there
constexpr float kSameM = .25f;      // the host still stands there
constexpr float kNearM = 2.f;       // npc_replica_native.cpp kLandedNearM: further off is not beside it
struct Landings {
    float at[3]{}; unsigned times = 0;
    void SetDown(const float* place) {
        if (times && npc_position::Distance(at, place) <= kSameM) { ++times; return; }
        for (unsigned i = 0; i < 3; ++i) at[i] = place[i];
        times = 1;
    }
    void Stays() { times = 0; }
    // place: where the host stands now; apart: the replica from it.
    bool Rests(const float* place, float apart) const { return times >= kTries && apart <= kNearM && npc_position::Distance(at, place) <= kSameM; }
};
}
