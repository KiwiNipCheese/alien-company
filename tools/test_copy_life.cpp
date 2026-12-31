// Life in the partner's ordinary body (src/game/copy_life.h): each part by itself, at 15, 30, 60 and 144 frames a second.
#include "game/copy_life.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp;
namespace cl = copy_life; namespace cb = copy_body; namespace cp = copy_pose;
using bones::Trs;
static bool Near(float a, float b, float by) { return std::fabs(a - b) <= by; }
constexpr float kRates[] = {15, 30, 60, 144};

struct Body {
    int16_t parents[24]; Trs rest[24]; uint32_t hashes[24]{}; cb::Rig rig; unsigned n = 0;
    int Add(int p, float x, float y, float z) { parents[n] = int16_t(p); rest[n].t[0] = x; rest[n].t[1] = y; rest[n].t[2] = z; hashes[n] = n + 1; return int(n++); }
    Body() {
        const int root = Add(-1, 0, 0, 0), hips = Add(root, 0, 0.92f, 0); int thigh[2], calf[2], foot[2], toe[2];
        for (int s = 0; s < 2; ++s) { thigh[s] = Add(hips, s ? 0.09f : -0.09f, 0, 0); calf[s] = Add(thigh[s], 0, -0.44f, 0.05f); foot[s] = Add(calf[s], 0, -0.42f, -0.05f); toe[s] = Add(foot[s], 0, -0.05f, 0.14f); }
        const int spine = Add(hips, 0, 0.12f, 0), neck = Add(spine, 0, 0.41f, 0), head = Add(neck, 0, 0.12f, 0.02f);
        for (int s = 0; s < 2; ++s) { const float x = s ? 1.f : -1.f; auto& a = rig.arms[s]; a.shoulder = Add(spine, x * 0.05f, 0.36f, 0); a.arm = Add(a.shoulder, x * 0.12f, 0, 0); a.fore = Add(a.arm, x * 0.02f, -0.22f, 0.15f); a.hand = Add(a.fore, 0, 0.1f, 0.2f); }
        rig.count = n; rig.parents = parents; rig.reference = rest; rig.limbs = {{thigh[0], thigh[1]}, {calf[0], calf[1]}, {rig.arms[0].arm, rig.arms[1].arm}}; rig.low = {hips, spine, neck, head, {foot[0], foot[1]}, {toe[0], toe[1]}};
    }
    std::vector<Trs> Pose() const { std::vector<Trs> m(rest, rest + n); for (unsigned i = 0; i < n; ++i) if (parents[i] >= 0) m[i] = bones::Compose(m[parents[i]], rest[i]); return m; }
};
static const float kStand[6] = {-0.09f, 0.05f, 0, 0.09f, 0.05f, 0};

