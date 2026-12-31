// The partner's legs and unused arm at a device (src/game/copy_work.h), on a small body made up here: the rules, at 15, 60 and 144 frames a second.
#include "game/copy_work.h"
#include "game/copy_standin.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace aimp;
namespace cw = copy_work; namespace cb = copy_body; namespace cp = copy_pose;
using bones::Trs;
struct Body {
    static constexpr unsigned N = 24; int16_t parents[N]; Trs rest[N]; cb::Rig rig; unsigned n = 0;
    int Add(int p, float x, float y, float z) { parents[n] = int16_t(p); rest[n].t[0] = x; rest[n].t[1] = y; rest[n].t[2] = z; return int(n++); }
    Body() {
        const int root = Add(-1, 0, 0, 0), hips = Add(root, 0, 0.93f, 0); int thigh[2], calf[2], foot[2], toe[2];
        for (int s = 0; s < 2; ++s) { thigh[s] = Add(hips, s ? 0.09f : -0.09f, 0, 0); calf[s] = Add(thigh[s], 0, -0.45f, 0.02f); foot[s] = Add(calf[s], 0, -0.415f, -0.02f); toe[s] = Add(foot[s], 0, -0.06f, 0.14f); }
        const int spine = Add(hips, 0, 0.03f, 0), neck = Add(spine, 0, 0.50f, 0), head = Add(neck, 0, 0.12f, 0.02f); for (int s = 0; s < 2; ++s) { const float x = s ? 1.f : -1.f; auto& a = rig.arms[s]; a.shoulder = Add(spine, x * 0.04f, 0.45f, 0); a.arm = Add(a.shoulder, x * 0.115f, 0, 0); a.fore = Add(a.arm, x * 0.02f, -0.28f, 0); a.hand = Add(a.fore, 0, -0.26f, 0.01f); }
        rig.count = n; rig.parents = parents; rig.reference = rest; rig.limbs = {{thigh[0], thigh[1]}, {calf[0], calf[1]}, {rig.arms[0].arm, rig.arms[1].arm}}; rig.low = {hips, spine, neck, head, {foot[0], foot[1]}, {toe[0], toe[1]}}; }
    std::vector<Trs> Pose() const { std::vector<Trs> m(rest, rest + n); for (unsigned i = 0; i < n; ++i) if (parents[i] >= 0) m[i] = bones::Compose(m[parents[i]], rest[i]); return m; }
};
// A made-up use as the game's clips do it: the post sinks 33 cm into the floor, the left hand on a handle one metre up which goes 45 cm away and comes back.
struct Play { Body b; float yaw = 0.7f, sink = 0.33f, wall = 9, from = 1, to = 5, high = 1.0f; uint32_t leaf = 0xB6A1470Cu; bool two = false; float cutAt = 99;
    std::vector<Trs> At(float t, copy_tape::Frame& f) const {
        f = {}; f.at = t * 1000; const float in = cb::Smooth(t, from, from + 0.35f) * (1 - cb::Smooth(t, to, to + 0.8f)), far_ = 0.36f * cb::Smooth(t, from + 1.2f, from + 1.6f) * (1 - cb::Smooth(t, to - 0.7f, to - 0.2f)), ahead = in * 0.1f + far_, c = std::cos(yaw), n = std::sin(yaw);
        const float place[3] = {10 + ahead * n, 5 - sink * in, -7 + ahead * c}; f.m[0] = c; f.m[2] = -n; f.m[5] = 1; f.m[8] = n; f.m[10] = c; f.m[15] = 1; for (unsigned j = 0; j < 3; ++j) f.m[12 + j] = place[j];
        const bool uses = t >= from && t < to; f.leaf = t >= from ? leaf : 0; f.clipAt = uses ? 16 : t >= to ? uint32_t((t - to) * 1000) + 16 : ~0u; f.level = 5; f.cut = t > cutAt; f.seen.at = 1; f.seen.from[0] = 10; f.seen.from[1] = 5; f.seen.from[2] = -7; f.seen.yaw = yaw; f.seen.floor = 5; for (float& a : f.seen.ahead) a = wall < copy_tape::kRayM ? wall : copy_tape::kRayM;
        auto p = b.Pose(); for (unsigned s = 0; s < 2; ++s) { const auto& a = b.rig.arms[s]; const float one = s ? 1.f : -1.f, w = !s || two ? in : 0; const float hang[3] = {one * 0.22f, 0.86f, 0.02f}, out[3] = {0.5f, 0.98f, -0.08f}, handle[3] = {one * 0.1f, high + sink * in, 0.33f}; float goal[3], elbow[3] = {one * 0.5f, 1.0f, -0.2f};
            for (unsigned j = 0; j < 3; ++j) goal[j] = hang[j] + ((s && !two ? out[j] : handle[j]) - hang[j]) * (s && !two ? in : w); cp::Solve(p.data(), b.rig.count, b.rig.parents, a, goal, elbow, p[a.hand].q); }
        return p; }
};
static void World(const float m[16], const float a[3], float to[3]) { cw::ToWorld(m, a, to); }
struct Seen { float slide = 0, low = 9, jump = 0, off = 0, bend = 9, past = -9, side = 9, hipsLow = 9, when = 0; unsigned steps = 0, what = 0; bool after = true, both = false; };
static Seen Run(const Play& play, float fps, float until, float skipFrom = 99, float skipTo = 99, bool must = true) {
    cw::Lab lab; const auto& r = play.b.rig; Seen out; float feet[2][3]{}, last[4][2][3]{}; bool stood[2]{}; int frames = 0;
    for (float t = 0; t < until; t += 1 / fps) {
        if (t > skipFrom && t < skipTo) { frames = 0; stood[0] = stood[1] = false; continue; } copy_tape::Frame f; auto p = play.At(t, f); const auto was = p; lab.Frame(f, r, p.data()); const auto& w = lab.worker; for (const auto& b : p) assert(bones::Valid(b));
        if (!w.on) { assert(!std::memcmp(p.data(), was.data(), p.size() * sizeof(Trs))); if (t > play.to + 0.1f && t < play.to + 0.3f && f.cut == 0 && must) out.after = false; stood[0] = stood[1] = false; }       // nothing to do: to the bit
        const int seen[4] = {r.low.hips, r.limbs.calf[0], r.low.foot[0], r.low.foot[1]}; for (unsigned i = 0; i < 4; ++i) { float now[3]; World(f.m, p[seen[i]].t, now); if (frames > 2) { float d[3]; for (unsigned j = 0; j < 3; ++j) d[j] = now[j] - 2 * last[i][0][j] + last[i][1][j]; if (cp::Length(d) > out.jump) { out.jump = cp::Length(d); out.when = t; out.what = i; } } for (unsigned j = 0; j < 3; ++j) { last[i][1][j] = last[i][0][j]; last[i][0][j] = now[j]; } }
        if (std::getenv("TRACE") && fps == 60 && t > 5.08f && t < 5.22f) { float knee[3], a[2][3]; World(f.m, p[r.limbs.calf[0]].t, knee); for (unsigned s = 0; s < 2; ++s) World(f.m, p[r.low.foot[s]].t, a[s]); std::printf("%.3f uses %d w %.2f hips %.3f %.3f depth %.2f knee0 %.3f %.3f %.3f ankle0 %.3f %.3f at %.3f t %.2f heel %.2f %.2f to %.3f work %.2f %.2f drawn hips %.3f\n", t, lab.look.uses, w.w, w.hips[1].x - 5, lab.look.Along(&last[0][0][0]), w.depth, lab.look.Along(knee), knee[1] - 5, lab.look.Aside(knee), lab.look.Along(a[0]), a[0][1] - 5, lab.look.Along(w.foot[0].at), w.foot[0].t, w.foot[0].heel, w.foot[0].raised, lab.look.Along(w.foot[0].to), w.arm[0].work, w.arm[1].work, last[0][0][1] - 5); }
        ++frames; if (!w.on || w.w < 0.999f) { stood[0] = stood[1] = false; continue; }
        out.hipsLow = std::fmin(out.hipsLow, w.hips[1].x - 5); out.both = out.both || (w.foot[0].t >= 0 && w.foot[0].t < 0.8f && w.foot[1].t >= 0 && w.foot[1].t < 0.8f);
        for (unsigned s = 0; s < 2; ++s) { if (w.arm[s].work >= 1) for (unsigned j = 0; j < 3; ++j) out.off = std::fmax(out.off, std::fabs(p[r.arms[s].hand].t[j] - was[r.arms[s].hand].t[j]));
            float hip[3], knee[3], ankle[3], toe[3]; World(f.m, p[r.limbs.thigh[s]].t, hip); World(f.m, p[r.limbs.calf[s]].t, knee); World(f.m, p[r.low.foot[s]].t, ankle); World(f.m, p[r.low.toe[s]].t, toe); out.low = std::fmin(out.low, std::fmin(ankle[1] - 0.06f, std::fmin(toe[1], knee[1] - 0.04f)) - 5);
            if (stood[s] && w.foot[s].t < 0) out.slide = std::fmax(out.slide, std::hypot(toe[0] - feet[s][0], toe[2] - feet[s][2])); stood[s] = w.foot[s].t < 0; for (unsigned j = 0; j < 3; ++j) feet[s][j] = toe[j];
            float mid[3]; for (unsigned j = 0; j < 3; ++j) mid[j] = knee[j] - (hip[j] + ankle[j]) * 0.5f; out.bend = std::fmin(out.bend, mid[0] * std::sin(w.foot[s].yaw) + mid[2] * std::cos(w.foot[s].yaw)); out.past = std::fmax(out.past, lab.look.Along(knee) - (lab.look.Along(f.seen.from) + play.wall));
            const auto &e = p[r.arms[s].fore].t, &h = p[r.arms[s].hand].t; out.side = std::fmin(out.side, (s ? 1.f : -1.f) * (e[0] - p[r.low.spine].t[0])); if (w.age > 1 && t < play.to - 0.1f && s && !play.two && std::fabs(h[0] - p[r.low.hips].t[0]) >= 0.40f) std::printf("free hand t %.2f fps %.0f: %.2f %.2f %.2f hips %.2f %.2f work %.2f rest %u wanted %.2f %.2f %.2f\n", t, fps, h[0], h[1], h[2], p[r.low.hips].t[0], p[r.low.hips].t[1], w.arm[s].work, unsigned(w.arm[s].rest), w.arm[s].at[0].x, w.arm[s].at[1].x, w.arm[s].at[2].x);
            if (w.age > 1 && t < play.to - 0.1f && s && !play.two) assert(std::fabs(h[0] - p[r.low.hips].t[0]) < 0.40f); }
        out.steps = w.steps; }
    assert(!lab.worker.on); return out; }
