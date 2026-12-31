#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

// The picture of a replica that is set down somewhere else in plain sight: the Alien is put at the host's place when its grab begins (npc_kind::Drive
// alignPairedBegin), 1.6 to 1.85 m in one frame. The body is there at once (the grab needs it), the picture goes the same stretch in 100 to 150 ms.
// npc_pose_native.cpp moves the drawn bones by what Step returns. Pure, tested offline (tools/test_fair_grab.cpp).
namespace aimp::npc_glide {
constexpr float kLeastM = .35f, kMostM = 3.0f, kHeightM = .5f;   // less: a step; more, or up and down: another place (a vent), drawn as it is
constexpr float kFastestMps = 14.f, kSpareM = .2f;               // what a frame's own running explains is no jump
constexpr uint32_t kFrameMs = 120;                               // not drawn for longer: nothing to go on from
inline float LastsMs(float metres) { return (std::min)(100.f + 30.f * metres, 150.f); }

struct Glide {
    float place[3]{}, from[3]{}, drawn[3]{};
    uint32_t at = 0, began = 0;
    float lasts = 0;
    bool any = false, on = false;
    uint32_t glides = 0;
    // place_: where this frame would draw it. out: what to add to that. False: nothing to add.
    bool Step(const float place_[3], bool visible, uint32_t now, float out[3]) {
        out[0] = out[1] = out[2] = 0;
        if (!visible || !any || uint32_t(now - at) > kFrameMs) {
            const uint32_t kept = glides; *this = {}; glides = kept;
            any = visible; at = now; std::memcpy(place, place_, 12); std::memcpy(drawn, place_, 12);
            return false;
        }
        const float dx = place_[0] - place[0], dz = place_[2] - place[2], d = std::hypot(dx, dz), dt = float(uint32_t(now - at)) * .001f;
        if (d >= kLeastM && d <= kMostM && d > kSpareM + kFastestMps * dt && std::fabs(place_[1] - place[1]) <= kHeightM) {
            for (unsigned k = 0; k < 3; ++k) from[k] = drawn[k] - place_[k];
            began = at; lasts = LastsMs(d); on = true; ++glides;
        }
        if (on) {
            const float s = float(uint32_t(now - began)) / lasts;
            if (s >= 1.f) on = false;
            else { const float left = 1.f - s * s * (3.f - 2.f * s); for (unsigned k = 0; k < 3; ++k) out[k] = from[k] * left; }
        }
        at = now; std::memcpy(place, place_, 12);
        for (unsigned k = 0; k < 3; ++k) drawn[k] = place_[k] + out[k];
        return on;
    }
};
}
