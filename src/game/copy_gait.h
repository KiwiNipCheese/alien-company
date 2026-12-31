#pragma once
#include "game/copy_body.h"
#include "game/copy_life.h"
#include <memory>

// The partner walks and runs with a whole body ([spawn] remote_gait). The own player's locomotion clips are made for a camera: the head keeps
// its height and its line to the millimetre, the trunk is a post, the arms do not swing. The game's people have a full set of gaits (MALE, walk
// to sprint, every direction). They are read from the game's own file (body_clips.h) and drawn instead: hips and legs always, trunk and arms
// too while the hands are empty.
// The rhythm is not made up: the first-person clip runs on underneath, with its step sounds, and the drawn feet come down when its feet do
// (Rhythm). The length of a step is the way its owner really covers in that time, so a standing foot stays where it is; what is left of its
// sliding is held by copy_life.h Feet. Only the drawn pose: nothing here is read by the game.
// Model space, metres: x to the right, y up, z ahead. Left is 0, right is 1.
namespace aimp::copy_gait {
namespace cb = copy_body; namespace cp = copy_pose; namespace cl = copy_life; namespace hc = havok_clip;
using bones::Trs; using cl::Toward; using cl::Ease; constexpr float kPi = cl::kPi;

// A clip as every drawn skeleton needs it: one round in kKeys pictures. Turns under the parent for the bones it has; the ankles by
// themselves, because MALE's stand 4 cm higher than Taylor's: they go by their height above the ground.
constexpr unsigned kKeys = 32;
struct Picture { std::vector<float> turn; float hips[3], ankle[2][3], foot[2][4]; };       // turn: 4 a bone
struct Gait { bool ok = false; float stride = 0, dir = 0, lead = 0; Picture keys[kKeys]; };      // dir: 0 ahead, + right; lead: the moment (0..1) at which the left foot is farthest along the way

constexpr float kLate = 0.06f;       // of a round: at a run the first-person foot comes down this much after it was farthest ahead
constexpr float kBend = 0.21f;       // radians
struct Set {
    Gait gaits[cb::GaitCount][2]; bool has[bones::MaxBones]{}; int16_t mirror[bones::MaxBones]{}; bool symmetric = false, whole = false; unsigned next = 0;
};
inline void ModelOf(unsigned n, const int16_t* parents, Trs* t) { for (unsigned i = 0; i < n; ++i) if (parents[i] >= 0) t[i] = bones::Compose(t[parents[i]], t[i]); }
inline void Flip(const float q[4], float out[4]) { out[0] = q[0]; out[1] = -q[1]; out[2] = -q[2]; out[3] = q[3]; }      // the turn as a mirror at x = 0 shows it
// The bone on the other side, by place in the reference pose. The reference stands on z in the file; its root turns it.
inline void Mirrors(const cb::Rig& r, const Trs* model, Set& set) {
    set.symmetric = true;
    for (unsigned i = 0; i < r.count; ++i) { float best = 9; int at = -1;
        for (unsigned j = 0; j < r.count; ++j) { const float d[3] = {model[i].t[0] + model[j].t[0], model[i].t[1] - model[j].t[1], model[i].t[2] - model[j].t[2]}; float e = cp::Length(d);
            const int p = r.parents[i], q = r.parents[j]; if ((p < 0) != (q < 0) || (p >= 0 && set.mirror[p] != q)) continue; if (e < best - 1e-4f || (e < best + 1e-4f && j == i)) { best = e; at = int(j); } }
        set.mirror[i] = int16_t(at < 0 || best > 0.01f ? int(i) : at); }       // two of the face have none
    for (unsigned k = 0; k < 2; ++k) for (const int* pair : {r.limbs.thigh, r.limbs.calf, r.limbs.arm, r.low.foot, r.low.toe}) set.symmetric = set.symmetric && set.mirror[pair[k]] == pair[1 - k];
}
// One gait and, for a sideways one, its mirror. A few ms: one a frame until all are there.
inline void Bake(const cb::Rig& r, const cb::Fit& fit, const hc::Skeleton& s, const hc::Clip& clip, bool mirrored, Set& set, Gait* out) {
    static thread_local Trs track[bones::MaxBones], from[bones::MaxBones], still[bones::MaxBones], pose[bones::MaxBones], rest[bones::MaxBones], flipped[bones::MaxBones];
    const auto end = clip.RootAt(clip.length); const float stride = std::hypot(end.t[0], end.t[2]); if (!clip.Whole() || !(stride > 0.3f)) return;
    int foot[2]; for (unsigned k = 0; k < 2; ++k) { foot[k] = fit.from[r.low.foot[k]]; if (foot[k] < 0) return; }
    for (unsigned key = 0; key < kKeys; ++key) {
        clip.Sample(clip.length * float(key) / float(kKeys), track); for (unsigned i = 0; i < s.count; ++i) from[i] = still[i] = s.rest[i];
        for (unsigned i = 0; i < clip.tracks; ++i) if (clip.bone[i] >= 0 && unsigned(clip.bone[i]) < s.count) from[clip.bone[i]] = track[i];
        for (unsigned i = 0; i < s.count; ++i) if (s.parents[i] < 0) still[i] = from[i];              // both upright, as the clip has its root
        for (unsigned i = 0; i < r.count; ++i) { Trs l = r.reference[i]; const int j = fit.from[i]; rest[i] = l;
            if (j >= 0) { bones::Mul(fit.turn[i], from[j].q, l.q); if (r.parents[i] < 0) { for (unsigned k = 0; k < 3; ++k) l.t[k] = from[j].t[k]; rest[i] = l; } else if (int(i) == fit.hips) for (unsigned k = 0; k < 3; ++k) l.t[k] = from[j].t[k] * fit.scale; }
            pose[i] = l; }
        if (!key) for (unsigned i = 0; i < r.count; ++i) set.has[i] = set.has[i] || fit.from[i] >= 0;
        ModelOf(s.count, s.parents, from); ModelOf(s.count, s.parents, still); ModelOf(r.count, r.parents, pose); ModelOf(r.count, r.parents, rest);
        if (!key && !set.whole) { Mirrors(r, rest, set); set.whole = true; }
        float ankle[2][3], turn[2][4];
        for (unsigned k = 0; k < 2; ++k) { const auto &is = from[foot[k]], &was = still[foot[k]], &own = rest[r.low.foot[k]]; float back[4], by[4];
            ankle[k][0] = is.t[0] * fit.scale; ankle[k][1] = own.t[1] + (is.t[1] - was.t[1]) * fit.scale; ankle[k][2] = is.t[2] * fit.scale;
            cp::Inverse(was.q, back); bones::Mul(is.q, back, by); bones::Mul(by, own.q, turn[k]); }
        for (unsigned side = 0; side < (mirrored && set.symmetric ? 2u : 1u); ++side) { auto& p = out[side].keys[key]; p.turn.assign(size_t(r.count) * 4, 0);
            const Trs* model = pose;
            if (side) { for (unsigned i = 0; i < r.count; ++i) { const int j = set.mirror[i]; float back[4], by[4], other[4]; cp::Inverse(rest[j].q, back); bones::Mul(pose[j].q, back, by); Flip(by, other); flipped[i] = pose[j]; bones::Mul(other, rest[i].q, flipped[i].q); flipped[i].t[0] = -pose[j].t[0]; } model = flipped; }
            for (unsigned i = 0; i < r.count; ++i) { const int q = r.parents[i]; float l[4]; if (q < 0) std::memcpy(l, model[i].q, 16); else { float back[4]; cp::Inverse(model[q].q, back); bones::Mul(back, model[i].q, l); } std::memcpy(&p.turn[size_t(i) * 4], l, 16); }
            for (unsigned j = 0; j < 3; ++j) p.hips[j] = model[r.low.hips].t[j];
            for (unsigned k = 0; k < 2; ++k) { const unsigned o = side ? 1 - k : k; for (unsigned j = 0; j < 3; ++j) p.ankle[k][j] = ankle[o][j]; std::memcpy(p.foot[k], turn[o], 16);
                if (side) { p.ankle[k][0] = -p.ankle[k][0]; float back[4], by[4], other[4]; cp::Inverse(rest[r.low.foot[o]].q, back); bones::Mul(turn[o], back, by); Flip(by, other); bones::Mul(other, rest[r.low.foot[k]].q, p.foot[k]); } } } }
    for (unsigned side = 0; side < (mirrored && set.symmetric ? 2u : 1u); ++side) { auto& g = out[side]; g.stride = stride * fit.scale; g.dir = std::atan2(side ? -end.t[0] : end.t[0], end.t[2]);
        const float x = std::sin(g.dir), z = std::cos(g.dir); float a = 0, b = 0;
        for (unsigned k = 0; k < kKeys; ++k) { const auto& p = g.keys[k]; const float d = (p.ankle[0][0] - p.ankle[1][0]) * x + (p.ankle[0][2] - p.ankle[1][2]) * z, at = 2 * kPi * float(k) / float(kKeys); a += d * std::cos(at); b += d * std::sin(at); }
        g.lead = std::atan2(b, a) / (2 * kPi); g.ok = true; }
}

// The rhythm of the feet that the engine moves: how far the left foot is ahead of the right one along the way swings once a round. Followed as a
// swing of that speed (its value and a quarter round later), so one late picture or a jump does not matter; `phase` then goes on by its
// own, always forward, and is drawn to it.
// Below a walk the engine plays the same long step in slow motion (0.54 m/s: a round of 2.1 m in 3.9 s): there the drawn walk has the short steps of a slow
// one and a rhythm of its own.
inline float RoundS(float speed) { return std::fmax(0.95f, (0.75f + 0.55f * speed) / std::fmax(speed, 0.2f)) - 0.18f * cl::Ease((speed - 2.4f) / 1.2f); }
inline float Locked(float speed) { return cl::Ease((speed - 0.9f) / 0.4f); }         // of the first-person clips: measured, rhythm.py
struct Rhythm {
    float x1 = 0, x2 = 0, mean = 0, phase = 0, rate = 1, own = 1, seen = 0, last = 0, slope = 0; uint32_t rounds = 0;      // phase 0: the left foot farthest ahead
    void Step(float dt, float apart, float speed, bool jump) {
        const float usual = 1 / RoundS(speed), base = own * usual, turn = 2 * kPi * usual * dt, c = std::cos(turn), s = std::sin(turn), a = x1 * c - x2 * s, b = x1 * s + x2 * c, off = apart - a - mean, g = 1 - std::exp(-dt / 0.14f);
        slope = Toward(slope, (apart - last) / dt, dt, 0.05f); last = apart;
        // It sets off: which foot goes ahead says where in the round it is, long before a swing is seen.
        if (jump) { x1 = apart; x2 = -slope / (2 * kPi * usual); mean = 0; own = 1; rate = base; if (std::hypot(x1, x2) > 0.08f) phase = std::atan2(x2, x1) / (2 * kPi); phase -= std::floor(phase); seen = phase; return; }
        x1 = a + off * g; x2 = b; mean += off * (1 - std::exp(-dt / 0.6f));
        const float size = std::hypot(x1, x2); float step = base * dt;
        const float lock = Locked(speed); if (lock <= 0) own = 1;
        if (size > 0.10f && lock > 0) { const float at = std::atan2(x2, x1) / (2 * kPi); float d = at - phase; d -= std::round(d);
            // Its rounds are shorter or longer than thought: by how fast the swing goes round, not by how late it is, or the one would feed the other.
            float went = at - seen; went -= std::round(went); own = Toward(own, cp::Clamp(went / dt / usual, 0.6f, 1.5f), dt, 0.35f);
            step += lock * cp::Clamp(d * (1 - std::exp(-dt / 0.20f)), -0.35f * step, 0.5f * step); }
        phase += step; if (phase >= 1) { phase -= 1; ++rounds; } else if (phase < 0) phase += 1; rate = Toward(rate, step / dt, dt, 0.10f); seen = std::atan2(x2, x1) / (2 * kPi);
    }
};

// Which clips, by speed and direction; the sum is 1.
struct Weights { float of[cb::GaitCount][2]{}; };
inline void Pick(float speed, float dir, Weights& out) {
    out = {}; const float to = std::fabs(dir) * 4 / kPi; const unsigned side = dir < 0 ? 1 : 0;       // 0 ahead .. 4 back, in eighths of a round
    const auto add = [&](cb::GaitId g, float w) {      // the clips are recorded to the right, but for the ones back and to the left
        const bool middle = g == cb::Walk || g == cb::Fast || g == cb::Jog || g == cb::Sprint || g == cb::WalkBack || g == cb::JogBack, left = g == cb::FastBackSide || g == cb::JogBackSide;
        out.of[g][middle ? 0 : left ? 1 - side : side] += w; };
    const float a = 1 - Ease((speed - 1.25f) / 0.85f), c = Ease((speed - 2.6f) / 1.0f), b = 1 - a - c, run = Ease((speed - 3.3f) / 0.9f) * 0.40f * (1 - Ease(to));       // the sprint is one of 6 m/s, bent far ahead: hers is 4.2
    const float half = cp::Clamp(to / 2, 0, 2); if (half < 1) { add(cb::Walk, a * (1 - half)); add(cb::WalkSide, a * half); } else { add(cb::WalkSide, a * (2 - half)); add(cb::WalkBack, a * (half - 1)); }
    const unsigned i = to < 3 ? unsigned(to) : 3; const float w = cp::Clamp(to - float(i), 0, 1);
    static constexpr cb::GaitId fast[5] = {cb::Fast, cb::FastSideAhead, cb::FastSide, cb::FastBackSide, cb::WalkBack}, jog[5] = {cb::Jog, cb::JogSideAhead, cb::JogSide, cb::JogBackSide, cb::JogBack};
    for (unsigned k = 0; k < 2; ++k) { const float share = k ? w : 1 - w; const unsigned at = i + k; if (!(share > 0)) continue;
        if (at == 4) { add(cb::WalkBack, b * share * 0.5f); add(cb::JogBack, b * share * 0.5f); } else add(fast[at], b * share);      // no fast walk backwards in the game
        add(jog[at], c * share * (1 - run)); if (run > 0) add(cb::Sprint, c * share * run); }
}

struct State {
    float at[2]{}, v[2]{}, speed = 0, pace = 0, dir = 0, weight = 0, arms = 0, reach = 1; bool known = false; Weights mix; Rhythm rhythm; cb::Ramp on, empty; float since = 0;
    // Once a frame. feet: the engine's, model space, left x y z, right x y z. allowed: nothing else has the body. free: nothing in the hands.
    void Step(float dt, float x, float z, float yaw, const float feet[6], bool allowed, bool free) {
        if (!known || !(dt > 0)) { if (!known) { *this = {}; empty.at = free ? 1.f : 0.f; } known = true; at[0] = x; at[1] = z; return; }
        const float d[2] = {x - at[0], z - at[1]}; const bool placed = cl::Feet::Placed(at, x, z, dt); at[0] = x; at[1] = z; if (dt > 0.25f) dt = 0.25f;
        if (!placed) for (unsigned k = 0; k < 2; ++k) v[k] = Toward(v[k], d[k] / dt, dt, 0.07f);        // put somewhere, not walked: it goes on as it went
        speed = std::hypot(v[0], v[1]); const float c = std::cos(yaw), n = std::sin(yaw), side = v[0] * c - v[1] * n, ahead = v[0] * n + v[1] * c;
        const bool goes = allowed && speed > (on.at > 0 ? 0.25f : 0.45f), begins = goes && !(on.at > 0); if (speed > 0.2f) dir = std::atan2(side, ahead);
        const float s = std::sin(dir), o = std::cos(dir), apart = (feet[0] - feet[3]) * s + (feet[2] - feet[5]) * o; since = goes ? since + dt : 0;
        rhythm.Step(dt, apart, speed, begins || (goes && since < 0.20f));
        pace = begins ? speed : Toward(pace, speed, dt, 0.18f);       // the speed over the link goes up and down a little: not the kind of step with it
        Weights want; Pick(pace, dir, want); const float k = begins ? 1 : 1 - std::exp(-dt / 0.10f); for (unsigned g = 0; g < cb::GaitCount; ++g) for (unsigned m = 0; m < 2; ++m) mix.of[g][m] += (want.of[g][m] - mix.of[g][m]) * k;
        weight = on.Step(goes, dt, 0.22f, 0.22f); arms = empty.Step(free, dt, 0.30f, 0.20f);
    }
};

// The picture of this moment on the drawn skeleton. `now`: the partner as drawn before; out may be now.
inline bool Draw(const cb::Rig& r, const Set& set, const State& st, const Trs* now, Trs* out, float* scale = nullptr) {
    if (!(st.weight > 0)) return false; struct One { const Gait* g; float w; const Picture *a, *b; float f; }; One part[2 * cb::GaitCount]; unsigned n = 0; float sum = 0, stride = 0;
    for (unsigned g = 0; g < cb::GaitCount; ++g) for (unsigned m = 0; m < 2; ++m) { const auto& x = set.gaits[g][m]; const float w = st.mix.of[g][m]; if (w < 0.01f || !x.ok) continue;
        float t = st.rhythm.phase + x.lead - kLate * Ease((st.speed - 1) / 2); t = (t - std::floor(t)) * float(kKeys); unsigned i = unsigned(t); const float f = t - float(i); i %= kKeys; part[n++] = {&x, w, &x.keys[i], &x.keys[(i + 1) % kKeys], f}; sum += w; stride += w * x.stride; }
    if (!n || sum < 0.5f) return false; for (unsigned k = 0; k < n; ++k) part[k].w /= sum; stride /= sum;
    static thread_local Trs body[bones::MaxBones], held[bones::MaxBones], whole[bones::MaxBones];
    float hips[3]{}, ankle[2][3]{}, foot[2][4]{};
    const auto gather = [](float* to, const float* q, float w) { float dot = 0; for (unsigned j = 0; j < 4; ++j) dot += to[j] * q[j]; if (dot < 0) w = -w; for (unsigned j = 0; j < 4; ++j) to[j] += q[j] * w; };
    const auto unit = [](float* q) { float l = 0; for (unsigned j = 0; j < 4; ++j) l += q[j] * q[j]; l = std::sqrt(l); for (unsigned j = 0; j < 4; ++j) q[j] = l > 1e-5f ? q[j] / l : (j == 3 ? 1.f : 0.f); };
    for (unsigned k = 0; k < n; ++k) for (unsigned e = 0; e < 2; ++e) { const auto& p = e ? *part[k].b : *part[k].a; const float w = part[k].w * (e ? part[k].f : 1 - part[k].f);
        for (unsigned j = 0; j < 3; ++j) { hips[j] += p.hips[j] * w; for (unsigned s = 0; s < 2; ++s) ankle[s][j] += p.ankle[s][j] * w; } for (unsigned s = 0; s < 2; ++s) gather(foot[s], p.foot[s], w); }
    for (auto& q : foot) unit(q);
    for (unsigned i = 0; i < r.count; ++i) { Trs l = cb::LocalOf(r, now, i);
        if (set.has[i]) { float q[4]{}; for (unsigned k = 0; k < n; ++k) for (unsigned e = 0; e < 2; ++e) gather(q, &(e ? part[k].b : part[k].a)->turn[size_t(i) * 4], part[k].w * (e ? part[k].f : 1 - part[k].f)); unit(q); std::memcpy(l.q, q, 16); if (r.parents[i] >= 0) for (unsigned j = 0; j < 3; ++j) l.t[j] = r.reference[i].t[j]; }
        const int p = r.parents[i]; if (p >= 0 && !bones::Valid(l)) l = r.reference[i];
        body[i] = p >= 0 ? bones::Compose(body[p], l) : l; if (int(i) == r.low.hips) for (unsigned j = 0; j < 3; ++j) body[i].t[j] = hips[j]; }
    // Bent ahead no more than somebody of her speed: the runs are faster ones.
    { const auto &n_ = body[r.low.neck].t, &h = body[r.low.hips].t; const float lean = std::atan2(n_[2] - h[2], n_[1] - h[1]), over = lean - kBend; if (over > 0) { float q[4]; cp::AxisQuat(0, -over * 0.75f, q); cp::Turn(body, r.count, r.parents, r.low.spine, q); } }
    // It looks where it looked: the head of a runner stays level, its neck takes half of that.
    { float undo[4], by[4], none[4] = {0, 0, 0, 1}, half[4]; cp::Inverse(body[r.low.head].q, undo); bones::Mul(now[r.low.head].q, undo, by); cp::Blend(none, by, 0.35f, half); cp::Turn(body, r.count, r.parents, r.low.neck, half);
      cp::Inverse(body[r.low.head].q, undo); bones::Mul(now[r.low.head].q, undo, by); cp::Blend(none, by, 0.65f, half); cp::Turn(body, r.count, r.parents, r.low.head, half); }
    // With something in the hands: trunk, arms and look as they were, carried by the hips.
    const float arms = st.arms; const Trs* use = body;
    if (arms < 1) { bool above[bones::MaxBones]{}; above[r.low.spine] = true; float by[3]; for (unsigned j = 0; j < 3; ++j) by[j] = body[r.low.spine].t[j] - now[r.low.spine].t[j];
        for (unsigned i = 0; i < r.count; ++i) { const int p = r.parents[i]; above[i] = above[i] || (p >= 0 && above[p]); held[i] = above[i] ? now[i] : body[i]; if (above[i]) for (unsigned j = 0; j < 3; ++j) held[i].t[j] += by[j]; }
        if (arms > 0) { cb::Mix(r, held, body, arms, whole); use = whole; } else use = held; }
    if (use != whole) std::memcpy(whole, use, r.count * sizeof(Trs));
    // The step as long as the way: along the way only, about the hips' line. A short one lifts the foot less. Never a split: a copy that catches up for
    // a moment slides a little instead.
    const float rate = std::fmax(st.rhythm.rate, 0.2f), f = cp::Clamp((st.speed + st.pace) * 0.5f / (stride * rate), 0.15f, 1.22f), s = std::sin(st.dir), c = std::cos(st.dir); if (scale) *scale = f; float lack = 0;
    for (unsigned k = 0; k < 2; ++k) { auto& a = ankle[k]; const float along = a[0] * s + a[2] * c; a[0] += s * along * (f - 1); a[2] += c * along * (f - 1); a[1] = cp::kAnkleM - 0.021f + (a[1] - cp::kAnkleM + 0.021f) * std::fmin(1.f, 0.35f + 0.65f * f);
        const auto& h = whole[r.limbs.thigh[k]].t; const float most = (cb::Apart(whole[r.limbs.thigh[k]], whole[r.limbs.calf[k]]) + cb::Apart(whole[r.limbs.calf[k]], whole[r.low.foot[k]])) * 0.9985f, x = a[0] - h[0], z = a[2] - h[2], high = std::sqrt(cp::Clamp(most * most - x * x - z * z, 0, 9));
        lack = std::fmax(lack, h[1] - a[1] - high); }
    if (lack > 0) cb::Move(r, whole, 0, -std::fmin(lack, 0.12f), 0);
    for (unsigned k = 0; k < 2; ++k) { const cp::Arm leg{r.limbs.thigh[k], r.limbs.thigh[k], r.limbs.calf[k], r.low.foot[k], -1}; const auto &h = whole[leg.arm].t, &n_ = whole[leg.fore].t, &a = whole[leg.hand].t;
        // The knee on the side the clip has it, a little more ahead: a straight leg has no side of its own.
        float bend[3]; for (unsigned j = 0; j < 3; ++j) bend[j] = n_[j] - (h[j] + a[j]) * 0.5f; bend[2] += 0.03f; const float size = std::fmax(cp::Length(bend), 1e-4f), knee[3] = {(h[0] + ankle[k][0]) * 0.5f + bend[0] / size * 0.4f, (h[1] + ankle[k][1]) * 0.5f + bend[1] / size * 0.4f, (h[2] + ankle[k][2]) * 0.5f + bend[2] / size * 0.4f};
        cp::Solve(whole, r.count, r.parents, leg, ankle[k], knee, foot[k]); }
    cb::Mix(r, now, whole, st.weight, out); return true;
}
}  // namespace aimp::copy_gait
