#pragma once
#include "net/bone_pose.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

// The ragdoll pose of a character at high frame rates (the Alien's skeleton exploded).
//
// Retail AI.exe dde66521..., RVAs. A character with a ragdoll (animator+324: the ragdoll object) has two hkaPose:
//   * the animation pose, animator+24C (channel 7). 2A1EF0/2A4F10 work it out, for a character that is far or not in the picture only every 1/20, 1/15 or 1/10 s
//     (2893F0: level +CFC, "this frame" +D00);
//   * the ragdoll pose, ragdoll+C, which lives on from frame to frame.
// The pose worker 2A5040 runs on every frame, and its first step 29CAC0 maps the animation pose into the ragdoll pose (299860 -> 7BCD20, which keeps the bone
// lengths that pose has) and the result back into the animation pose (+3CC bit 20). On a frame without an evaluation the output of the last round is so the input
// of the next, and every round multiplies the error in the length of the quaternions: 4 rounds at 60 frames a second are harmless; at 200 there are 14, and an
// error of 1e-6, ordinary rounding, becomes infinite between two evaluations. The ragdoll pose keeps what it got for ever, and 299950 drives the bodies there.
//
// Repair (Hold): a frame without an evaluation begins with the pose of the last evaluation again.
// Guard (Heal): before the bodies are driven, a bone of the ragdoll pose whose length is not the skeleton's, or that is no number, gets the skeleton's own; the
// engine's own "set the bodies on the pose" (ragdoll+144, 293060) brings bodies back that already lie far away.
namespace aimp {
namespace ragdoll_pose {
using bones::Trs;
constexpr uint32_t LocalDirty = 1, ModelDirty = 2;      // hkaPose flags, one word a bone
struct Pose { unsigned count = 0; Trs* local = nullptr; Trs* model = nullptr; uint32_t* flags = nullptr; uint8_t* sync = nullptr; };   // sync[0]: model, [1]: local, 1 = up to date

// One character's animation pose as its last evaluation left it, and as the last round left it. An evaluation writes the LOCAL pose and only marks the model
// pose as out of date: both spaces and the marks are compared, or a new pose would be taken for the old one and the character would stand still.
struct Hold {
    struct Copy { Trs local[bones::MaxBones], model[bones::MaxBones]; uint32_t flags[bones::MaxBones]{}; uint8_t sync[2]{};
        void Take(const Pose& p) { const size_t n = p.count * sizeof(Trs); std::memcpy(local, p.local, n); std::memcpy(model, p.model, n); std::memcpy(flags, p.flags, p.count * 4); std::memcpy(sync, p.sync, 2); }
        void Give(const Pose& p) const { const size_t n = p.count * sizeof(Trs); std::memcpy(p.local, local, n); std::memcpy(p.model, model, n); std::memcpy(p.flags, flags, p.count * 4); std::memcpy(p.sync, sync, 2); }
        bool Same(const Pose& p) const { const size_t n = p.count * sizeof(Trs); return !std::memcmp(p.sync, sync, 2) && !std::memcmp(p.flags, flags, p.count * 4) && !std::memcmp(p.local, local, n) && !std::memcmp(p.model, model, n); }
    };
    bool valid = false; unsigned count = 0, rounds = 0, evaluated = 0; Copy fresh, left;
    void Forget() { valid = false; }
    // Before the worker's round. True: nobody has worked the pose out since the last round, and it was put back (`write`) to what the evaluation gave.
    bool Before(const Pose& p, bool write) {
        if (valid && count == p.count && left.Same(p)) { ++rounds; if (write) fresh.Give(p); return write; }
        count = p.count; rounds = 0; ++evaluated; fresh.Take(p); return false;
    }
    void After(const Pose& p) { valid = p.count == count; if (valid) left.Take(p); }
};

inline float Length(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
inline bool Finite(const float* v, unsigned n) { for (unsigned i = 0; i < n; ++i) if (!std::isfinite(v[i])) return false; return true; }
constexpr float kOff = 0.01f, kOffM = 0.001f;           // a length further off than this is set right without a word: rounding, over minutes
constexpr float kBroken = 0.5f, kBrokenM = 0.05f;       // further off than this is a broken skeleton
constexpr float kNorm = 0.001f;
struct Healed { unsigned set = 0, broken = 0; int bone = -1; float length = 0, want = 0; };
// `simulated(i)`: physics moves bone i's body and says where the bone is; it is left alone while it is a number.
template <class Simulated> Healed Heal(const Pose& p, const int16_t* parents, const Trs* reference, Simulated simulated) {
    Healed out; bool moved[bones::MaxBones]{};
    for (unsigned i = 0; i < p.count; ++i) {
        const int parent = parents[i]; const bool under = parent >= 0 && moved[parent];
        auto& b = p.local[i]; const auto& r = reference[i];
        const bool number = Finite(b.t, 3) && Finite(b.q, 4) && Finite(b.s, 3);
        if (number && simulated(i)) { if (under) { p.flags[i] |= LocalDirty; p.sync[1] = 0; } continue; }
        const float want = Length(r.t), length = number ? Length(b.t) : 0, off = std::fabs(length - want);
        const float norm = number ? b.q[0] * b.q[0] + b.q[1] * b.q[1] + b.q[2] * b.q[2] + b.q[3] * b.q[3] : 0;
        const bool wrong = !number || (parent >= 0 && !(off <= want * kOff + kOffM)) || !(std::fabs(norm - 1) <= kNorm);
        if (wrong) {
            ++out.set;
            const bool broken = !number || (parent >= 0 && !(off <= want * kBroken + kBrokenM));
            if (broken) { ++out.broken; if (out.bone < 0) { out.bone = int(i); out.length = number ? length : NAN; out.want = want; } }
            if (parent >= 0 || !number) std::memcpy(b.t, r.t, sizeof(b.t));
            if (!Finite(b.s, 3)) std::memcpy(b.s, r.s, sizeof(b.s));
            if (number && norm > .25f && norm < 4) { const float k = 1 / std::sqrt(norm); for (float& q : b.q) q *= k; }
            else std::memcpy(b.q, r.q, sizeof(b.q));
        }
        if (wrong || under) { moved[i] = true; p.flags[i] = (p.flags[i] & ~LocalDirty) | ModelDirty; p.sync[0] = 0; }
    }
    return out;
}
// Where a body belongs near: farther than this from its character it is set on the pose anew (the Alien with its tail reaches 5.5 m).
constexpr float kFarM = 15;
}
bool RagdollPoseInstall();
void RagdollPoseSetOn(bool on);                          // [spawn] steady_ragdolls
void RagdollPoseBefore(uintptr_t animator);              // around 2A5040, on the engine's worker (clone_pose.cpp AnimationPhase)
void RagdollPoseAfter(uintptr_t animator);
std::string RagdollPoseJson();                           // status.json "ragdolls"
const char* RagdollPoseTwinCommand(const std::string& command);   // twin-ragdoll-steady:<0|1>, twin-ragdoll-break:<kind>
}
