#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>

// How far ahead a followed Alien is asked to walk ([net] alien_walk_on; npc_replica_native.cpp) and what counts as a doubled footfall (alien_steps.cpp).
// Pure, tested offline. Retail AI.exe dde66521..., RVAs:
//   2813A0  a walk request (type 9) hands the steering its distance: steering+4 = request+24, anew with every refresh (+34).
//   5CE00   every update: 5B390 asks whether to stop now. Yes = "Stop moving" (63C00: action 59), no = "Moving" (50710: action 56).
//   5B390   yes when 40400, the way this character needs to come to rest at its present speed, is more than steering+4.
//   40400   out of the steering's own table: four speeds at +4C, four distances at +6C.
// The drive asked for 0.8 m, always. A Joe comes to rest within that; an Alien does not. So the friend's Alien was told to stop in the frame after every start:
// start 55 for a frame, stop 59 for half a second, start again, for as long as it walked. The picture is the host's pose, nobody sees it. But the steps are made by
// the animation this body plays (3C71B0), and a stop sets both feet down, about 150 ms apart: the doubled steps.
namespace aimp::npc_walk_ahead {
constexpr uintptr_t kTable = 0x6C; constexpr unsigned kRows = 4;
constexpr float kBefore = .8f, kSpare = 1.f, kMost = 12.f;
inline std::atomic<bool> walkOn{true};       // [net] alien_walk_on, set by npc_position_channel.cpp
// table: the four distances of the character's own steering. Anything but four plausible numbers: as before.
inline float Distance(const float (&table)[kRows], bool on) {
    if (!on) return kBefore;
    float most = 0;
    for (float d : table) { if (!std::isfinite(d) || d < 0 || d > kMost) return kBefore; if (d > most) most = d; }
    return most + kSpare > kBefore ? most + kSpare : kBefore;
}
// Two footfalls of one Alien this close together are heard as one step doubled. Walking its feet come down 500 to 850 ms apart.
constexpr uint32_t kDoubledMs = 200;
struct Gaps {
    uint32_t steps = 0, doubled = 0, last = 0; bool any = false;
    bool Step(uint32_t ms) { const bool twice = any && uint32_t(ms - last) < kDoubledMs; ++steps; doubled += twice; last = ms; any = true; return twice; }
    void Minute() { steps = doubled = 0; }
};
}