static void TestLever() {
    for (const float fps : {15.f, 60.f, 144.f}) { Play play; const auto s = Run(play, fps, 9);
        std::printf("lever %3.0f fps: steps %u, hand off %.5f, lowest %.3f, slide %.4f, jump %.3f, knee ahead %.3f, elbow out %.3f, hips %.2f (jump: %u at %.2f s)\n", fps, s.steps, s.off, s.low, s.slide, s.jump, s.bend, s.side, s.hipsLow, s.what, s.when);
        assert(s.off < 1e-5f && s.low > -0.02f && s.slide < 0.004f && s.bend > -0.01f && s.side > 0.05f && s.after && !s.both); assert(s.steps >= 5 && s.steps <= 14); assert(s.jump < (fps < 20 ? 0.30f : fps < 100 ? 0.075f : 0.035f)); assert(s.hipsLow > 0.68f && s.hipsLow < 0.84f); } }
static void TestLow() {              // a handle at the height of the knees: one knee goes down, neither goes into the floor
    Play play; play.high = 0.55f; play.sink = 0.55f; play.two = true; const auto s = Run(play, 60, 9); std::printf("low: hips %.2f, lowest %.3f, hand off %.5f\n", s.hipsLow, s.low, s.off); assert(s.hipsLow > 0.46f && s.hipsLow < 0.62f && s.low > -0.03f && s.off < 1e-5f && s.bend > -0.02f); }
