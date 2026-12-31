#pragma once
#include "game/copy_work.h"

// An animation that is no body on the partner ([spawn] remote_device_steps, name `suit`). What a player does in the space suit (the levers and the dials of the
// Torrens' dish, putting the suit on) is made for the suit's own skeleton. The partner has no suit: on its skeleton the thigh is 20 to 39 cm long instead of 46, the head
// 25 cm over the hips and the whole of it hangs 1.6 m over the floor (tape). A thigh of another length than on the standing body is the
// sign: every other animation leaves it alone to the millimetre (15 tapes). For as long as that lasts the partner stands as it stood before. Where: under its owner's
// eye, the way the owner faces (these clips have their root at the device's own mark, up to a metre before the user or turned round); its hands go where its
// owner's are (TraversalCue::hands). Feet, knees and hips are then copy_work.h's, in the space of the place it stands at.
// Poses: model space, metres, y up from the root, z the way it faces. Sides: 0 left, 1 right.
namespace aimp::copy_standin {
namespace cb = copy_body; namespace cp = copy_pose; namespace cl = copy_life; namespace cw = copy_work;
using bones::Trs;
constexpr float kOffM = 0.010f, kInS = 0.30f, kOutS = 0.35f, kHandS = 0.09f, kEyeAheadM = 0.10f, kPi = 3.14159265f;

// A place on the floor and a way to face. As a matrix: rows are the axes, as body+400.
struct Place { float at[3]{}, yaw = 0;
    void Matrix(float m[16]) const { const float c = std::cos(yaw), n = std::sin(yaw); const float v[16] = {c, 0, -n, 0, 0, 1, 0, 0, n, 0, c, 0, at[0], at[1], at[2], 1}; std::memcpy(m, v, sizeof(v)); }
    static Place Of(const float m[16]) { Place p; for (unsigned j = 0; j < 3; ++j) p.at[j] = m[12 + j]; p.yaw = std::atan2(m[8], m[10]); return p; } };
// Where the owner of that eye stands: under it and a little behind, facing with its root or against it when the look says so (a look about stays a look).
inline Place Under(const Place& root, const float eye[3], const float look[3]) {
    Place p = root; const float level = std::hypot(look[0], look[2]); if (!(level > 0.05f) || !std::isfinite(eye[0] + eye[2] + level) || std::hypot(eye[0], eye[2]) > 1.6f) return p;
    const float looks = std::atan2(look[0], look[2]), off = cl::Wrap(looks - root.yaw); p.yaw = std::fabs(off) < 0.9f ? root.yaw : std::fabs(off) > kPi - 0.9f ? root.yaw + kPi : looks;
    p.at[0] = root.at[0] + eye[0] - kEyeAheadM * std::sin(p.yaw); p.at[2] = root.at[2] + eye[2] - kEyeAheadM * std::cos(p.yaw); return p; }
// A pose of one place seen from another.
inline void Between(const Place& from, const Place& to, unsigned count, Trs* pose) {
    float a[16], b[16], turn[4]; from.Matrix(a); to.Matrix(b); cp::AxisQuat(1, from.yaw - to.yaw, turn);
    for (unsigned i = 0; i < count; ++i) { float w[3], q[4]; cw::ToWorld(a, pose[i].t, w); cw::ToModel(b, w, pose[i].t); bones::Mul(turn, pose[i].q, q); for (unsigned j = 0; j < 4; ++j) pose[i].q[j] = q[j]; } }

struct Stand {
    bool has = false, based = false, on = false; float thigh = 0, calf = 0, t = 0, back = 0, idle = 0, sunk = 0, work[2]{}, goal[2][3]{}; bool set[2]{}; uint32_t times = 0; Place place, lastAt; Trs base[bones::MaxBones], last[bones::MaxBones], from[bones::MaxBones];
    void Reset() { has = based = on = false; thigh = calf = t = back = idle = 0; for (unsigned s = 0; s < 2; ++s) { work[s] = 0; set[s] = false; } }
    static float Thigh(const cb::Rig& r, const Trs* p) { return cb::Apart(p[r.limbs.thigh[1]], p[r.limbs.calf[1]]); }
    static float Calf(const cb::Rig& r, const Trs* p) { return cb::Apart(p[r.limbs.calf[1]], p[r.low.foot[1]]); }
    // Of the clip's own pose, before anything is done to it. runs: an authored animation has the partner; without one its lengths are learned.
    bool Whole(const cb::Rig& r, const Trs* p, bool runs) {
        const float a = Thigh(r, p), b = Calf(r, p); if (!bones::Valid(p[r.low.hips]) || !std::isfinite(a + b)) return false;
        if (!runs && !on && a > 0.3f && a < 0.65f && b > 0.3f && b < 0.65f) { thigh = a; calf = b; has = true; } return !has || (std::fabs(a - thigh) < kOffM && std::fabs(b - calf) < kOffM); }
    // Upright with both feet under it: how it stands while an animation cannot say it.
    static bool Stands(const cb::Rig& r, const Trs* p) { const auto &a = p[r.low.foot[0]].t, &b = p[r.low.foot[1]].t; return p[r.low.hips].t[1] > 0.86f && std::fabs(a[1] - b[1]) < 0.03f && std::hypot(a[0] - b[0], a[2] - b[2]) < 0.30f && std::fabs(p[r.low.hips].t[0] - (a[0] + b[0]) * 0.5f) < 0.08f; }

