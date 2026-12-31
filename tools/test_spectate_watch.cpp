// Free look, the partner's eyes, the medkit (src/game/spectate_watch.h) and what the notice says about them.
#include "game/spectate_watch.h"
#include "game/spectate_policy.h"
#include "render/hud_notice_policy.h"
#include <array>
#include <cassert>
#include <initializer_list>
#include <cstdio>
namespace w = aimp::spectate_watch;
namespace hn = aimp::hud_notice;
int main() {
    {   // Pressed into the partner's head by a wall: not drawn, and no flicker at the edge.
        w::Near n; assert(!n.Step(true, 2.1f) && !n.Step(true, 0.8f) && n.Step(true, 0.5f) && n.Step(true, 0.9f) && !n.Step(true, 1.0f) && n.Step(true, 0.35f) && !n.Step(false, 0.35f)); }
    {   // Helped up with a medkit: it counts as up from that moment on (Ledger::AboutUp), so a blow to the helper right after is a down, no game over.
        namespace sp = aimp::spectate; sp::Ledger l; assert(l.Lethal(1, true, false, 1000) == sp::Verdict::Downed);
        assert(l.Release(1, 30000) && l.AboutUp(1, 30500) && l.Lethal(0, true, false, 30500) == sp::Verdict::Downed && !l.Stranded(30600)); }
    for (const auto& d : {std::array<float, 3>{0, 0, 1}, {1, 0, 0}, {0.6f, 0.5f, -0.62f}, {-0.3f, -0.8f, 0.52f}}) {      // the camera looks back along its own offset: that is d
        float yaw = 0, pitch = 0; assert(w::Angles(d.data(), yaw, pitch));
        const float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), c = std::cos(pitch), look[3] = {-std::sin(yaw) * c, std::sin(pitch), -std::cos(yaw) * c};
        for (unsigned i = 0; i < 3; ++i) assert(std::fabs(look[i] - d[i] / n) < 1e-3f);
    }
    float a = 0, b = 0; const float none[3] = {0, 0, 0}, up[3] = {0, 1, 0}; assert(!w::Angles(none, a, b) && !w::Angles(up, a, b));
    {   w::Eye e; w::Follow(e, 3.0f, 0.2f, 0.016f); assert(e.yaw == 3.0f);                    // there at once, then the short way round
        for (int i = 0; i < 60; ++i) w::Follow(e, -3.0f, 0, 0.016f); assert(std::fabs(std::remainder(e.yaw + 3.0f, 6.2831853f)) < 1e-2f && std::fabs(e.pitch) < 1e-2f); }
    {   w::Press p; assert(!p.Down(true) && !p.Down(false) && p.Down(true) && !p.Down(true)); }
    {   w::Revive r; unsigned done = 0; for (unsigned t = 1000; t < 6990; t += 10) assert(!r.Step(true, true, 1.0f, true, 2, t)); assert(r.LeftMs(6000) == 1000);
        for (unsigned t = 6990; t < 7100; t += 10) if (r.Step(true, true, 1.0f, true, 2, t)) { done = t; break; } assert(done == 7000);
        for (const int k : {0, 1, 2, 3}) { w::Revive q; for (unsigned t = 1000; t < 20000; t += 10) assert(!q.Step(k != 0, true, k == 1 ? 3.f : 1.f, k != 2, k == 3 ? 0 : 1, t)); }
        w::Revive q; for (unsigned t = 1000; t < 30000; t += 10) assert(!q.Step(true, true, 1, t % 3000 != 0, 1, t)); }                     // let go in between: from the beginning
    {   const float p[2][3] = {{0, 0, 0}, {10, 0, 0}}, from[3] = {7, 0, 4}; assert(std::fabs(w::Nearest(p, 2, from) - 5) < 1e-4f && w::Nearest(p, 0, from) == -1); }
    {   aimp::spectate::Orbit free, tied; free.Start(0, false); tied.Start(0, false);
        for (int i = 0; i < 300; ++i) { free.Follow(1.f, 0, i == 0, 0, false, 1.5f, 0.016f, true); tied.Follow(i ? tied.yaw : 1.f, 0, i == 0, 0, false, 1.5f, 0.016f); }
        assert(std::fabs(free.yaw - 1.f) < 1e-3f && std::fabs(tied.yaw - 1.f) > 1.f); }
    hn::Input in; in.down = true; in.station = true; in.returnInMs = 154200; in.view = 1; in.stationM = 33.6f;
    assert(hn::Text(in) == "You are down. Back in 2:35, or at a save station (34 m from your friend). Space: your friend's eyes");
    in.view = 2; in.stationM = -1; assert(hn::Text(in) == "You are down. Back in 2:35, or at a save station. Space: look around");
    in = {}; in.partnerDown = in.canRevive = in.station = true; in.medkits = 1; assert(hn::Text(in) == "Your friend is down. Hold E beside them (6 s, one medkit), or use a save station.");
    in.medkits = 0; assert(hn::Text(in) == "Your friend is down. You have no medkit to help them up, or use a save station.");
    in.reviveLeftMs = 2500; assert(hn::Text(in) == "Helping your friend up... 3");
    std::puts("spectate watch: ok");
}