static void TestWall() { Play play; play.wall = 0.50f; const auto s = Run(play, 60, 9); std::printf("wall: knee past it %.3f, hand off %.5f\n", s.past, s.off); assert(s.past < 0.02f && s.off < 1e-5f); }
static void TestHitch() {            // a second without a picture in the middle, a beginning never seen: no foot in the floor afterwards
    Play play; const auto a = Run(play, 60, 9, 2.0f, 3.2f), b = Run(play, 60, 9, 0.5f, 2.5f); assert(a.low > -0.02f && b.low > -0.02f && a.off < 1e-5f && b.off < 1e-5f); }
static void TestCut() { Play play; play.cutAt = 2.5f; const auto s = Run(play, 60, 9, 99, 99, false); assert(s.off < 1e-5f); }        // grabbed: gone within a moment (Run asserts that it is off at the end)
static void TestElsewhere() {        // terminals, vents, ladders, save stations, cupboards, the torch, nothing: no bone moves (Run compares the bits while it is off)
    for (const uint32_t leaf : {0xC23091D5u, 0x7BDD865Du, 0xD450D3A0u, 0xBB66ADCCu, 0x610F176Au, 0x49B55D80u, 0x49F62ECFu, 0x8F8ED13Du, 0xC5CAB4ACu, 0x99446DBBu, 0xB6049D5Du, 0xB0C7D177u, 0x5B291487u, 0xB4675989u, 0xD1714F82u, 0u}) assert(!cw::DeviceOf(leaf));
    for (const uint32_t leaf : {0xB6A1470Cu, 0xDEA3FE2Fu, 0xC1480202u, 0x93C659D8u, 0xD6692E2Bu, 0x641B4253u, 0xABCDC492u, 0xA7DE8870u}) assert(cw::DeviceOf(leaf));
    assert(cw::DeviceOf(0x641B4253u)->hand[0] == cw::Hand::Seen);
    Play play; play.leaf = 0xC23091D5u; cw::Lab lab; for (float t = 0; t < 8; t += 1 / 60.f) { copy_tape::Frame f; auto p = play.At(t, f); const auto was = p; lab.Frame(f, play.b.rig, p.data()); assert(!std::memcmp(p.data(), was.data(), p.size() * sizeof(Trs))); } assert(!lab.worker.uses); }