    // Once per drawn frame. runs: the animation goes on (its root is at the device's mark till then). pose: as it would be drawn; root: where; wants: where its owner stands; rests: free, upright, nothing in its hands; hands: its owner's, from `theirs` (its root), or null.
    void Step(const cb::Rig& r, const Trs* pose, bool whole, bool runs, bool rests, const Place& root, const Place& wants, const Place& theirs, const float* hands, float dt) {
        dt = cp::Clamp(dt, 0, 0.1f); const size_t bytes = r.count * sizeof(Trs);
        if (!on) {
            if (!has) return; if (whole) { std::memcpy(last, pose, bytes); lastAt = root; if (!runs && rests && Stands(r, pose)) { based = true; std::memcpy(base, pose, bytes); } return; }
            if (!(lastAt.at[0] || lastAt.at[2])) return;
            on = true; ++times; t = back = idle = sunk = 0; std::memcpy(from, last, bytes); place = std::hypot(lastAt.at[0] - root.at[0], lastAt.at[2] - root.at[2]) < 1.5f ? lastAt : root; for (unsigned s = 0; s < 2; ++s) { work[s] = 0; set[s] = false; } }
        t += dt; back = whole && !runs ? back + dt : 0; idle = runs ? 0 : idle + dt;
        // Over: once its own body is back beside its owner (it comes from the mark in one jump) it goes there, and only there it is let go.
        const bool home = back > 0 && ((std::hypot(root.at[0] - theirs.at[0], root.at[2] - theirs.at[2]) < 0.6f && std::fabs(cl::Wrap(root.yaw - theirs.yaw)) < 0.6f) || back > 0.8f);
        const float apart = std::hypot(root.at[0] - place.at[0], root.at[2] - place.at[2]) + 0.3f * std::fabs(cl::Wrap(root.yaw - place.yaw)); if ((home && back > kOutS && apart < 0.02f && (std::fabs(root.at[1] - place.at[1]) < 0.02f || back > 2.5f)) || idle > 3) { on = false; std::memcpy(last, pose, bytes); lastAt = root; return; }
        sunk = std::fabs(root.at[1] - place.at[1]) < 0.12f ? 0 : sunk + dt; const bool level = !(sunk > 0) || sunk > 1;
        // It goes to its place as a person takes a step, and for the way out to where its own body has come up again.
        const Place& to = home ? root : back > 0 ? place : wants; const float slow = home ? 0.10f : 0.16f;
        // Its height stays: let go by the animation its own root falls half a metre through the floor and comes up again within 0.4 s (the levers of the dish).
        for (unsigned j = 0; j < 3; ++j) if (j != 1 || level) place.at[j] = cl::Toward(place.at[j], to.at[j], dt, j == 1 ? 0.10f : slow); place.yaw += cl::Wrap(to.yaw - place.yaw) * (1 - std::exp(-dt / slow));
        // A hand of its owner's that is before its shoulder is at something; one below or behind the picture hangs.
        const Trs* stands = based ? base : from; float a[16], b[16]; theirs.Matrix(a); place.Matrix(b);
        for (unsigned s = 0; s < 2; ++s) { float g[3]{}; if (hands) { float w[3]; cw::ToWorld(a, hands + 3 * s, w); cw::ToModel(b, w, g); } const float* shoulder = stands[r.arms[s].arm].t; const bool at = hands && runs && !(back > 0) && t > 0.15f && g[2] - shoulder[2] > (set[s] && work[s] > 0 ? 0.14f : 0.24f) && g[1] > 0.35f && g[1] < 2.1f && std::fabs(g[0]) < 0.9f && g[2] < 1.1f;
            if (at) for (unsigned j = 0; j < 3; ++j) goal[s][j] = set[s] ? cl::Toward(goal[s][j], g[j], dt, kHandS) : g[j]; set[s] = at || (set[s] && work[s] > 0); work[s] = cp::Clamp(work[s] + (at ? dt / 0.35f : -dt / 0.30f), 0, 1); } }

