// The partner's whole body at devices, in vents and at cupboards (src/game/copy_body.h, havok_clip.h): the rules, without the game's file.
#include "core/body_parts.h"
#include "game/copy_body.h"
#include <cstring>
#include <cassert>
#include <cstdio>
#include <memory>
#include <set>
#include <vector>
using namespace aimp;
namespace cb = copy_body;
static bool Near(float a, float b, float by = 0.002f) { return std::fabs(a - b) <= by; }

// A small human of the bones the solver names: x lateral (left negative), y up, z forward; every bone's own axes are the model's.
using bones::Trs;
struct Body {
    static constexpr unsigned N = 24; int16_t parents[N]; Trs rest[N]; cb::Rig rig;
    unsigned n = 0;
    int Add(int p, float x, float y, float z) { parents[n] = int16_t(p); rest[n].t[0] = x; rest[n].t[1] = y; rest[n].t[2] = z; return int(n++); }
    Body() {
        const int root = Add(-1, 0, 0, 0), hips = Add(root, 0, 0.93f, 0); int thigh[2], calf[2], foot[2], toe[2];
        for (int s = 0; s < 2; ++s) { thigh[s] = Add(hips, s ? 0.09f : -0.09f, 0, 0); calf[s] = Add(thigh[s], 0, -0.45f, 0.02f); foot[s] = Add(calf[s], 0, -0.42f, -0.02f); toe[s] = Add(foot[s], 0, -0.05f, 0.14f); }
        const int spine = Add(hips, 0, 0.12f, 0), neck = Add(spine, 0, 0.41f, 0), head = Add(neck, 0, 0.12f, 0.02f); cp_arms(spine);
        rig.count = n; rig.parents = parents; rig.reference = rest;
        rig.limbs = {{thigh[0], thigh[1]}, {calf[0], calf[1]}, {rig.arms[0].arm, rig.arms[1].arm}}; rig.low = {hips, spine, neck, head, {foot[0], foot[1]}, {toe[0], toe[1]}};
    }
    void cp_arms(int spine) { for (int s = 0; s < 2; ++s) { const float x = s ? 1.f : -1.f; auto& a = rig.arms[s]; a.shoulder = Add(spine, x * 0.05f, 0.36f, 0); a.arm = Add(a.shoulder, x * 0.12f, 0, 0); a.fore = Add(a.arm, x * 0.02f, -0.28f, 0); a.hand = Add(a.fore, 0, -0.26f, 0.01f); } }
    std::vector<Trs> Pose() const { std::vector<Trs> m(rest, rest + n); for (unsigned i = 0; i < n; ++i) if (parents[i] >= 0) m[i] = bones::Compose(m[parents[i]], rest[i]); return m; }
};
static void cp_solve(const cb::Rig& r, std::vector<bones::Trs>& m, unsigned s, const float goal[3], const float hint[3]) { copy_pose::Solve(m.data(), r.count, r.parents, r.arms[s], goal, hint, nullptr); }
static void TestUses() {
    std::set<uint32_t> seen; for (const auto& u : cb::kUses) { assert(seen.insert(u.leaf).second && u.mode != cb::Mode::None && (u.length > 0) == (u.mode != cb::Mode::Floor)); assert(cb::Fits(u, u.length) && cb::Fits(u, u.length + 0.3f) == (u.mode == cb::Mode::Floor)); }
    assert(cb::UseOf(0xBB66ADCCu)->mode == cb::Mode::Climb && !cb::UseOf(0) && !cb::UseOf(0x99446DBBu));     // the cupboard's own stays its own
}
static void TestStand() {
    Body b; assert(cb::Usable(b.rig)); auto now = b.Pose(); const auto& r = b.rig;
    // Today's picture: the right hand at a card slot, the left arm out to the side and behind.
    float goal[3] = {0.05f, 1.37f, 0.40f}, side[3] = {-0.55f, 1.02f, -0.2f}, down[3] = {0.3f, 1.0f, 0};
    cp_solve(r, now, 1, goal, down); cp_solve(r, now, 0, side, down);
    assert(Near(cb::Works(r, now.data(), 1), 1) && cb::Works(r, now.data(), 0) == 0);
    const auto upright = b.Pose(); std::vector<bones::Trs> out(b.n);
    for (const float w : {0.f, 0.3f, 1.f}) {
        cb::Stand(r, now.data(), upright.data(), upright.data(), w, out.data()); const auto &h = out[r.arms[1].hand], &was = now[r.arms[1].hand];
        for (unsigned j = 0; j < 3; ++j) assert(Near(h.t[j], was.t[j], 0.006f));      // the hand that works does not leave its place, at any weight
        for (unsigned j = 0; j < 3; ++j) assert(Near(out[r.low.foot[0]].t[1], upright[r.low.foot[0]].t[1], 0.01f));
        for (const auto& t : out) assert(bones::Valid(t));
        if (w == 0) for (unsigned i = 0; i < b.n; ++i) assert(cb::Apart(out[i], now[i]) < 0.004f); }
    assert(out[r.arms[0].hand].t[0] > -0.30f && out[r.arms[0].hand].t[2] > -0.35f);   // the other arm hangs
    assert(out[r.low.head].t[2] < goal[2] - 0.2f);                                    // and the hand is not in its face
}
// At a story terminal the first-person clip only lowers the eye: the body stands on its feet and bends, both hands on the keys below and before the eye.
static void TestType() {
    Body b; const auto stand = b.Pose(); auto low = stand; const auto& r = b.rig; std::vector<bones::Trs> out(r.count), last(r.count); const float ankle = stand[r.low.foot[0]].t[1];
    for (unsigned s = 0; s < 2; ++s) { const float at[3] = {(s ? 1.f : -1.f) * cb::kLowHand[0], cb::kLowHand[1], cb::kLowHand[2]}, elbow[3] = {(s ? 0.4f : -0.4f), 0.9f, 0}; copy_pose::Solve(low.data(), r.count, r.parents, r.arms[s], at, elbow, low[r.arms[s].hand].q); }
    auto lean = stand; float bow[4]; copy_pose::AxisQuat(0, 0.22f, bow); copy_pose::Turn(lean.data(), r.count, r.parents, r.low.spine, bow); copy_pose::Turn(low.data(), r.count, r.parents, r.low.spine, bow); for (auto* p : {&lean, &low}) cb::Move(r, p->data(), 0, -0.06f, 0);      // as the two clips stand
    for (auto* p : {&lean, &low}) for (unsigned s = 0; s < 2; ++s) { const auto& f = stand[r.low.foot[s]]; const float knee[3] = {f.t[0], 0.5f, 1}; copy_pose::Solve(p->data(), r.count, r.parents, {r.limbs.thigh[s], r.limbs.thigh[s], r.limbs.calf[s], r.low.foot[s], -1}, f.t, knee, f.q); }
    const auto view = [&](float y, float z) { auto m = stand; for (auto& t : m) { t.t[1] += y; t.t[2] += z; } return m; };       // the first-person clip: all of it goes with the camera
    // The whole use at 60 frames: in 0.55 s, 3 s of it, out; the root sinks 8 cm and goes 13 cm ahead meanwhile, the camera to the screen.
    cb::Ramp ramp; cb::Riser rise; float when = 0, lowest = 9, mostHand = 0, mostHead = 0, held[2][3]{};
    for (int i = 0; i < 420; ++i) { const float dt = 1.f / 60, t = i * dt, w = ramp.Step(t < 3.6f, dt, 0.75f, 0.65f), in = cb::Smooth(t, 0, 0.9f) * (1 - cb::Smooth(t, 3.8f, 5.1f)); rise.Step(t < 4.0f, false, dt); cb::Desk d; d.t[1] = 0.08f * in; d.t[2] = -0.13f * in; d.yaw = 0.03f * (1 - in);
        const auto now = view(-0.37f * in, 0.75f * in); cb::Type(r, now.data(), lean.data(), low.data(), d, t, w, out.data(), rise.weight); for (const auto& o : out) assert(bones::Valid(o));
        const auto place = [&](const bones::Trs& o, float at[3]) { for (unsigned j = 0; j < 3; ++j) at[j] = o.t[j] - d.t[j]; };       // in the terminal's space
        float head[3], hip[3]; place(out[r.low.head], head); place(out[r.low.hips], hip); if (w >= 1 || rise.weight >= 1) lowest = std::fmin(lowest, hip[1]); if (w >= 1) { if (held[1][1] == 0) std::printf("terminal: head %.2f m before the screen\n", cb::kDeskScreen[2] - head[2]); assert(cb::kDeskScreen[2] - head[2] > 0.42f);
            for (unsigned s = 0; s < 2; ++s) { float h[3], f[3]; place(out[r.arms[s].hand], h); place(out[r.low.foot[s]], f); if (held[s][1] == 0) std::printf("terminal: %s wrist %.2f %.2f %.2f, head %.2f %.2f, shoulder %.2f %.2f\n", s ? "right" : "left", h[0], h[1], h[2], head[1], head[2], out[r.arms[s].arm].t[1] - d.t[1], out[r.arms[s].arm].t[2] - d.t[2]); assert(h[2] < cb::kDeskCaseM - 0.20f && h[1] > 0.76f && h[1] < 0.90f && (s ? h[0] > 0 : h[0] < 0)); assert(std::fabs(f[1] - ankle) < 0.01f);
                if (held[s][1] > 0) for (unsigned j = 0; j < 3; ++j) assert(std::fabs(f[j] - held[s][j]) < 0.004f); std::memcpy(held[s], f, 12); } }
        if (i) { for (unsigned s = 0; s < 2; ++s) mostHand = std::fmax(mostHand, cb::Apart(out[r.arms[s].hand], last[r.arms[s].hand]) / dt); const float v = cb::Apart(out[r.low.head], last[r.low.head]) / dt; if (v > mostHead) { mostHead = v; when = t; } }
        last = out; }
    std::printf("terminal: hand at most %.2f m/s, head %.2f m/s (at %.2f s)\n", mostHand, mostHead, when); std::printf("terminal: hips never under %.2f m (standing %.2f)\n", lowest, stand[r.low.hips].t[1]); assert(mostHand < 2.3f && mostHead < 1.5f && lowest > stand[r.low.hips].t[1] - 0.075f && rise.weight == 0);
    const auto now = view(-0.2f, 0.3f); cb::Type(r, now.data(), stand.data(), low.data(), {}, 0, 0, out.data()); for (unsigned i = 0; i < r.count; ++i) assert(cb::Apart(out[i], now[i]) < 1e-3f);
}
static void TestClimb() {
    for (const auto* w : {&cb::kWayIn, &cb::kWayOut}) { float last = -1; for (float t = 0; t < 3.2f; t += 0.05f) { const float at = cb::BodyTime(*w, t); assert(at >= last && at <= w->map[3].body + 1e-4f); last = at; } assert(Near(cb::BodyTime(*w, 0), 0)); }
    Body b; const auto now = b.Pose(); auto body = b.Pose(); std::vector<bones::Trs> out(b.n); havok_clip::Root view, root; view.t[2] = 1.f; root.t[2] = 0.6f;
    cb::Through(b.rig, now.data(), body.data(), cb::kWayIn, view, root, 0, 1, out.data()); assert(Near(out[b.rig.low.hips].t[2], -0.4f));       // where its own way has it, seen from the root
    body = b.Pose(); view = root = {}; root.t[1] = -0.2f; cb::Through(b.rig, now.data(), body.data(), cb::kWayOut, view, root, 0.4f, 1, out.data());
    assert(out[b.rig.low.foot[0]].t[1] > 0.05f && out[b.rig.low.foot[1]].t[1] > 0.05f);                                                         // not through the vent's floor
}
static void TestStepped() {
    cb::Stepped s; s.Follow(1, -0.05f, 1, 0.1f, 0.016f); assert(Near(s.m, -0.05f)); for (int i = 0; i < 60; ++i) s.Follow(1, -0.2f, 1, 0.8f, 0.016f); assert(Near(s.m, -0.2f, 0.001f));      // on the way in: to its place
    for (int i = 0; i < 60; ++i) s.Follow(1, 0, 0.1f, 1, 0.016f); assert(Near(s.m, -0.2f, 0.001f)); s.Follow(1, -0.14f, 1, 1, 0.016f); assert(Near(s.m, -0.2f, 0.001f));      // the hand goes back: she stays
    s.Follow(1, 0.1f, 1, 1, 0.016f); assert(s.m > -0.2f && s.m < -0.19f); s.Follow(2, 0.1f, 1, 0, 0.016f); assert(Near(s.m, 0.1f)); }