static void TestParts() { namespace ds = device_steps; assert(ds::Of("0") == 0 && ds::Of("") == 0 && ds::Of("nonsense") == 0 && ds::Of("1") == ds::All && ds::Of("Levers, cranks") == (ds::Levers | ds::Cranks) && ds::Of("highlevers;braces fuses,rewire,buttons,keypads,levers,cranks,handwork,suit") == ds::All && ds::Of("handwork") == ds::Handwork);
    assert(cw::PartOf(0xB6A1470Cu, 0x11C0943Fu) == ds::Levers && cw::PartOf(0xB6A1470Cu, 0xE8E0C3A7u) == ds::HighLevers && cw::PartOf(0xB6A1470Cu, 0xDDE6C914u) == ds::Fuses && cw::PartOf(0xB6A1470Cu, 0x659B0FDFu) == ds::Braces && cw::PartOf(0xC1480202u, 0) == ds::Braces);
    assert(cw::PartOf(0xDEA3FE2Fu, 0) == ds::Cranks && (cw::PartOf(0x7A8EB876u, 0) & ds::Cranks) && cw::PartOf(0x641B4253u, 0) == ds::Buttons && cw::PartOf(0xA7DE8870u, 0) == ds::Keypads && cw::PartOf(0xC23091D5u, 0) == 0); }
