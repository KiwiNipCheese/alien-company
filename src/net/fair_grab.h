#pragma once
#include <algorithm>
#include <cstdint>

// [net] fair_grab (host). The Alien stands, springs and holds its victim 0.55 s after it began to move. The friend sees all of that late: the way plus
// the time NPCs are shown late. For that long, and never longer than kMostMs, an Alien that could grab the friend's copy now is told that no attack is
// within its reach yet, as it was told all the way there: it goes on coming (game/fair_grab.cpp). The host's own player is never asked about here.
//  Pure, tested offline (tools/test_fair_grab.cpp).
namespace aimp::fair_grab {
constexpr uint32_t kMostMs = 200;
constexpr uint32_t kShownLateMs = 100;   // npc_replica_native.cpp kMostDelayMs: how late the friend's game shows NPCs after their samples came
constexpr uint32_t kFastWayMs = 40;      // a way shorter than this (a direct link: 20 to 30): nothing is held back
constexpr uint32_t kForgetMs = 1000;     // out of reach for that long: the next time is a new attack
// Never let it come nearer than this before it may attack: at 1.03 m and less its victim is attached at once instead of after 328 ms, and the friend had less
// time than without any wait (from 1.10 to 1.20 m it was the ordinary
// grab). It runs up to 8 m/s, 0.25 m a frame at 30 fps, so the frame after this one counts, not this one.
constexpr float kNearestM = 1.12f;
constexpr uint32_t kStepMs = 100;        // two looks further apart than this tell nothing about the next frame

// roundTripMs: the measured round trip (frame_window::RttMs), both games' frames in it: what the friend feels holds them too. NetRttMs takes the longest
// recent frame of both off and made 50 to 64 ms of a way of 100. 0: unknown.
constexpr uint32_t HoldMs(uint32_t roundTripMs) {
    const uint32_t way = roundTripMs / 2;
    return way < kFastWayMs ? 0 : (std::min)(way + kShownLateMs, kMostMs);
}

// One attacker. Asked every time retail has worked out whether an attack on the friend's copy is within its reach.
struct Hold {
    uintptr_t attacker = 0;
    uint32_t since = 0, seen = 0, heldMs = 0, lookedAt = 0;
    float lastApart = -1;
    bool open = false, released = false;
    enum class Step : uint8_t { Nothing, Began, Holds, Released, Allowed };
    // apart: metres to its victim now; less than nothing: unknown.
    Step Ask(uintptr_t who, bool within, uint32_t now, uint32_t holdMs, float apart) {
        if (attacker != who) { *this = {}; attacker = who; }
        const float step = lastApart > apart && uint32_t(now - lookedAt) <= kStepMs ? lastApart - apart : 0.f;
        lastApart = apart; lookedAt = now;
        if (apart - step < kNearestM) holdMs = 0;
        if (open && uint32_t(now - seen) >= kForgetMs) open = released = false;
        if (!within) return Step::Nothing;          // a flicker does not start the time anew: it is never held longer than holdMs
        seen = now;
        if (!open) { open = true; released = holdMs == 0; since = now; heldMs = 0; return released ? Step::Released : Step::Began; }
        if (released) return Step::Allowed;
        if (uint32_t(now - since) < holdMs) return Step::Holds;
        released = true; heldMs = uint32_t(now - since); return Step::Released;
    }
    static constexpr bool Refuses(Step s) { return s == Step::Began || s == Step::Holds; }
};
}
