#pragma once
#include <cmath>
#include <cstdint>

// What a downed player can do while it watches, and the second way back. Pure (tools/test_spectate_watch.cpp); game/spectate.cpp carries it out.
//   [net] spectate_free_look (default 0): the view round the partner stays where the player turns it (mouse or stick); until 0.10.24 it swung back behind the
//     partner after 1.5 s. Space (pad: Y) changes between that and the partner's own eyes.
//   [net] revive_medkit (default 0): the partner of a downed player holds the use key (E, pad: A) beside the body for 6 s and spends a medkit. Save stations bring a
//     player back all the same ([net] spectate_station).
namespace aimp::spectate_watch {
constexpr float kEyeAheadM = 0.06f;          // before the owner's own camera; its body is not drawn meanwhile
struct Eye { float yaw = 0, pitch = 0; bool started = false; };
// FreeCamera looks from (sin yaw cos pitch, -sin pitch, cos yaw cos pitch) x distance to its pivot: the angles for a look along `d`.
inline bool Angles(const float d[3], float& yaw, float& pitch) {
    const float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); if (!std::isfinite(n) || n < 0.5f || n > 1.5f) return false;
    float y = d[1] / n; if (y > 0.985f) y = 0.985f; if (y < -0.985f) y = -0.985f;
    if (d[0] * d[0] + d[2] * d[2] < 1e-6f) return false;
    yaw = std::atan2(-d[0], -d[2]); pitch = std::asin(y); return true;
}
// The samples come 40 times a second and late: the view follows them within about a tenth of a second.
inline void Follow(Eye& e, float yaw, float pitch, float dt) {
    if (!(dt > 0) || dt > 0.25f) dt = 0.033f;
    const float k = e.started ? 1.f - std::exp(-dt * 18.f) : 1.f; float turn = yaw - e.yaw;
    turn = std::remainder(turn, 6.28318531f); e.yaw = std::remainder(e.yaw + turn * k, 6.28318531f); e.pitch += (pitch - e.pitch) * k; e.started = true;
}
struct Press { bool was = true; bool Down(bool is) { const bool now = is && !was; was = is; return now; } };       // one held from before does not count

// A free view stays where it is, also where a wall presses it into the partner's head: the partner is not drawn as long as the camera is that near.
struct Near { bool hides = false; bool Step(bool on, float distance) { hides = on && std::isfinite(distance) && distance < (hides ? 0.95f : 0.75f); return hides; } };

constexpr uint32_t kReviveMs = 6000; constexpr float kReviveM = 1.7f;
struct Revive {
    uint32_t since = 0;
    // True once: the medkit is spent now.
    bool Step(bool on, bool lies, float metres, bool holds, int medkits, uint32_t now) {
        if (!on || !lies || !holds || medkits < 1 || !(metres <= kReviveM)) { since = 0; return false; }
        if (!since) { since = now ? now : 1; return false; }
        if (now - since < kReviveMs) return false;
        since = 0; return true;
    }
    uint32_t LeftMs(uint32_t now) const { return !since || now - since >= kReviveMs ? 0 : kReviveMs - (now - since); }
};
// The metres to the nearest of `count` points; -1: none.
inline float Nearest(const float (*points)[3], unsigned count, const float from[3]) {
    float best = -1;
    for (unsigned i = 0; i < count; ++i) { float s = 0; for (unsigned k = 0; k < 3; ++k) { const float d = points[i][k] - from[k]; s += d * d; } s = std::sqrt(s); if (std::isfinite(s) && (best < 0 || s < best)) best = s; }
    return best;
}
}  // namespace aimp::spectate_watch