// A half turn in 0.9 s, then a rest: today's feet turn 180 degrees on the floor.
static void TestTurn() {
    for (const float rate : kRates) {
        cl::Feet f; cl::Shift s[2]; const float dt = 1 / rate; float yaw = 0, slid = 0, last[2]{}, lifted = 0; f.Step(dt, 0, 0, 0, kStand, cl::Turn, true, s);
        for (float t = 0; t < 0.4f; t += dt) f.Step(dt, 0, 0, 0, kStand, cl::Turn, true, s);
        const auto steps = f.foot[0].steps + f.foot[1].steps, plants = f.foot[0].plants + f.foot[1].plants;
        for (float t = 0; t < 3; t += dt) { const bool swing[2] = {f.foot[0].swing >= 0, f.foot[1].swing >= 0}; yaw = cl::kPi * cp::Clamp(t / 0.9f, 0, 1); f.Step(dt, 0, 0, yaw, kStand, cl::Turn, true, s);
            for (unsigned i = 0; i < 2; ++i) { const float now = yaw + s[i].yaw; if (!swing[i] && f.foot[i].swing < 0) slid += std::fabs(now - last[i]); last[i] = now; lifted = std::fmax(lifted, s[i].lift); assert(std::fabs(s[i].yaw) <= cl::kMostYaw + 1e-4f && std::hypot(s[i].x, s[i].z) <= cl::kStandM + 1e-3f); } }
        const auto taken = f.foot[0].steps + f.foot[1].steps - steps; assert(taken >= 3 && taken <= 10); assert(f.foot[0].plants + f.foot[1].plants == plants);      // no footfall of a walk
        assert(slid / (2 * cl::kPi) < (rate < 20 ? 0.35f : 0.12f)); assert(lifted > 0.02f && lifted <= cl::kLiftM + 1e-4f);
        for (const auto& x : s) assert(std::fabs(x.yaw) <= cl::kStepYaw + 0.01f && x.lift == 0);
        for (float t = 0; t < 3; t += dt) { const cl::Shift was[2] = {s[0], s[1]}; f.Step(dt, 0, 0, yaw, kStand, cl::Turn, true, s); assert(Near(s[0].x, was[0].x, 1e-5f) && Near(s[1].yaw, was[1].yaw, 1e-5f)); }            // and it stands still afterwards
    }
}
// A run of 4 m/s whose clip takes the standing foot back at 3.2 m/s only: it slides 0.8 m/s. Feet: half the time on the ground, half in the air.
static void Stride(float t, float feet[6]) {
    for (unsigned i = 0; i < 2; ++i) { const float phase = std::fmod(t / 0.5f + 0.5f * float(i), 1.f); const bool down = phase < 0.5f; const float u = down ? phase * 2 : phase * 2 - 1;
        feet[3 * i] = i ? 0.09f : -0.09f; feet[3 * i + 1] = 0.05f + (down ? 0 : 0.25f * std::sin(cl::kPi * u)); feet[3 * i + 2] = 0.4f - 0.8f * (down ? u : 1 - cl::Ease(u)); } }
