#pragma once
#include <cmath>

// Pure rules of the "nearer player" gates (src/game/nearer_player.h): which of
// the host's player and the client's copy a retail players[0] read answers.
namespace aimp::nearer_player {

// The retail thresholds (squared metres): 325330's sight-ray priority bubble
// [11EDCAC] = 400 (20 m) and 2D7040's NPC-prey relevance [11C693C] = 100 (10 m).
constexpr float kSightBubble2 = 400.0f;
constexpr float kPreyRadius2 = 100.0f;
// The idle fallback keeps its player until the other one is this much nearer (metres).
constexpr float kIdleHysteresisM = 2.0f;

inline float Dist2(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}
inline bool Finite(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

// 325330 (inline players[0] at 325829): a sight ray between `a` and `b` gets
// ray-pool priority 1 when either end is within 20 m of the player, or the
// ends are within 20 m of each other; else priority 0.
inline float PairMin2(const float a[3], const float b[3], const float player[3]) {
    const float da = Dist2(a, player), db = Dist2(b, player);
    return da < db ? da : db;
}
inline bool SightPriority(float pair2, float player2) { return player2 < kSightBubble2 || pair2 < kSightBubble2; }

struct SightChoice { bool copy = false, retailPriority = false, priority = false; };
// The copy answers when it is strictly nearer to the pair than the host's player.
inline SightChoice Sight(const float a[3], const float b[3], const float host[3], const float copy[3]) {
    const float pair2 = Dist2(a, b), host2 = PairMin2(a, b, host), copy2 = PairMin2(a, b, copy);
    SightChoice c;
    c.copy = copy2 < host2;
    c.retailPriority = SightPriority(pair2, host2);
    c.priority = SightPriority(pair2, c.copy ? copy2 : host2);
    return c;
}

struct PreyChoice { bool copy = false, retailRelevant = false, relevant = false; };
// 2D7040 (inline players[0] at 2D717B): an NPC target with stale senses stays
// relevant within 10 m of the player; the nearer player of the two answers.
inline PreyChoice Prey(const float target[3], const float host[3], const float copy[3]) {
    const float host2 = Dist2(target, host), copy2 = Dist2(target, copy);
    PreyChoice c;
    c.copy = copy2 < host2;
    c.retailRelevant = host2 < kPreyRadius2;
    c.relevant = (c.copy ? copy2 : host2) < kPreyRadius2;
    return c;
}

// 00C1C0 (38BAF0 at 00C291): an NPC without a selected target falls back to
// the player; it keeps the one it had until the other is kIdleHysteresisM nearer.
inline bool IdleCopy(bool hadCopy, const float npc[3], const float host[3], const float copy[3]) {
    const float dh = std::sqrt(Dist2(npc, host)), dc = std::sqrt(Dist2(npc, copy));
    return hadCopy ? !(dh + kIdleHysteresisM < dc) : dc + kIdleHysteresisM < dh;
}

} // namespace aimp::nearer_player
