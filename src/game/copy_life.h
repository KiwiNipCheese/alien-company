#pragma once
#include "game/copy_body.h"

// Life in the partner's ordinary body ([spawn] remote_life, a sum of the numbers below; 0: none). The own player's clips are made for a
// camera: standing is one still picture (0.33 s, nothing moves), the head keeps its height to the millimetre while walking, the feet turn with the
// body as on a plate, and at a run the standing foot slides 11 to 17 cm a step. All of it is in the drawn pose, last of all, and takes
// nothing away from what is there: hands that hold or work something stay exactly where they were, the feet stand or go where the clip or the
// ground has them. Nothing asks these bones but the drawing: NPCs look at the owner's own eye (copy_sight.h).
// Rules worked out on the recorded feet of move_seen, at 15, 60 and 144 frames
// a second: every rate below is per second, never per frame.
// Model space, metres: x lateral, y up, z forward. World: turned by yaw about y.
namespace aimp::copy_life {
namespace cb = copy_body; namespace cp = copy_pose; namespace hc = havok_clip;
using bones::Trs;

enum Part : unsigned { Sway = 1, Turn = 2, Hold = 4, Rise = 8, Tilt = 16, Crouched = 32, Everything = 63 };   // Crouched: sway and rise at half strength while it crouches, else none
constexpr float kPi = 3.14159265f;
inline float Toward(float v, float to, float dt, float tau) { return to + (v - to) * std::exp(-dt / tau); }
inline float Ease(float x) { x = cp::Clamp(x, 0, 1); return x * x * (3 - 2 * x); }
inline float Wrap(float a) { return std::remainder(a, 2 * kPi); }

// --- the feet over the ground ------------------------------------------------------
struct Shift { float x = 0, z = 0, lift = 0, yaw = 0; };      // of one foot from where the clip has it: world axes
constexpr float kStepYaw = 0.785f, kStepM = 0.13f, kLiftM = 0.05f, kHoldM = 0.16f, kStandM = 0.22f, kMostYaw = 1.4f, kRunYaw = 0.6f;
struct Foot {
    float off[2]{}, yaw = 0, low = 0, back = 0, slip = 0, bias = 0, lift = 0, last[2]{}; bool on = false; uint32_t plants = 0, steps = 0;      // steps: on the spot
    float swing = -1, seconds = 0.3f, from[2]{}, fromYaw = 0, need = 0;       // swing: 0..1 while it takes a step on the spot
};
// Which foot stands, and where it has to stay. A foot stands while it goes back against the body's way, low, or while the body stands.
// A standing one is kept on its spot (its clip slides on under it); it comes down half a slip ahead of the clip, learned from its last steps,
// so that 16 cm to either side are enough. Turned more than 45 degrees over its feet, a standing body lifts one and puts it down anew, then
// the other. Off the ground a foot goes back to its clip.
struct Feet {
    Foot foot[2]; float v[2]{}, dir[2]{0, 1}, at[3]{}, weight = 0; bool known = false, stands = false; int next = -1;
    static bool Placed(const float at[2], float x, float z, float dt) { const float d = std::hypot(x - at[0], z - at[1]); return dt > 0.25f || d > 0.08f + 7 * dt; }     // put somewhere, not walked
    // feet: model space, left x y z, right x y z. allowed: nothing else has the body.
    void Step(float dt, float x, float z, float yaw, const float feet[6], unsigned parts, bool allowed, Shift out[2]) {
        out[0] = out[1] = {}; const float c = std::cos(yaw), n = std::sin(yaw); float w[2][2];
        for (unsigned i = 0; i < 2; ++i) { w[i][0] = x + feet[3 * i] * c + feet[3 * i + 2] * n; w[i][1] = z - feet[3 * i] * n + feet[3 * i + 2] * c; }
        if (!known || !(dt > 0) || Placed(at, x, z, dt)) {
            for (unsigned i = 0; i < 2; ++i) { const auto plants = foot[i].plants, steps = foot[i].steps; foot[i] = {}; foot[i].plants = plants; foot[i].steps = steps; foot[i].last[0] = w[i][0]; foot[i].last[1] = w[i][1]; foot[i].low = feet[3 * i + 1]; foot[i].on = true; }      // no footfall: it stood already
            v[0] = v[1] = 0; weight = 0; next = -1; stands = false; known = true; at[0] = x; at[1] = z; at[2] = yaw; return; }
        const float d[2] = {x - at[0], z - at[1]}, turned = Wrap(yaw - at[2]); at[0] = x; at[1] = z; at[2] = yaw;
        for (unsigned k = 0; k < 2; ++k) v[k] = Toward(v[k], d[k] / dt, dt, 0.05f);
        const float speed = std::hypot(v[0], v[1]); stands = speed < (stands ? 0.25f : 0.12f); if (speed > 0.3f) { dir[0] = v[0] / speed; dir[1] = v[1] / speed; }
        weight = cp::Clamp(weight + (allowed ? dt / 0.25f : -dt / 0.20f), 0, 1);
        for (unsigned i = 0; i < 2; ++i) {
            auto& f = foot[i]; const float moved[2] = {w[i][0] - f.last[0], w[i][1] - f.last[1]}, y = feet[3 * i + 1]; f.last[0] = w[i][0]; f.last[1] = w[i][1];
            f.low = std::fmin(f.low + 0.03f * dt, y); f.back = Toward(f.back, ((moved[0] - d[0]) * dir[0] + (moved[1] - d[1]) * dir[1]) / dt, dt, 0.025f);
            const bool was = f.on; f.on = stands ? y < f.low + (was ? 0.05f : 0.025f) : y < f.low + 0.075f && f.back < (was ? -0.10f : -0.25f) * speed;
            if (f.on && !was) { ++f.plants; f.slip = 0; }
            if (was && !f.on && !stands) f.bias += (cp::Clamp(f.slip, -0.30f, 0.30f) * 0.5f - f.bias) * 0.6f;
            if (f.swing >= 0) {                              // from where it stood to where the body has it by now
                f.swing += dt / f.seconds; const float k = 1 - Ease(f.swing); f.off[0] = f.from[0] * k; f.off[1] = f.from[1] * k; f.yaw = f.fromYaw * k;
                f.lift = kLiftM * std::sin(kPi * cp::Clamp(f.swing, 0, 1)) * std::fmin(1.f, f.need);
                if (f.swing >= 1 || !stands) { f.swing = -1; f.lift = 0; ++f.steps; }
                continue; }
            if (f.on && (parts & (stands ? Turn : Hold))) {
                f.off[0] -= moved[0]; f.off[1] -= moved[1]; f.yaw -= turned; f.slip += moved[0] * dir[0] + moved[1] * dir[1]; if (!stands) f.yaw = cp::Clamp(f.yaw, -kRunYaw, kRunYaw);
                const float far_ = std::hypot(f.off[0], f.off[1]), most = stands ? kStandM : kHoldM; if (far_ > most) { f.off[0] *= most / far_; f.off[1] *= most / far_; }
            } else { const float ahead = !stands && (parts & Hold) && speed > 0.8f ? f.bias : 0; for (unsigned k = 0; k < 2; ++k) f.off[k] = Toward(f.off[k], dir[k] * ahead, dt, 0.07f); f.yaw = Toward(f.yaw, 0, dt, 0.08f); }
        }
        if (stands && (parts & Turn)) {
            float need[2]; for (unsigned i = 0; i < 2; ++i) need[i] = std::fmax(std::fabs(foot[i].yaw) / kStepYaw, std::hypot(foot[i].off[0], foot[i].off[1]) / kStepM);
            if (foot[0].swing < 0 && foot[1].swing < 0) { int i = -1;
                if (next >= 0) { if (need[next] > 0.3f) i = next; next = -1; }       // the other foot comes along
                else if (need[0] > 1 || need[1] > 1) { i = need[0] >= need[1] ? 0 : 1; next = 1 - i; }
                if (i >= 0) { auto& f = foot[i]; f.swing = 0; f.seconds = cp::Clamp(0.34f - 0.10f * need[i], 0.16f, 0.30f); f.from[0] = f.off[0]; f.from[1] = f.off[1]; f.fromYaw = f.yaw; f.need = need[i]; } }
            for (auto& f : foot) f.yaw = cp::Clamp(f.yaw, -kMostYaw, kMostYaw);      // turned faster than it can step: it slides along at the limit
        } else next = -1;
        for (unsigned i = 0; i < 2; ++i) out[i] = {foot[i].off[0] * weight, foot[i].off[1] * weight, foot[i].lift * weight, foot[i].yaw * weight};
    }
};

// --- the body over the feet ----------------------------------------------------------
// rise: up as a leg passes under the body, down as the feet are farthest apart, 1.2 to 1.6 cm either way. ahead, side: how far the
// trunk leans into a start and back at a stop, radians; nothing at a steady speed. sway: how much of the standing person's clip.
struct Lean { float rise = 0, ahead = 0, side = 0, sway = 0; bool Any() const { return std::fabs(rise) > 1e-5f || std::fabs(ahead) > 1e-5f || std::fabs(side) > 1e-5f || sway > 1e-4f; } };
struct Trunk {
    float fast[2]{}, slow[2]{}, at[2]{}, peak = 0.2f, amount = 0, weight = 0; Lean now; cb::Ramp still; bool known = false;
    Lean Step(float dt, float x, float z, float yaw, const float feet[6], bool low, unsigned parts, bool allowed) {
        if (!known || !(dt > 0) || Feet::Placed(at, x, z, dt)) { *this = {}; known = true; at[0] = x; at[1] = z; return {}; }
        const float v[2] = {(x - at[0]) / dt, (z - at[1]) / dt}, c = std::cos(yaw), n = std::sin(yaw); at[0] = x; at[1] = z;
        for (unsigned k = 0; k < 2; ++k) { fast[k] = Toward(fast[k], v[k], dt, 0.09f); slow[k] = Toward(slow[k], v[k], dt, 0.30f); }
        const float speed = std::hypot(fast[0], fast[1]), gain[2] = {fast[0] - slow[0], fast[1] - slow[1]}, degree = kPi / 180; const bool crouched = low && !(parts & Crouched);
        const float ahead = parts & Tilt ? cp::Clamp((gain[0] * n + gain[1] * c) * 3.2f, -5, 5) * degree : 0, side = parts & Tilt ? cp::Clamp((gain[0] * c - gain[1] * n) * 2.4f, -3, 3) * degree : 0;
        now.ahead = Toward(now.ahead, ahead, dt, 0.06f); now.side = Toward(now.side, side, dt, 0.06f);
        const float way[2] = {fast[0] * c - fast[1] * n, fast[0] * n + fast[1] * c}, s = std::fmax(speed, 1e-6f), apart = std::fabs((feet[0] - feet[3]) * way[0] / s + (feet[2] - feet[5]) * way[1] / s);
        peak = std::fmax(Toward(peak, 0.15f, dt, 1.2f), apart); const float up = 1 - 2 * (apart / peak) * (apart / peak);
        const float want = parts & Rise && !crouched ? Ease((speed - 0.25f) / 0.6f) * (0.012f + 0.004f * Ease((speed - 1.5f) / 2.5f)) * (low ? 0.5f : 1.f) : 0;
        amount = Toward(amount, want, dt, 0.12f); now.rise = Toward(now.rise, up * amount, dt, 0.025f);
        now.sway = still.Step((parts & Sway) && !crouched && speed < 0.15f, dt, 0.7f, 0.25f) * (low ? 0.5f : 1.f);
        weight = cp::Clamp(weight + (allowed ? dt / 0.25f : -dt / 0.20f), 0, 1); const float w = Ease(weight); return {now.rise * w, now.ahead * w, now.side * w, now.sway * w};
    }
};

// The standing person: HUMAN jb_search_idle_fwd_loop04 (4.2 s, played a little slower; the head goes 6 cm, the feet nowhere, end and beginning are
// one). Not the pose, only how each bone turns about its own mean: added to whatever the partner stands like.
constexpr uint32_t kSwayBones[] = {0x9000B1D7u, 0x6B234594u, 0x4D86A2BFu, 0x4E86A452u, 0x4F86A5E5u, 0x4F002112u, 0x305A7FC3u, 0xF5E6A9EAu, 0x7D3D0E95u};      // hips, spine (4), neck, head, upper arms
constexpr unsigned kSways = sizeof(kSwayBones) / sizeof(kSwayBones[0]); constexpr float kSwayRate = 0.85f;
struct Swaying {
    int track[kSways]; float mean[kSways][4], middle[3]{}; bool ok = false;
    void Make(const hc::Clip& c, const hc::Skeleton& s) {
        ok = false; if (!c.Whole() || !s.count) return; static thread_local Trs t[bones::MaxBones]; float first[kSways][4]{};
        for (unsigned b = 0; b < kSways; ++b) { track[b] = -1; const int bone = s.Bone(kSwayBones[b]); for (unsigned i = 0; i < c.tracks; ++i) if (bone >= 0 && c.bone[i] == bone) track[b] = int(i); if (track[b] < 0) return; for (auto& q : mean[b]) q = 0; }
        for (unsigned k = 0; k < 48; ++k) { c.Sample(c.length * float(k) / 48.f, t);
            for (unsigned b = 0; b < kSways; ++b) { const auto* q = t[track[b]].q; if (!k) for (unsigned j = 0; j < 4; ++j) first[b][j] = q[j]; float dot = 0; for (unsigned j = 0; j < 4; ++j) dot += q[j] * first[b][j]; for (unsigned j = 0; j < 4; ++j) mean[b][j] += dot < 0 ? -q[j] : q[j]; }
            for (unsigned j = 0; j < 3; ++j) middle[j] += t[track[0]].t[j] / 48.f; }
        for (auto& q : mean) { float l = 0; for (const float v : q) l += v * v; l = std::sqrt(l); if (!(l > 1e-3f)) return; for (auto& v : q) v /= l; }
        ok = true; }
};
inline void SwayBy(const cb::Rig& r, const uint32_t* hashes, const Swaying& s, const hc::Clip& c, float time, float w, Trs* out) {
    static thread_local Trs t[bones::MaxBones]; c.Sample(std::fmod(time * kSwayRate, c.length), t);
    const auto& hips = t[s.track[0]]; cb::Move(r, out, (hips.t[0] - s.middle[0]) * w, (hips.t[1] - s.middle[1]) * w, (hips.t[2] - s.middle[2]) * w);
    for (unsigned b = 0; b < kSways; ++b) { int bone = -1; for (unsigned i = 0; i < r.count; ++i) if (hashes[i] == kSwayBones[b]) { bone = int(i); break; } if (bone < 0) continue;
        // The turn is given in the parent's frame: brought into the model's through the parent as it is drawn now.
        float back[4], by[4], none[4] = {0, 0, 0, 1}, part[4]; cp::Inverse(s.mean[b], back); bones::Mul(t[s.track[b]].q, back, by); cp::Blend(none, by, w, part);
        const int p = r.parents[bone]; if (p >= 0) { float undo[4], a[4]; cp::Inverse(out[p].q, undo); bones::Mul(out[p].q, part, a); bones::Mul(a, undo, part); }
        cp::Turn(out, r.count, r.parents, bone, part); }
}

// One hand back to the very place it had, with all that hangs on it: the arm is bent to it, and what the arm cannot give is left in the wrist.
inline void Return(const cb::Rig& r, const Trs* was, unsigned s, Trs* out) {
    const auto& a = r.arms[s]; cp::Solve(out, r.count, r.parents, a, was[a.hand].t, out[a.fore].t, was[a.hand].q);
    bool below[bones::MaxBones]{}; below[a.hand] = true; out[a.hand] = was[a.hand];
    for (unsigned i = unsigned(a.hand) + 1; i < r.count; ++i) { const int p = r.parents[i]; below[i] = p >= 0 && below[p]; if (below[i]) out[i] = was[i]; }
}
// All of it onto the finished pose. holds: that hand holds or works something. `was` is scratch of r.count.
inline void Apply(const cb::Rig& r, const uint32_t* hashes, const Swaying* sway, const hc::Clip* clip, float time, const Lean& lean, const Shift shift[2], float yaw, const bool holds[2], Trs* out) {
    const auto small_ = [](const Shift& s) { return std::fabs(s.x) + std::fabs(s.z) + s.lift < 1e-4f && std::fabs(s.yaw) < 1e-4f; };
    if (!lean.Any() && small_(shift[0]) && small_(shift[1])) return;                       // nothing to do: the pose stays as it is, to the bit
    static thread_local Trs was[bones::MaxBones]; std::memcpy(was, out, r.count * sizeof(Trs));
    if (lean.sway > 1e-4f && sway && sway->ok && clip) SwayBy(r, hashes, *sway, *clip, time, lean.sway, out);
    if (std::fabs(lean.rise) > 1e-5f) cb::Move(r, out, 0, lean.rise, 0);
    if (std::fabs(lean.ahead) + std::fabs(lean.side) > 1e-5f) { float a[4], b[4], q[4];
        cp::AxisQuat(0, lean.ahead, a); cp::AxisQuat(2, -lean.side, b); bones::Mul(b, a, q); cp::Turn(out, r.count, r.parents, r.low.spine, q);
        cp::AxisQuat(0, -lean.ahead * 0.6f, a); cp::AxisQuat(2, lean.side * 0.6f, b); bones::Mul(b, a, q); cp::Turn(out, r.count, r.parents, r.low.neck, q); }       // it looks where it looked
    // The feet: where they were, and by their shift. The hips come down by what the longer leg lacks.
    const float c = std::cos(yaw), n = std::sin(yaw); float goal[2][3], lack = 0;
    for (unsigned s = 0; s < 2; ++s) { const auto &f = was[r.low.foot[s]].t, &h = out[r.limbs.thigh[s]].t; const auto& d = shift[s];
        goal[s][0] = f[0] + d.x * c - d.z * n; goal[s][1] = f[1] + d.lift; goal[s][2] = f[2] + d.x * n + d.z * c;
        const float most = (cb::Apart(out[r.limbs.thigh[s]], out[r.limbs.calf[s]]) + cb::Apart(out[r.limbs.calf[s]], out[r.low.foot[s]])) * 0.9985f, x = goal[s][0] - h[0], z = goal[s][2] - h[2], level = std::sqrt(x * x + z * z), high = std::sqrt(cp::Clamp(most * most - level * level, 0, 9));
        lack = std::fmax(lack, h[1] - goal[s][1] - high); }
    if (lack > 0) cb::Move(r, out, 0, -std::fmin(lack, 0.06f), 0);
    for (unsigned s = 0; s < 2; ++s) { const cp::Arm leg{r.limbs.thigh[s], r.limbs.thigh[s], r.limbs.calf[s], r.low.foot[s], -1}; float turn[4], q[4]; cp::AxisQuat(1, shift[s].yaw, q); bones::Mul(q, was[leg.hand].q, turn);
        // The knee stays on its side and goes half way with the foot.
        float half[4], bend[3], to[3]; cp::AxisQuat(1, shift[s].yaw * 0.5f, half); for (unsigned j = 0; j < 3; ++j) bend[j] = was[leg.fore].t[j] - (was[leg.arm].t[j] + was[leg.hand].t[j]) * 0.5f; bend[2] += 0.02f; bones::Rotate(half, bend, to);
        const float size = std::fmax(cp::Length(to), 1e-4f), knee[3] = {(out[leg.arm].t[0] + goal[s][0]) * 0.5f + to[0] / size * 0.4f, (out[leg.arm].t[1] + goal[s][1]) * 0.5f + to[1] / size * 0.4f, (out[leg.arm].t[2] + goal[s][2]) * 0.5f + to[2] / size * 0.4f};
        cp::Solve(out, r.count, r.parents, leg, goal[s], knee, turn); }
    for (unsigned s = 0; s < 2; ++s) if (holds[s]) Return(r, was, s, out);
}
}  // namespace aimp::copy_life