    // The pose of now, at `place`. `out` holds the pose as it would be drawn; on the way out it is taken over here, not where its root is. whole: a hand may be farther than its arm reaches; copy_work.h brings the body after it.
    void Make(const cb::Rig& r, Trs* out, bool whole) const {
        if (!on) return; static thread_local Trs clip[bones::MaxBones]; const float ends = cl::Ease(cp::Clamp(back / (kOutS * 0.9f), 0, 1)); if (ends > 0) { std::memcpy(clip, out, r.count * sizeof(Trs)); }
        const float k = based ? cl::Ease(cp::Clamp(t / kInS, 0, 1)) : 0; const Trs* to = based ? base : from;
        for (unsigned i = 0; i < r.count; ++i) { out[i] = from[i]; for (unsigned j = 0; j < 3; ++j) out[i].t[j] += (to[i].t[j] - from[i].t[j]) * k; cp::Blend(from[i].q, to[i].q, k, out[i].q); }
        for (unsigned s = 0; s < 2; ++s) { const float w = cl::Ease(work[s]); if (!(w > 0)) continue; const auto& a = r.arms[s]; const float one = s ? 1.f : -1.f; const Trs hand = out[a.hand]; float at[3], turn[4], grip[4]; for (unsigned j = 0; j < 3; ++j) at[j] = hand.t[j] + (goal[s][j] - hand.t[j]) * w; at[2] += 0.08f * std::sin(cl::kPi * w);
            const float finger[3] = {-one * 0.12f, -0.12f, 1}, palm[3] = {-one * 0.25f, -1, 0}; cw::Worker::Turned(s, finger, palm, grip); cp::Blend(hand.q, grip, w, turn); const auto& t_ = out[a.arm].t; const float elbow[3] = {t_[0] + one * 0.17f, t_[1] - 0.35f, t_[2] + 0.02f};
            cp::Solve(out, r.count, r.parents, a, at, elbow, turn);
            if (whole) { float by[3]; for (unsigned j = 0; j < 3; ++j) by[j] = at[j] - out[a.hand].t[j]; bool below[bones::MaxBones]{}; for (unsigned i = unsigned(a.hand); i < r.count; ++i) { const int p = r.parents[i]; below[i] = int(i) == a.hand || (p >= 0 && below[p]); if (below[i]) for (unsigned j = 0; j < 3; ++j) out[i].t[j] += by[j]; } } }
        if (ends > 0) for (unsigned i = 0; i < r.count; ++i) { for (unsigned j = 0; j < 3; ++j) out[i].t[j] += (clip[i].t[j] - out[i].t[j]) * ends; cp::Blend(out[i].q, clip[i].q, ends, out[i].q); } }
};
}  // namespace aimp::copy_standin
