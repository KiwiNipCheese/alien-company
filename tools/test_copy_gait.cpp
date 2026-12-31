// The partner's whole-body gait (src/game/copy_gait.h): which clips, the rhythm it takes from the engine's feet, the drawn body, at 15 to 144 frames a second.
#include "game/copy_gait.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp;
namespace cg = copy_gait; namespace cl = copy_life; namespace cb = copy_body; namespace cp = copy_pose;
using bones::Trs;
constexpr float kRates[] = {10, 15, 30, 60, 144};
static bool Near(float a, float b, float by) { return std::fabs(a - b) <= by; }

static void TestPick() {
    cg::Weights w, was; bool any = false;
    for (float speed = 0; speed < 6; speed += 0.05f) for (int d = -180; d <= 180; d += 3) { cg::Pick(speed, float(d) / 57.29578f, w); float sum = 0; for (const auto& g : w.of) for (const float x : g) { assert(x >= -1e-4f); sum += x; } assert(Near(sum, 1, 1e-3f)); }
    for (int d = -180; d <= 180; ++d) { cg::Pick(2.2f, float(d) / 57.29578f, w); if (any) for (unsigned g = 0; g < cb::GaitCount; ++g) for (unsigned m = 0; m < 2; ++m) assert(Near(w.of[g][m], was.of[g][m], 0.06f)); was = w; any = true; }       // round the compass without a jump
    cg::Pick(2.2f, 0, w); assert(w.of[cb::Fast][0] > 0.9f); cg::Pick(4.25f, 0, w); assert(w.of[cb::Sprint][0] > 0.3f && w.of[cb::Jog][0] > 0.4f); cg::Pick(4.25f, cg::kPi / 2, w); assert(w.of[cb::Sprint][0] == 0 && w.of[cb::JogSide][0] > 0.9f);
    cg::Pick(2.2f, -cg::kPi / 2, w); assert(w.of[cb::FastSide][1] > 0.9f); cg::Pick(2.2f, cg::kPi * 0.75f, w); assert(w.of[cb::FastBackSide][1] > 0.9f);      // recorded back and to the left: the right one is its mirror
}
// Feet as the engine moves them: the left one ahead at the full second of its round.
static void Feet(double t, float round, float out[6]) { const float s = 0.45f * std::cos(2 * cg::kPi * float(t / round)); const float f[6] = {-0.09f, 0.06f, s, 0.09f, 0.06f, -s}; std::memcpy(out, f, 24); }
static void TestRhythm() {
    bool bad = false;
    for (const float rate : kRates) for (const float round : {0.77f, 0.95f, 1.05f}) { const float speed = round < 0.8f ? 4.2f : 2.2f; cg::State s; const float dt = 1 / rate; float feet[6], worst = 0, last = 0; const double begin = 0.31;       // it begins anywhere in the round
        for (double t = 0; t < 8; t += dt) { Feet(t + begin, round, feet); s.Step(dt, 0, float(t) * speed, 0, feet, true, true); float d = s.rhythm.phase - float((t + begin) / round); d -= std::round(d); if (t > 2) worst = std::fmax(worst, std::fabs(d));
            if (t > 0.5) { float on = s.rhythm.phase - last; if (on < -0.5f) on += 1; assert(on >= 0 && on < 2.0f * dt / round); } last = s.rhythm.phase; }       // never backwards, never a jump
        assert(worst < (rate < 12 ? 0.18f : rate < 20 ? 0.11f : 0.08f));       // at 15 a frame is 0.09 of a round
        assert(s.weight == 1 && s.arms == 1 && Near(s.speed, speed, 0.05f) && Near(s.rhythm.rate, 1 / round, 0.06f)); }
    // The engine moves a partner's pose only every 65 ms or so at times, and the first step comes out of standing: the rhythm is still found within two rounds.
    for (const float rate : {20.f, 30.f, 60.f, 144.f}) for (const float round : {0.77f, 0.95f, 1.10f}) for (const double begin : {0.0, 0.21, 0.55, 0.8}) { const float speed = round < 0.8f ? 4.2f : 2.4f; cg::State s; const float dt = 1 / rate; float feet[6], worst = 0; double held = -9; const double still = 0.5;
        for (double t = 0; t < 6; t += dt) { if (t - held >= 0.065) { held = t; Feet(t < still ? begin * round : t - still + begin * round, round, feet); if (t < still) { feet[2] = 0.03f; feet[5] = -0.03f; } } const float z = t < still ? 0 : float(t - still) * speed;
            s.Step(dt, 0, z, 0, feet, true, true); float d = s.rhythm.phase - float((t - still) / round + begin); d -= std::round(d); if (t > still + 2.2) worst = std::fmax(worst, std::fabs(d)); }
        if (!(worst < 0.13f && Near(s.rhythm.rate * round, 1, 0.10f))) { std::fprintf(stderr, "rate %.0f round %.2f begin %.2f: worst %.3f, %.2f rounds a second for %.2f\n", rate, round, begin, worst, s.rhythm.rate, 1 / round); bad = true; } }
    assert(!bad);
    // Put somewhere else: neither a dash nor a turn of the way. Then it stands: the gait goes within 0.5 s. Something else has the body: within 0.25 s.
    cg::State s; float feet[6]; const float dt = 1 / 60.f; float z = 0; for (int i = 0; i < 120; ++i) { Feet(i * dt, 0.95f, feet); s.Step(dt, 0, z += 2.2f * dt, 0, feet, true, false); } assert(s.weight == 1 && s.arms == 0);
    s.Step(dt, 9, z, 0, feet, true, false); assert(Near(s.speed, 2.2f, 0.1f) && Near(s.dir, 0, 0.05f)); auto cut = s;
    for (int i = 0; i < 30; ++i) s.Step(dt, 9, z, 0, feet, true, false); assert(s.weight == 0); for (int i = 0; i < 15; ++i) cut.Step(dt, 9, z += 2.2f * dt, 0, feet, false, false); assert(cut.weight == 0);
}
// A body of 24 bones and one gait made by hand: legs that swing, a trunk that bends.
struct Body {
    int16_t parents[24]; Trs rest[24]; cb::Rig rig; unsigned n = 0;
    int Add(int p, float x, float y, float z) { parents[n] = int16_t(p); rest[n].t[0] = x; rest[n].t[1] = y; rest[n].t[2] = z; return int(n++); }
    Body() {
        const int root = Add(-1, 0, 0, 0), hips = Add(root, 0, 0.92f, 0); int thigh[2], calf[2], foot[2], toe[2];
        for (int s = 0; s < 2; ++s) { thigh[s] = Add(hips, s ? 0.09f : -0.09f, 0, 0); calf[s] = Add(thigh[s], 0, -0.44f, 0.05f); foot[s] = Add(calf[s], 0, -0.42f, -0.05f); toe[s] = Add(foot[s], 0, -0.05f, 0.14f); }
        const int spine = Add(hips, 0, 0.12f, 0), neck = Add(spine, 0, 0.41f, 0), head = Add(neck, 0, 0.12f, 0.02f);
        for (int s = 0; s < 2; ++s) { const float x = s ? 1.f : -1.f; auto& a = rig.arms[s]; a.shoulder = Add(spine, x * 0.05f, 0.36f, 0); a.arm = Add(a.shoulder, x * 0.12f, 0, 0); a.fore = Add(a.arm, x * 0.02f, -0.22f, 0.15f); a.hand = Add(a.fore, 0, 0.1f, 0.2f); }
        rig.count = n; rig.parents = parents; rig.reference = rest; rig.limbs = {{thigh[0], thigh[1]}, {calf[0], calf[1]}, {rig.arms[0].arm, rig.arms[1].arm}}; rig.low = {hips, spine, neck, head, {foot[0], foot[1]}, {toe[0], toe[1]}};
    }
};
static void TestDraw() {
    Body b; assert(cb::Usable(b.rig)); auto set = std::make_unique<cg::Set>(); std::vector<Trs> now(b.rest, b.rest + b.n), out(b.n); cg::ModelOf(b.n, b.parents, now.data()); for (unsigned i = 0; i < b.n; ++i) set->has[i] = true;
    auto& g = set->gaits[cb::Fast][0]; g.ok = true; g.stride = 2; g.dir = 0; g.lead = 0.2f;
    for (unsigned k = 0; k < cg::kKeys; ++k) { auto& p = g.keys[k]; const float at = 2 * cg::kPi * (float(k) / float(cg::kKeys) - g.lead); p.turn.assign(size_t(b.n) * 4, 0); for (unsigned i = 0; i < b.n; ++i) p.turn[i * 4 + 3] = 1; const float hips[3] = {0, 0.90f, 0}; std::memcpy(p.hips, hips, 12);
        cp::AxisQuat(0, 0.3f, &p.turn[size_t(b.rig.low.spine) * 4]); for (unsigned s = 0; s < 2; ++s) { const float side = s ? 1.f : -1.f, a[3] = {side * 0.09f, 0.06f, -side * 0.45f * std::cos(at)}; std::memcpy(p.ankle[s], a, 12); p.foot[s][0] = p.foot[s][1] = p.foot[s][2] = 0; p.foot[s][3] = 1; } }
    cg::State s; s.speed = s.pace = 1.9f; s.weight = 1; s.arms = 1; s.rhythm.rate = 1.055f; s.mix.of[cb::Fast][0] = 1; float scale = 0; const auto& foot = b.rig.low.foot; const auto head = b.rig.low.head, hand = b.rig.arms[1].hand;
    for (float phase = 0; phase < 1; phase += 0.05f) { s.rhythm.phase = phase; assert(cg::Draw(b.rig, *set, s, now.data(), out.data(), &scale)); for (unsigned i = 0; i < b.n; ++i) assert(bones::Valid(out[i])); assert(Near(out[foot[0]].t[2] + out[foot[1]].t[2], 0, 0.02f) && std::fabs(out[foot[0]].t[2]) < 0.45f && out[foot[0]].t[1] > 0.04f && out[foot[0]].t[1] < 0.12f); assert(Near(scale, 0.9f, 0.02f)); }
    s.rhythm.phase = cg::kLate * cl::Ease(0.45f); cg::Draw(b.rig, *set, s, now.data(), out.data()); assert(Near(out[foot[0]].t[2], 0.405f, 0.02f)); assert(out[head].t[2] > 0.1f && std::fabs(out[head].q[0]) < 0.05f);     // the left foot ahead, bent forward, looking level
    s.arms = 0; cg::Draw(b.rig, *set, s, now.data(), out.data()); const auto &h = out[hand], &spine = out[b.rig.low.spine], &spineWas = now[b.rig.low.spine];
    for (unsigned j = 0; j < 3; ++j) assert(Near(h.t[j] - spine.t[j], now[hand].t[j] - spineWas.t[j], 1e-3f)); assert(Near(h.q[3], now[hand].q[3], 1e-3f));      // something in the hands: they and the trunk as they were, carried along
    s.weight = 0; assert(!cg::Draw(b.rig, *set, s, now.data(), out.data())); s.weight = 1; set->gaits[cb::Fast][0].ok = false; assert(!cg::Draw(b.rig, *set, s, now.data(), out.data()));
}
int main() { TestPick(); TestRhythm(); TestDraw(); std::puts("copy_gait ok"); return 0; }