static void TestHold() {
    for (const float rate : kRates) {
        cl::Feet f; cl::Shift s[2]; const float dt = 1 / rate, v = 4; float feet[6], before = 0, after = 0, last[2][2]{}, largest = 0; bool held[2]{}; unsigned falls = 0; const float seconds = 6;
        for (float t = 0; t < seconds; t += dt) { Stride(t, feet); const auto plants = f.foot[0].plants + f.foot[1].plants; f.Step(dt, 0, v * t, 0, feet, cl::Hold, true, s); if (t > 2) falls += f.foot[0].plants + f.foot[1].plants - plants;
            for (unsigned i = 0; i < 2; ++i) { const float clip = v * t + feet[3 * i + 2], drawn = clip + s[i].z; const bool on = feet[3 * i + 1] < 0.051f && f.foot[i].on; if (t > 2 && on && held[i]) { before += std::fabs(clip - last[i][0]); after += std::fabs(drawn - last[i][1]); } held[i] = on; last[i][0] = clip; last[i][1] = drawn; largest = std::fmax(largest, std::hypot(s[i].x, s[i].z)); } }
        assert(before > 0.5f && after < before * 0.35f && largest <= cl::kHoldM + 0.03f); assert(falls >= 14 && falls <= 17);       // 16 steps in 4 s, each told once
    }
}
static void TestTrunk() {
    for (const float rate : kRates) {
        cl::Trunk b; const float dt = 1 / rate; float feet[6], z = 0, most = 0, ahead = 0, back = 0, sum = 0; unsigned frames = 0;
        for (float t = 0; t < 7; t += dt) { const float v = t < 1 ? 0 : t < 4 ? 4.f * cp::Clamp((t - 1) / 0.35f, 0, 1) : 4.f * cp::Clamp(1 - (t - 4) / 0.3f, 0, 1); z += v * dt; if (v > 0.1f) Stride(t, feet); else std::memcpy(feet, kStand, sizeof(feet));
            const auto l = b.Step(dt, 0, z, 0, feet, false, cl::Everything, true); ahead = std::fmax(ahead, l.ahead); back = std::fmin(back, l.ahead); if (t > 2.5f && t < 4) { most = std::fmax(most, std::fabs(l.rise)); sum += l.rise; ++frames; assert(std::fabs(l.ahead) < 0.012f); } assert(std::fabs(l.side) < 1e-4f); }
        assert(ahead > 0.04f && ahead < 0.0874f && back < -0.04f && back > -0.0874f); assert(most > 0.009f && most < 0.0165f && std::fabs(sum / float(frames)) < 0.004f);
        const auto end = b.now; assert(std::fabs(end.rise) < 0.001f && std::fabs(end.ahead) < 0.002f && end.sway > 0.95f);                                     // stood for 2.7 s: only the sway is left
        for (int i = 0; i < 3; ++i) assert(b.Step(dt, 0, z + 0.001f, 0, kStand, true, cl::Everything & ~cl::Crouched, true).sway < 1.f);
    }
    cl::Trunk off; for (int i = 0; i < 100; ++i) assert(!off.Step(0.016f, 0, 0.05f * float(i), 0, kStand, false, 0, true).Any());
}
static void TestApply() {
    Body b; const auto clean = b.Pose(); auto pose = clean; const bool holds[2] = {true, true}, free_[2] = {false, false}; cl::Shift none[2], some[2] = {{0.06f, 0.05f, 0.03f, 0.5f}, {-0.05f, 0.08f, 0, -0.3f}};
    cl::Apply(b.rig, b.hashes, nullptr, nullptr, 0, {}, none, 0, free_, pose.data()); assert(!std::memcmp(pose.data(), clean.data(), b.n * sizeof(Trs)));            // nothing on: the pose to the bit
    const cl::Lean lean{0.015f, 0.08f, 0.04f, 0}; const float yaw = 1.1f; cl::Apply(b.rig, b.hashes, nullptr, nullptr, 0, lean, some, yaw, holds, pose.data());
    for (unsigned s = 0; s < 2; ++s) { const auto &h = pose[b.rig.arms[s].hand], &was = clean[b.rig.arms[s].hand]; assert(!std::memcmp(&h, &was, sizeof(Trs)));       // what a hand holds does not move at all
        const auto &f = pose[b.rig.low.foot[s]].t, &g = clean[b.rig.low.foot[s]].t; const float dx = f[0] - g[0], dz = f[2] - g[2], x = dx * std::cos(yaw) + dz * std::sin(yaw), z = -dx * std::sin(yaw) + dz * std::cos(yaw);
        assert(Near(x, some[s].x, 0.004f) && Near(z, some[s].z, 0.004f) && Near(f[1] - g[1], some[s].lift, 0.004f)); }
    for (const auto& t : pose) assert(bones::Valid(t));
    const float head = pose[b.rig.low.head].t[2] - clean[b.rig.low.head].t[2]; assert(head > 0.02f && head < 0.08f);
    pose = clean; cl::Apply(b.rig, b.hashes, nullptr, nullptr, 0, {0.015f, 0, 0, 0}, none, 0, free_, pose.data());
    for (unsigned s = 0; s < 2; ++s) assert(cb::Apart(pose[b.rig.low.foot[s]], clean[b.rig.low.foot[s]]) < 0.002f); assert(pose[b.rig.low.head].t[1] > clean[b.rig.low.head].t[1]);
}
static void TestLetGo() {
    cl::Feet f; cl::Shift s[2]; for (int i = 0; i < 60; ++i) f.Step(0.016f, 0, 0, 0.01f * float(i), kStand, cl::Turn, true, s); assert(std::fabs(s[0].yaw) > 0.05f || std::fabs(s[1].yaw) > 0.05f);
    float before = std::fabs(s[0].yaw); for (int i = 0; i < 20; ++i) { f.Step(0.016f, 0, 0, 0.6f, kStand, cl::Turn, false, s); assert(std::fabs(s[0].yaw) <= before + 1e-4f); before = std::fabs(s[0].yaw); } assert(s[0].yaw == 0 && s[1].yaw == 0);      // a grab: gone in 0.2 s
    for (int i = 0; i < 60; ++i) f.Step(0.016f, 0, 0, 0.6f + 0.01f * float(i), kStand, cl::Turn, true, s); f.Step(0.016f, 0.5f, 0, 1.2f, kStand, cl::Turn, true, s); assert(s[0].x == 0 && s[0].yaw == 0 && s[1].x == 0);                                // placed: at once
}
int main() { TestTurn(); TestHold(); TestTrunk(); TestApply(); TestLetGo(); std::puts("copy_life: ok"); return 0; }