static void TestBroken() { Play play; cw::Lab lab; for (float t = 0; t < 3; t += 1 / 60.f) { copy_tape::Frame f; auto p = play.At(t, f); if (t > 2) p[play.b.rig.low.foot[1]].t[1] = NAN; const auto was = p; lab.Frame(f, play.b.rig, p.data()); if (t > 2) assert(!lab.worker.on && !std::memcmp(p.data(), was.data(), p.size() * sizeof(Trs))); } }
static void TestBelt() {             // a tool in the hand stays to the bit; one half a metre away hangs at the hip; no jump between the two
    Body b; auto& r = b.rig; const int gun = b.Add(r.arms[1].hand, 0, -0.06f, 0); r.arms[1].weapon = gun; r.count = b.n; auto pose = b.Pose(); float last[3]{}; bool any = false;
    for (float x = 0.05f; x < 0.7f; x += 0.005f) { auto p = pose; for (unsigned j = 0; j < 3; ++j) p[gun].t[j] = p[r.arms[1].hand].t[j]; p[gun].t[2] -= x; const auto was = p; const float w = cw::ToBelt(r, p.data()); if (x < 0.19f) assert(w == 0 && !std::memcmp(p.data(), was.data(), p.size() * sizeof(Trs)));
        if (x > 0.37f) assert(w == 1 && std::fabs(p[gun].t[0] - p[r.low.hips].t[0] - cw::kBeltAside) < 1e-4f && std::fabs(p[gun].t[2] - p[r.low.hips].t[2] - cw::kBeltAhead) < 1e-4f);
        if (any) { float d[3]; for (unsigned j = 0; j < 3; ++j) d[j] = p[gun].t[j] - last[j]; assert(cp::Length(d) < 0.05f); } any = true; for (unsigned j = 0; j < 3; ++j) last[j] = p[gun].t[j]; } }