static void TestFollower() {      // the same station, the body drawn behind the root
    cb::Follower f; const float dt = 1.f / 60; float last = 0, most = 0, jerk = 0, speed = 0, there = 0, behind = 0;
    for (int i = 0; i < 540; ++i) { const float t = i * dt, z = 0.43f * cb::Smooth(t, 0.1f, 0.45f) - 0.26f * cb::Smooth(t, 5.4f, 5.8f), root[3] = {0, 0, z}; f.Step(t > 0.1f && t < 6.7f, root, dt); const float at = z + f.off[1];
        if (i) { const float v = (at - last) / dt; most = std::fmax(most, std::fabs(v)); jerk = std::fmax(jerk, std::fabs(v - speed)); speed = v; } last = at; behind = std::fmax(behind, std::fabs(f.off[1])); if (!there && t > 0.2f && std::fabs(at - 0.43f) < 0.02f) there = t - 0.1f; if (t > 8) assert(!f.any); }
    std::printf("device: the drawn body arrives after %.2f s, at most %.2f m/s, %.2f m behind\n", there, most, behind); assert(there > 0.5f && there < 0.8f && most < 1.f && jerk < 0.2f && behind < 0.35f);
    cb::Follower g; float p[3] = {0, 0, 0}; g.Step(true, p, dt); p[2] = 0.3f; g.Step(true, p, dt); for (int i = 0; i < 40; ++i) { p[2] += 1.5f * dt; g.Step(false, p, dt); } assert(!g.any);      // its owner walks off: it is with them within half a second
}
static void TestPlant() {      // a save station as measured: the root goes 43 cm to it in 0.35 s, stands 5 s, goes 26 cm back during the use
    cb::Plant p; cb::Stepper f; const float dt = 1.f / 60; float mostBody = 0, mostFoot = 0, last[2] = {0, 0}, was[2][3]{}, slid = 0, both = 0; unsigned steps = 0; bool up[2]{};
    for (int i = 0; i < 540; ++i) { const float t = i * dt, z = 0.43f * cb::Smooth(t, 0.1f, 0.45f) - 0.26f * cb::Smooth(t, 5.4f, 5.8f); const bool runs = t > 0.1f && t < 6.2f; const float root[3] = {0, 0, z}; p.Step(runs, runs || t < 6.7f, root, dt);
        const float at = p.any ? p.at[1] : z, now[2][3] = {{-0.1f, 0.06f, z}, {0.1f, 0.06f, z}}, full[2][3] = {{-0.12f, 0.06f, at + 0.1f}, {0.09f, 0.06f, at - 0.05f}}; f.Step(runs, now, full, false, dt);
        if (p.any && i) mostBody = std::fmax(mostBody, std::fabs(at - last[0]) / dt); last[0] = at; if (t > 1.5f && t < 6.1f) assert(std::fabs(at - 0.43f) < 0.02f);      // it does not go back with the hand
        if (f.on) { both += f.foot[0].t >= 0 && f.foot[1].t >= 0 && std::fmin(f.foot[0].t, f.foot[1].t) > 0.3f ? 1 : 0; for (unsigned s = 0; s < 2; ++s) { const auto& o = f.foot[s]; const float v = std::hypot(o.at[0] - was[s][0], o.at[2] - was[s][2]); if (o.t < 0 && !up[s] && was[s][1] > 0) slid += v; else if (was[s][1] > 0) mostFoot = std::fmax(mostFoot, v / dt); if (o.t >= 0 && !up[s]) ++steps; up[s] = o.t >= 0; std::memcpy(was[s], o.at, 12); } }
        else std::memset(was, 0, sizeof was);
        if (t > 8.f) assert(!f.on && !p.any); }
    std::printf("device: body at most %.2f m/s, foot %.2f m/s, %u steps, slid %.3f m\n", mostBody, mostFoot, steps, slid); assert(mostBody < 1.15f && mostFoot < 4 && steps >= 4 && steps <= 9 && slid < 0.01f && both == 0);
    cb::Stepper g; const float a[2][3] = {{0, 0.06f, 0}, {0.2f, 0.06f, 0}}, b[2][3] = {{0, 0.06f, 3}, {0.2f, 0.06f, 3}}; g.Step(true, a, a, false, dt); for (int i = 0; i < 20; ++i) g.Step(true, a, a, false, dt); for (int i = 0; i < 20; ++i) g.Step(false, b, a, true, dt); assert(!g.on);      // it walks away: free at once
}
static void TestDrop() {
    const auto fall = [](cb::Dropper& d, float depth, float speed, float* least, bool allowed = true) { float p[3] = {0, 0, 0}, y = 0, v = 0; const float dt = 1.f / 60; float last = 0, jerk = 0; *least = 9;
        for (int i = 0; i < 120; ++i) { if (i > 20) { v += (speed > 0 ? 0 : 9.8f) * dt; y -= (speed > 0 ? speed : v) * dt; if (y < -depth) y = -depth; } p[1] = y; p[2] += 0.01f; d.Step(allowed, p, dt, [&] { return -depth; }); jerk = std::fmax(jerk, std::fabs(d.weight - last)); last = d.weight; if (d.weight > 0.99f) *least = std::fmin(*least, d.time); } return jerk; };
    float least; { cb::Dropper d; const float jerk = fall(d, 1.37f, 0, &least); assert(d.uses == 1 && least < 0.4f && jerk < 0.2f && d.weight == 0 && d.time < 0); }      // hangs, lands, crouches, is over
    { cb::Dropper d; fall(d, 0.4f, 0, &least); assert(d.uses == 0); } { cb::Dropper d; fall(d, 1.6f, 0.7f, &least); assert(d.uses == 0); } { cb::Dropper d; fall(d, 1.37f, 0, &least, false); assert(d.uses == 0); }      // a step, a lift, a device in use
    Body b; const auto now = b.Pose(); auto body = b.Pose(); cb::Move(b.rig, body.data(), 0.3f, -0.5f, 0.6f); std::vector<bones::Trs> out(b.n); cb::DropOn(b.rig, now.data(), body.data(), 1, out.data()); assert(Near(out[b.rig.low.foot[0]].t[1], copy_pose::kAnkleM, 0.02f) && Near(out[b.rig.low.hips].t[2], now[b.rig.low.hips].t[2], 0.01f));
}
static void TestFloor() {
    Body b; auto sunk = b.Pose(); cb::Move(b.rig, sunk.data(), 0, -0.45f, 0); const auto hips = sunk[b.rig.low.hips]; cb::Feet(b.rig, sunk.data(), -0.03f, 1);
    for (unsigned s = 0; s < 2; ++s) { assert(Near(sunk[b.rig.low.foot[s]].t[1], 0.05f, 0.01f)); assert(sunk[b.rig.limbs.calf[s]].t[2] > 0.2f); }      // on the floor, the knees forward
    assert(cb::Apart(sunk[b.rig.low.hips], hips) == 0); auto up = b.Pose(); const auto was = up; cb::Feet(b.rig, up.data(), -0.03f, 1); for (unsigned i = 0; i < b.n; ++i) assert(cb::Apart(up[i], was[i]) == 0);
}
// The start of the climb into a wall vent: whatever the floor is, only the legs move. Every other bone stays as it is, to the bit.
static void TestFeetOnly() {
    Body b; const auto leg = [&](unsigned i) { for (int p = int(i), n = 0; p >= 0 && n < 256; p = b.rig.parents[p], ++n) if (p == b.rig.limbs.thigh[0] || p == b.rig.limbs.thigh[1]) return true; return false; };
    unsigned others = 0; for (unsigned i = 0; i < b.n; ++i) others += !leg(i); assert(others > 10 && others < b.n);
    for (const float floor : {-0.10f, 0.f, 0.05f, 0.11f, 0.16f, 0.29f}) for (const float w : {0.3f, 1.f}) { auto pose = b.Pose(); const auto was = pose; cb::Feet(b.rig, pose.data(), floor, w);
        for (unsigned i = 0; i < b.n; ++i) if (!leg(i)) assert(!std::memcmp(&pose[i], &was[i], sizeof pose[i]));
        if (floor > 0.04f && w == 1) for (unsigned s = 0; s < 2; ++s) assert(pose[b.rig.low.foot[s]].t[1] > was[b.rig.low.foot[s]].t[1] + 0.02f); }
}
static void TestCrawl() {
    cb::Crawler c; float p[3] = {0, 0, 0}; const auto walk = [&](float speed, bool in, unsigned frames) { for (unsigned i = 0; i < frames; ++i) { p[2] += speed * 0.016f; c.Step(in, p, 0, 0.016f); } };
    walk(0, true, 60); assert(c.weight < 0.02f); walk(1.f, true, 120); assert(c.weight > 0.95f); const float at = c.phase; walk(cb::kCrawlM / 1.6f / 1.f, true, 100); assert(std::fabs(c.phase - at) < 0.03f || std::fabs(std::fabs(c.phase - at) - 1) < 0.03f);
    walk(-1.f, true, 10); assert(c.phase >= 0 && c.phase < 1); const float held = c.phase; p[2] += 5; c.Step(true, p, 0, 0.016f); assert(Near(c.phase, held));      // placed elsewhere: no step
    walk(0, true, 120); assert(c.weight < 0.05f); walk(1.f, false, 120); assert(c.weight == 0);
}
static void TestUse() {
    const auto *tool = cb::UseOf(0xB4675989u), *loop = cb::UseOf(0xD1714F82u), *vent = cb::UseOf(0xBB66ADCCu), *leave = cb::UseOf(0xD450D3A0u); cb::Uses u; uint32_t t = 9000; float time = 0, last = 0, most = 0;
    const auto run = [&](const cb::Use* use, unsigned frames, bool cut) { for (unsigned i = 0; i < frames; ++i) { t += 16; time += 0.016f; if (use) u.Tell(use, time, t, 200); u.Step(cut, 0.016f, t, 200);
        const float w = u.slot[u.now].weight; if (use || last > 0) most = std::fmax(most, std::fabs(w - last)); last = w; } };
    run(tool, 40, false); assert(last > 0.99f && most < 0.09f); run(loop, 5, false); assert(last > 0.99f && u.slot[u.now].use == loop);      // the same kind of use: no second start
    time = 0; last = 0; most = 0; run(vent, 3, false); assert(last < 0.2f && u.slot[u.now ^ 1].use == loop && u.slot[u.now ^ 1].weight > 0.8f);     // another kind comes in over it
    run(vent, 60, false); assert(last > 0.99f && !u.slot[u.now ^ 1].use); assert(u.Runs(t, 200)); run(nullptr, 20, false); assert(!u.Runs(t, 200) && last > 0.5f);   // the vent's fades slowly
    run(nullptr, 80, false); assert(last == 0 && u.Most() == 0 && most < 0.09f);
    time = 0; run(cb::UseOf(0xC23091D5u), 60, false); assert(last > 0.99f); time = 0; run(leave, 28, false); const float before = last; run(leave, 60, false); assert(before > 0.9f && last < 0.05f);                        // getting up ends before the clip does
    time = 0; run(tool, 40, false); run(tool, 9, true); assert(last == 0);                                                                          // grabbed: gone at once
}
// Out of a wall vent: no animation of its owner's, only its way. The clip runs once, from the edge, at any frame rate; never for a way backwards or a step.
static void TestLeave() {
    for (const float rate : {15.f, 30.f, 60.f, 144.f}) for (const int kind : {0, 1, 2}) { cb::Leaver l; const float dt = 1 / rate, floor = 6.77f; float y = floor, x = 0, v = 0, most = 0, high = -9, low = 9, until = 0, last = 0;
        for (float t = 0; t < 4; t += dt) { const bool goes = t > 1; if (goes) x += (kind == 1 ? -1.2f : 1.2f) * dt; const bool out = std::fabs(x) > 0.6f; const float drop = kind == 2 ? 0.08f : 0.51f; if (out) { v += 9.8f * dt; y = std::fmax(floor - drop, y - v * dt); }
            const float root[3] = {0, y, x}; l.Step(!out, true, root, 0, dt); if (l.weight > 0) { until = t; high = std::fmax(high, l.lift); low = std::fmin(low, l.lift); assert(std::fabs(l.weight - last) < dt / 0.12f * 1.6f + 1e-3f); } last = l.weight; most = std::fmax(most, l.weight); }
        if (kind) { assert(l.uses == 0 && most == 0); continue; }
        assert(l.uses == 1 && most == 1 && l.weight == 0); assert(until < 3.1f); assert(high < 0.12f && low > -0.55f); }        // over 1.4 s after the edge
    for (const float late : {0.f, 0.2f, 0.45f}) for (const bool low : {false, true}) { cb::Leaver m; const float dt = 1 / 60.f, tube = 22.15f; float y = tube, x = 0, v = 0, was = 0; bool any = false;       // the hub's vent: 39 cm down; its owner counts as in it for `late` seconds more
        for (float t = 0; t < 4; t += dt) { if (t > 1) x += 1.3f * dt; if (x > 0.6f) { v += 9.8f * dt; y = std::fmax(tube - 0.39f, y - v * dt); } const float root[3] = {x, y, 0}; m.Step(x < 0.6f + 1.3f * late, true, root, 1.5708f, dt, low);
            const float drawn = y + m.lift * m.weight; if (any && m.weight > 0) assert(std::fabs(drawn - was) < 0.055f); was = drawn; any = true; }
        assert(m.uses == 1 && m.weight == 0); }
    cb::Leaver l; const float far_[3] = {0, 6.77f, 0}, there[3] = {9, 6.2f, 0}; for (int i = 0; i < 30; ++i) l.Step(true, true, far_, 0, 1 / 60.f); l.Step(false, true, there, 0, 1 / 60.f); assert(l.uses == 0 && l.weight == 0);      // put somewhere else
}
static void TestSearch() {
    assert(cb::SearchOf(-0.9f, false) == cb::Kneel && cb::SearchOf(0, true) == cb::Kneel && cb::SearchOf(-0.7f, false) == cb::Table && cb::SearchOf(-0.5f, false) == cb::Counter && cb::SearchOf(0.1f, false) == cb::Wall);
    cb::Search s; float p[3] = {1, 0, 1}; uint32_t t = 5000; s.Begin(cb::Table, p, t); for (int i = 0; i < 60; ++i) s.Step(true, p, 0.016f, t += 16); assert(s.weight > 0.9f);
    s.End(t, true); s.Step(true, p, 0.016f, t += 16); assert(s.on); for (int i = 0; i < 160; ++i) s.Step(true, p, 0.016f, t += 16); assert(!s.on && s.weight == 0);
    s.Begin(cb::Kneel, p, t); s.Step(true, p, 0.016f, t += 16); p[0] += 0.4f; s.Step(true, p, 0.016f, t += 16); assert(!s.on);                                       // it walked away
}
static void TestDamaged() {
    std::vector<uint8_t> junk; havok_clip::Clip c; havok_clip::Skeleton s; assert(!c.Read(junk) && !s.Read(junk));
    uint32_t seed = 7; for (unsigned n = 1; n < 6000; n = n * 3 / 2 + 1) { junk.resize(n); for (auto& b : junk) b = uint8_t((seed = seed * 1103515245u + 12345u) >> 16); assert(!c.Read(junk) && !s.Read(junk)); }
}
static void TestMissing() {
    auto lib = std::make_unique<cb::Library>(); for (const auto& u : cb::kUses) assert(cb::Has(*lib, u) == (u.mode == cb::Mode::Floor || u.mode == cb::Mode::Press));        // nothing read: every device as before
}
static void TestParts() {
    namespace bp = aimp::body_parts; assert(bp::Of("terminals") == bp::Terminals && bp::Of("Terminals, vents") == (bp::Terminals | bp::Vents) && bp::Of("1") == bp::All && bp::Of("all") == bp::All);
    assert(bp::Of("vents") == bp::Vents && bp::Of("ventout, crawl; hatches") == (bp::VentOut | bp::Crawl | bp::Hatches)); assert(bp::Of("0") == bp::None && bp::Of("") == bp::None && bp::Of("off") == bp::None && bp::Of("terminal") == bp::None && bp::Of("panels cupboards ladders levers") == (bp::Panels | bp::Cupboards | bp::Ladders | bp::Levers));
}
int main() { TestMissing(); TestUses(); TestStand(); TestType(); TestClimb(); TestFloor(); TestFeetOnly(); TestCrawl(); TestUse(); TestLeave(); TestDrop(); TestParts(); TestStepped(); TestFollower(); TestPlant(); TestSearch(); TestDamaged(); std::puts("copy_body: ok"); return 0; }