// The space suit's animations: a body whose thighs are half as long and which hangs in the air. It stands instead, its hands where its owner's are, and the way in and out has no jump.
static void TestStandIn() {
    for (const float fps : {15.f, 60.f, 144.f}) { Body b; const auto& r = b.rig; copy_standin::Stand stand; const auto rest = b.Pose(); std::vector<Trs> last; float jump = 0, most = 0, off = 9, when = 0; bool ran = false;
        for (float t = 0; t < 7; t += 1 / fps) { const bool runs = t > 1 && t < 4.4f; const float w = cb::Smooth(t, 1, 1.4f) * (1 - cb::Smooth(t, 4, 4.4f)); auto p = rest; for (unsigned i = 0; i < r.count; ++i) for (unsigned j = 0; j < 3; ++j) p[i].t[j] += (rest[i].t[j] * 0.45f + (j == 1 ? 1.2f : 0) - rest[i].t[j]) * w;
            const auto clip = p; const float hands[6] = {-0.12f, 1.1f, 0.45f, 0.10f, 0.7f, -0.2f}; copy_standin::Place root; root.at[0] = 10; root.at[1] = 5; root.at[2] = -7; root.yaw = 0.7f; const bool whole = stand.Whole(r, p.data(), runs);
            // The clip has its root half a metre further on and turned round; the owner's eye says where it really is.
            const auto stood = root; if (runs) { const float k = cb::Smooth(t, 1, 1.3f); root.at[0] += 0.5f * std::sin(0.7f) * k; root.at[2] += 0.5f * std::cos(0.7f) * k; root.yaw += copy_standin::kPi * k; } root.at[1] -= 0.49f * cb::Smooth(t, 4.38f, 4.60f) * (1 - cb::Smooth(t, 4.62f, 5.0f)); const float eye[3] = {stood.at[0] - root.at[0] + 0.1f * std::sin(0.7f), 1.6f, stood.at[2] - root.at[2] + 0.1f * std::cos(0.7f)}, look[3] = {std::sin(0.8f), -0.2f, std::cos(0.8f)};
            const auto wants = copy_standin::Under(root, eye, look); if (t < 1 || t > 1.3f) assert(std::hypot(wants.at[0] - stood.at[0], wants.at[2] - stood.at[2]) < 0.001f && std::fabs(std::remainder(wants.yaw - stood.yaw, 6.2831853f)) < 0.001f);
            copy_standin::Place theirs = stood; theirs.at[0] += 0.2f;       // the hands come from the owner's root, which is neither
            float a[16], b[16], from[6]; stood.Matrix(a); theirs.Matrix(b); for (int s = 0; s < 2; ++s) { float w[3]; cw::ToWorld(a, hands + 3 * s, w); cw::ToModel(b, w, from + 3 * s); }
            stand.Step(r, p.data(), whole, runs, !runs, root, wants, theirs, t > 1.3f && t < 4 ? from : nullptr, 1 / fps); stand.Make(r, p.data(), t < 3); ran = ran || stand.on;
            for (unsigned i = 0; i < r.count; ++i) assert(bones::Valid(p[i])); most = std::fmax(most, std::fabs(cb::Apart(p[r.limbs.thigh[1]], p[r.limbs.calf[1]]) - cb::Apart(rest[r.limbs.thigh[1]], rest[r.limbs.calf[1]])));
            if (!stand.on) assert(!std::memcmp(p.data(), clip.data(), p.size() * sizeof(Trs))); if (t > 2.2f && t < 2.9f) { off = 0; for (unsigned j = 0; j < 3; ++j) off = std::fmax(off, std::fabs(p[r.arms[0].hand].t[j] - hands[j])); assert(p[r.arms[1].hand].t[2] < 0.1f); }
            { float m[16]; (stand.on ? stand.place : root).Matrix(m); auto w = p; for (unsigned i = 0; i < r.count; ++i) cw::ToWorld(m, p[i].t, w[i].t); if (!last.empty()) for (const int bone : {r.low.hips, r.low.head, r.low.foot[0], r.limbs.calf[1]}) if (cb::Apart(w[bone], last[bone]) > jump) { jump = cb::Apart(w[bone], last[bone]); when = t; } last = w; } }
        std::printf("stand-in %3.0f fps: thigh off %.3f, a frame moves %.3f (%.2f s), hand off %.4f\n", fps, most, jump, when, off); assert(ran && !stand.on && most < 0.02f && jump < (fps < 20 ? 0.09f : 0.03f) && off < 0.01f); }
    namespace ds = device_steps; for (const uint32_t leaf : {0xBC53D71Bu, 0x830A9A37u, 0xD4428C37u, 0x048C3244u, 0x6384CA07u, 0xAE7139D2u}) assert(cw::PartOf(leaf, 0) == ds::Handwork); for (const uint32_t leaf : {0xE958AE83u, 0x3CA297CBu, 0xEF1E4FF9u, 0x3E26C592u}) assert(!cw::DeviceOf(leaf));      // whole-body clips
    assert(cw::PartOf(0x06322D79u, 0) == ds::Suit && cw::PartOf(0xAC0E1DEFu, 0) == ds::Suit && cw::DeviceOf(0x2067C648u) && !(ds::Of("levers,handwork") & ds::Suit)); }
static void TestSpring() { for (const float dt : {1 / 15.f, 1 / 144.f}) { cw::Spring s; float most = 0; for (float t = 0; t < 1.5f; t += dt) { s.Step(1, 0.3f, dt); most = std::fmax(most, s.x); } assert(most <= 1.0001f && s.x > 0.99f); }
    assert(cw::HipsFor(0.3f) == cw::kLowest && cw::HipsFor(2) == cw::kHighest); for (float h = 0.3f; h < 1.5f; h += 0.01f) assert(cw::HipsFor(h + 0.01f) >= cw::HipsFor(h)); }
int main() { std::setvbuf(stdout, nullptr, _IONBF, 0); TestSpring(); TestElsewhere(); TestParts(); TestBelt(); TestBroken(); TestLever(); TestLow(); TestWall(); TestHitch(); TestCut(); TestStandIn(); std::puts("copy_work: ok"); return 0; }