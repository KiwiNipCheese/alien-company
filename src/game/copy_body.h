#pragma once
#include "game/copy_pose.h"
#include "game/havok_clip.h"

// The partner's whole body while its owner uses a device, climbs into a vent, crawls or searches a cupboard ([spawn] remote_device_body).
// The animation its owner is given is a first-person one: made for arms under a camera. Seen from outside the body is a post with its
// legs together, goes through the floor where the camera goes down (keyboard 12 cm, vent 43 cm, the lever behind a cut panel 39 cm), and the arm
// that does nothing stands out to the side. The game has clips for whole bodies: two of the player's own (into a vent, out of a floor
// vent: the same recordings, FEMALE instead of FEMALEFP) and those of its people at consoles, boxes and in vents.
// Nothing native plays them. They are read from the game's own file (body_clips.h) and used for the drawn pose alone; the first-person
// animation runs on as ever, and with it the time, the place, the events and the tool. Hands that work stay where they were drawn.
// Model space, metres: x lateral, y up, z forward.
namespace aimp::copy_body {
namespace hc = havok_clip; namespace cp = copy_pose;
using bones::Trs;

enum class Mode : uint8_t { None, Stance, Console, Climb, Rungs, Floor, Press };      // Press: buttons and the hacking device. The owner's own posture looks better there than any of these
                                                                                              // clips (films): only floor and steps (remote_device_feet)
enum ClipId : uint8_t { Upright, Low, VentIn, VentInView, VentOut, VentOutView, Crawl, Kneel, Table, Counter, Wall, RungsUp, RungsDown, Still, VentLeave, ClipCount };       // Still: copy_life.h
// The gaits (copy_gait.h): all MALE, all in one resident file. Side: to the right; SideAhead: 45 degrees ahead and right; BackSide: 45 degrees back and left.
enum GaitId : uint8_t { Walk, Fast, Jog, Sprint, WalkSide, FastSide, JogSide, FastSideAhead, JogSideAhead, FastBackSide, JogBackSide, WalkBack, JogBack, GaitCount };
enum SkeletonId : uint8_t { Male, Female, View, SkeletonCount };

// What an authored animation of the owner becomes. `length`: of the first-person clip, seconds; another one under that name is left alone.
// Floor: no person does this in the game's clips; the body stays the first-person one, but its feet come out of the floor (length 0: any).
// `until`: from here on the body goes back to its own (0: at the end); `out`: in this many seconds.
struct Use { uint32_t leaf; Mode mode; float length; ClipId body, view; float until = 0, out = 0.35f; bool stoops = true; float in = 0.30f; };      // stoops: bends for hands below the chest
// CMD_PlayAnimation leaves (exports of all 17 session levels; the same id in every level).
constexpr float kKeycardS = 2.4667f, kPushS = 1.2333f, kLiftS = 1.5333f, kKeyboardS = 3.4f, kVentInS = 2.2667f, kVentOutS = 2.8f;
constexpr Use kUses[] = {
    {0x49F62ECFu, Mode::Stance, kKeycardS, Upright, Upright, 2.25f, 0.45f, false, 0.40f}, {0x8F8ED13Du, Mode::Stance, kKeycardS, Upright, Upright, 2.25f, 0.45f, false, 0.40f},                             // save terminal, keycard lock
    {0xABCDC492u, Mode::Press, kPushS, Upright, Upright}, {0x8901FDD6u, Mode::Press, kPushS, Upright, Upright}, {0x9694368Eu, Mode::Press, kPushS, Upright, Upright},   // TinyButton, PushButton_A, _B
    {0x3E602E3Au, Mode::Press, kPushS, Upright, Upright}, {0x689F1A99u, Mode::Press, kPushS, Upright, Upright}, {0x7A8EB876u, Mode::Press, kPushS, Upright, Upright},   // Suicide_Barriers, Wall_Generator (2)
    {0x7F77A08Cu, Mode::Press, kPushS, Upright, Upright}, {0x32105ABCu, Mode::Press, kPushS, Upright, Upright}, {0x9A32C52Au, Mode::Press, kPushS, Upright, Upright},   // Wall_B_Generator, Power_Generator_Control, Power_InteractionHousing
    {0x641B4253u, Mode::Press, kLiftS, Upright, Upright}, {0xA7DC79E7u, Mode::Press, kLiftS, Upright, Upright},                                   // LiftNumbers
    {0xF2A8E245u, Mode::Press, kLiftS, Upright, Upright}, {0xFAA2B20Eu, Mode::Press, kLiftS, Upright, Upright},                                   // Lift_Buttons
    {0xC5CAB4ACu, Mode::Stance, kKeyboardS, Upright, Upright},                                                                                      // Use_Keyboard
    {0xB4675989u, Mode::Press, 2.1667f, Upright, Upright}, {0xD1714F82u, Mode::Press, 0.2f, Upright, Upright}, {0x73132EE7u, Mode::Press, 0.7f, Upright, Upright},      // KeyPadHacking: intro, Loop, confirm. The device is held before the chest with bent arms: the clip as it is looks right, a stance at a wall does not
    {0x4E8A8BECu, Mode::Press, 1.7f, Upright, Upright}, {0xF5EA1020u, Mode::Press, 1.3f, Upright, Upright}, {0xCD3366D8u, Mode::Press, 3.1667f, Upright, Upright},      // ... twist_2, twist_1, twist_4
    {0x4B986D79u, Mode::Press, 1.3f, Upright, Upright}, {0xAF2CBF6Fu, Mode::Press, 0.9667f, Upright, Upright},                                    // ... twist, out
    {0xC23091D5u, Mode::Console, 1.6667f, Low, Upright, 0, 0.65f, true, 0.75f}, {0x7BDD865Du, Mode::Console, 2.3333f, Low, Upright, 0, 0.65f, true, 0.75f}, {0xD450D3A0u, Mode::Console, 1.3333f, Low, Upright, 0.45f, 0.65f, true, 0.75f},   // Terminal_Interaction: intro, breathe, exit
    {0xBB66ADCCu, Mode::Climb, kVentInS, VentIn, VentInView, 0, 1.0f},                                                                                       // vent_y075
    {0x610F176Au, Mode::Climb, kVentOutS, VentOut, VentOutView}, {0x85A9E025u, Mode::Climb, kVentOutS, VentOut, VentOutView},                         // Door_floor_vent_logic, one per side
    {0x625F95F8u, Mode::Climb, kVentOutS, VentOut, VentOutView}, {0xD2DDDF86u, Mode::Climb, kVentOutS, VentOut, VentOutView},
    {0x49B55D80u, Mode::Rungs, 0.7667f, RungsUp, RungsUp}, {0x7B080F53u, Mode::Rungs, 0.7667f, RungsUp, RungsUp},                                    // PCA_Looping: up_right, FORWARDS_LOOP_B_1
    {0xEE7C3C52u, Mode::Rungs, 0.8167f, RungsDown, RungsDown}, {0x55FE09AEu, Mode::Rungs, 0.8167f, RungsDown, RungsDown},                            // ... BACKWARDS_LOOP_A_1, _B_5
    {0x3D475EB0u, Mode::Rungs, 0.6667f, RungsUp, RungsUp}, {0xC866C5C1u, Mode::Rungs, 0.6667f, RungsUp, RungsUp},                                    // ... idle_left, idle_right
    {0xB6A1470Cu, Mode::Floor, 0, Upright, Upright}, {0x7D3F33C7u, Mode::Floor, 0, Upright, Upright}, {0xDEA3FE2Fu, Mode::Floor, 0, Upright, Upright},   // Grab_and_pull, Lever_2 (2)
    {0xC1480202u, Mode::Floor, 0, Upright, Upright},                                                                                                // Door_Brace
    {0xB6049D5Du, Mode::Floor, 0, Upright, Upright}, {0xB0C7D177u, Mode::Floor, 0, Upright, Upright}, {0x4CA55259u, Mode::Floor, 0, Upright, Upright},   // Cutting: intro, cut, finale
    {0x917763E9u, Mode::Floor, 0, Upright, Upright}, {0xFFE80D97u, Mode::Floor, 0, Upright, Upright},                                                // ... outro, outro_alt
};
inline const Use* UseOf(uint32_t leaf) { for (const auto& u : kUses) if (leaf && u.leaf == leaf) return &u; return nullptr; }
inline bool Fits(const Use& u, float length) { return u.length <= 0 || std::fabs(u.length - length) < 0.12f; }

// The clips as read from the game. Never changed once it is handed out (body_clips.cpp).
struct Library { hc::Clip clips[ClipCount], gaits[GaitCount]; hc::Skeleton skeletons[SkeletonCount]; float crawlFloor = 0; };
constexpr SkeletonId SkeletonOf(ClipId c) { return c == VentIn || c == VentOut ? Female : c == VentInView || c == VentOutView ? View : Male; }
// A clip that could not be read takes only its own devices with it.
inline bool Has(const Library& l, ClipId c) { return l.clips[c].Whole() && l.skeletons[SkeletonOf(c)].count; }
inline bool Has(const Library& l, const Use& u) { return u.mode == Mode::Floor || u.mode == Mode::Press || Has(l, u.body) && Has(l, u.view) && (u.mode != Mode::Stance || Has(l, Low)); }

inline float Smooth(float x, float from, float to) { x = cp::Clamp((x - from) / (to - from), 0, 1); return x * x * (3 - 2 * x); }

// In and out without a jerk: a straight run in time, eased at both ends.
struct Ramp {
    float at = 0;
    float Step(bool on, float dt, float in, float out) { at = cp::Clamp(at + (on ? dt / in : -dt / out), 0, 1); return Weight(); }
    float Weight() const { return at * at * (3 - 2 * at); }
};
constexpr float kInS = 0.30f, kCutS = 0.12f;     // cut: it is grabbed or goes down
// One use of a device. Two of them, so that the next one can come in over the last (from a button straight into a vent): the same kind of
// use goes on as it is (a hacking tool's intro, loop and out), another kind gets the other place.
struct Playing {
    const Use* use = nullptr; float time = 0, weight = 0; uint32_t at = 0; Ramp ramp;
    void Step(bool fresh, bool cut, float dt) {
        const bool on = use && fresh && !cut && !(use->until > 0 && time >= use->until);
        weight = ramp.Step(on, dt, use ? use->in : kInS, cut ? kCutS : use ? use->out : kInS); if (!on && ramp.at <= 0) *this = {}; }
};
struct Uses {
    Playing slot[2]; unsigned now = 0;
    // True: a new use, not the next moment of the running one.
    bool Tell(const Use* use, float time, uint32_t tick, uint32_t freshMs) {
        auto& p = slot[now]; const bool begins = p.use != use || tick - p.at >= freshMs;
        if (p.use && p.use->mode != use->mode) { now ^= 1; slot[now] = {}; }
        auto& q = slot[now]; q.use = use; q.time = time; q.at = tick; return begins; }
    void Step(bool cut, float dt, uint32_t tick, uint32_t freshMs) { for (unsigned i = 0; i < 2; ++i) slot[i].Step(i == now && tick - slot[i].at < freshMs, cut, dt); }
    bool Runs(uint32_t tick, uint32_t freshMs) const { return slot[now].use && tick - slot[now].at < freshMs; }        // not while it fades: he may walk on already
    float Most() const { return std::fmax(slot[0].weight, slot[1].weight); }
};

// How a clip's skeleton lies in the drawn one: same bones by name, and the turn between their rest poses (none for FEMALE on Taylor, up
// to 16 degrees at the ankles for MALE).
constexpr uint32_t kHips = 0x9000B1D7u;
struct Fit {
    bool ok = false; int16_t from[bones::MaxBones]{}; float turn[bones::MaxBones][4]{}; int hips = -1; float scale = 1;
    void Make(const hc::Skeleton& s, unsigned count, const uint32_t* hashes, const int16_t* parents, const Trs* reference) {
        ok = false; hips = -1; if (!s.count || !count || count > bones::MaxBones) return; unsigned shared = 0;
        for (unsigned i = 0; i < count; ++i) {
            from[i] = -1; const int j = s.Bone(hashes[i]), p = parents[i]; if (j < 0 || !bones::Valid(reference[i])) continue;
            const int q = s.parents[j]; if ((p < 0) != (q < 0) || (p >= 0 && (from[p] < 0 || hashes[p] != s.hashes[q]))) continue;    // its whole chain is the same
            float back[4]; cp::Inverse(s.rest[j].q, back); bones::Mul(reference[i].q, back, turn[i]); from[i] = int16_t(j); ++shared;
            if (hashes[i] == kHips) { hips = int(i); const float h = s.rest[j].t[1]; scale = h > 0.1f ? cp::Clamp(reference[i].t[1] / h, 0.8f, 1.25f) : 1; }
        }
        ok = hips >= 0 && shared > 20;
    }
};

struct Rig { unsigned count = 0; const int16_t* parents = nullptr; const Trs* reference = nullptr; cp::Limbs limbs; cp::Low low; cp::Arm arms[2]; };
inline bool Usable(const Rig& r) { return r.count && r.low.Whole(r.limbs) && r.arms[0].Whole() && r.arms[1].Whole(); }

inline Trs LocalOf(const Rig& r, const Trs* pose, unsigned i) {
    const int p = r.parents[i]; if (p < 0) return pose[i];
    if (bones::Valid(pose[i]) && bones::Valid(pose[p])) return bones::Relative(pose[p], pose[i]); return r.reference[i]; }
// The clip's pose on the drawn skeleton. Bones it does not have (face, twists) keep their place under their parent as `now` has it.
inline void PoseOf(const Rig& r, const Fit& fit, const hc::Skeleton& s, const hc::Clip& clip, float time, const Trs* now, Trs* out) {
    static thread_local Trs track[bones::MaxBones], local[bones::MaxBones]; clip.Sample(time, track);
    for (unsigned i = 0; i < s.count; ++i) local[i] = s.rest[i];
    for (unsigned i = 0; i < clip.tracks; ++i) if (clip.bone[i] >= 0 && unsigned(clip.bone[i]) < s.count) local[clip.bone[i]] = track[i];
    for (unsigned i = 0; i < r.count; ++i) { Trs l; const int j = fit.from[i], p = r.parents[i];
        if (j < 0) l = LocalOf(r, now, i);
        else { l = r.reference[i]; bones::Mul(fit.turn[i], local[j].q, l.q);
            if (p < 0) for (unsigned k = 0; k < 3; ++k) l.t[k] = local[j].t[k];
            else if (int(i) == fit.hips) for (unsigned k = 0; k < 3; ++k) l.t[k] = local[j].t[k] * fit.scale; }
        out[i] = p >= 0 ? bones::Compose(out[p], l) : l; }
}
// out = a towards b by w, joint by joint under its parent. `out` may be a or b.
inline void Mix(const Rig& r, const Trs* a, const Trs* b, float w, Trs* out) {
    static thread_local Trs mixed[bones::MaxBones];
    for (unsigned i = 0; i < r.count; ++i) { const auto x = LocalOf(r, a, i), y = LocalOf(r, b, i); Trs l = x;
        for (unsigned j = 0; j < 3; ++j) { l.t[j] = x.t[j] + (y.t[j] - x.t[j]) * w; l.s[j] = x.s[j] + (y.s[j] - x.s[j]) * w; }
        cp::Blend(x.q, y.q, w, l.q); mixed[i] = r.parents[i] >= 0 ? bones::Compose(mixed[r.parents[i]], l) : l; }
    std::memcpy(out, mixed, r.count * sizeof(Trs));
}
inline void Move(const Rig& r, Trs* pose, float x, float y, float z) { for (unsigned i = 0; i < r.count; ++i) { pose[i].t[0] += x; pose[i].t[1] += y; pose[i].t[2] += z; } }
inline float Apart(const Trs& a, const Trs& b) { const float d[3] = {a.t[0] - b.t[0], a.t[1] - b.t[1], a.t[2] - b.t[2]}; return cp::Length(d); }
// A foot below `floor` is lifted onto it, the knee bends forward.
inline void Feet(const Rig& r, Trs* pose, float floor, float weight) {
    for (unsigned s = 0; s < 2; ++s) { const cp::Arm leg{r.limbs.thigh[s], r.limbs.thigh[s], r.limbs.calf[s], r.low.foot[s], -1}; const auto& f = pose[leg.hand];
        const float up = floor + cp::kAnkleM - f.t[1]; if (up < 0.005f) continue;
        const float goal[3] = {f.t[0], f.t[1] + up * weight, f.t[2]}, knee[3] = {pose[leg.fore].t[0], pose[leg.fore].t[1], pose[leg.fore].t[2] + 0.4f}; float turn[4]; for (unsigned j = 0; j < 4; ++j) turn[j] = f.q[j];
        cp::Solve(pose, r.count, r.parents, leg, goal, knee, turn); }
}

// --- standing at a device ------------------------------------------------------
// `now` is the partner as drawn before: its working hands are right (its owner's, copy_pose.h ReachFor), the rest is a post. The body comes
// from a person at a console (upright; bent for hands below the chest); each hand goes as far to its old place as it works.
constexpr float kFarArmM = 0.47f, kNearArmM = 0.40f, kFaceM = 0.34f, kStepM = 0.22f;
inline float Works(const Rig& r, const Trs* now, unsigned s) { return Smooth(now[r.arms[s].hand].t[2] - now[r.arms[s].arm].t[2], 0.12f, 0.28f); }
inline float Ahead(const Trs& head) { const float z[3] = {0, 0, 1}; float f[3]; bones::Rotate(head.q, z, f); return std::atan2(f[1], f[2]); }     // the look of the head bone, up positive
// Each hand of `now` that works, on the body that is there now: the arm bent to it, elbow down; fingers and tool as that hand had them.
inline void Hands(const Rig& r, const Trs* now, const float work[2], float w, Trs* out) {
    for (unsigned s = 0; s < 2; ++s) { const auto& a = r.arms[s]; if (work[s] < 0.01f) continue;
        const float f = work[s] * w + 1 - w, side = s ? 1.f : -1.f, k = work[s] * w; const auto &is = out[a.hand], &was = now[a.hand]; float goal[3], elbow[3], turn[4]; cp::Blend(is.q, was.q, f, turn);
        const float hint[3] = {out[a.arm].t[0] + side * 0.16f, out[a.arm].t[1] - 0.35f, out[a.arm].t[2] + 0.02f};
        for (unsigned j = 0; j < 3; ++j) { goal[j] = is.t[j] + (was.t[j] - is.t[j]) * f; elbow[j] = out[a.fore].t[j] + (hint[j] - out[a.fore].t[j]) * k; }
        cp::Solve(out, r.count, r.parents, a, goal, elbow, turn);
        bool below[bones::MaxBones]{}; below[a.hand] = true;
        for (unsigned i = unsigned(a.hand) + 1; i < r.count; ++i) { const int p = r.parents[i]; below[i] = p >= 0 && below[p]; if (!below[i]) continue;
            auto l = LocalOf(r, out, i); const auto o = LocalOf(r, now, i); for (unsigned j = 0; j < 3; ++j) l.t[j] += (o.t[j] - l.t[j]) * f; cp::Blend(l.q, o.q, f, l.q); out[i] = bones::Compose(out[p], l); } }
}
// The first-person clip leaves the root 11 cm in the floor and the camera at the screen for a second after the use: the body is held up until both are back.
constexpr float kRiseHoldS = 1.6f;
struct Riser { float weight = 0, since = 9; Ramp ramp; void Step(bool uses, bool cut, float dt) { since = uses ? 0 : since + dt; weight = ramp.Step(!cut && since < kRiseHoldS, dt, 0.15f, cut ? kCutS : 0.4f); } };
// Each foot goes to its new place by a step of its own, one after the other, on the floor before and after.
inline void Steps(const Rig& r, const Trs* now, const Trs* full, float w, Trs* out) {
    for (unsigned s = 0; s < 2; ++s) { const cp::Arm leg{r.limbs.thigh[s], r.limbs.thigh[s], r.limbs.calf[s], r.low.foot[s], -1}; const auto &a = now[leg.hand], &b = full[leg.hand];
        const float part = s ? Smooth(w, 0.42f, 1) : Smooth(w, 0, 0.58f), far_ = std::hypot(b.t[0] - a.t[0], b.t[2] - a.t[2]); float goal[3], turn[4], knee[3];
        for (unsigned j = 0; j < 3; ++j) { goal[j] = a.t[j] + (b.t[j] - a.t[j]) * part; knee[j] = out[leg.fore].t[j] + (full[r.low.toe[s] >= 0 ? r.low.toe[s] : leg.hand].t[j] - b.t[j]) * 3; }
        if (goal[1] < b.t[1]) goal[1] = b.t[1]; goal[1] += std::sin(part * 3.14159f) * cp::Clamp(far_ * 0.3f, 0, 0.06f);
        cp::Blend(a.q, b.q, part, turn); cp::Solve(out, r.count, r.parents, leg, goal, knee, turn); }
}
// Where she stands at a device. The first-person clip pushes the root to it and back again (43 cm at a save station, as fast as a sprint); a person goes there
// once and stands there until the use is over. `at`: that place in the world; `off`: seen from the body. dt: seconds.
constexpr float kPlantS = 1.0f, kPlantSpeed = 0.95f;
struct Plant { bool any = false; float at[2]{}, age = 0, v = 0;
    void Step(bool runs, bool fades, const float root[3], float dt) {
        if (!runs && !fades) { any = false; return; } if (!any) { any = true; at[0] = root[0]; at[1] = root[2]; age = v = 0; } if (!runs) return;
        age += dt; const float d[2] = {root[0] - at[0], root[2] - at[1]}, l = std::hypot(d[0], d[1]); if (l > 1.5f) { at[0] = root[0]; at[1] = root[2]; return; }
        if (l > 0.001f && (age < kPlantS || l > 0.6f)) { v = std::fmin(v + 5 * dt, std::fmin(kPlantSpeed, 0.15f + 8 * l)); const float k = std::fmin(1.f, v * dt / l); at[0] += d[0] * k; at[1] += d[1] * k; } } };
// The drawn body on its way behind a root that is pushed (43 cm in 0.35 s): it sets off softly, walks at most 0.95 m/s, arrives softly, after about 0.65 s.
// `off`: how far the drawn body is from the root, in the world.
struct Follower { float off[2]{}, last[2]{}, v = 0; bool any = false;
    bool Step(bool runs, const float root[3], float dt) {
        if (!any) { if (!runs) return false; any = true; off[0] = off[1] = v = 0; last[0] = root[0]; last[1] = root[2]; }
        const float d[2] = {root[0] - last[0], root[2] - last[1]}; last[0] = root[0]; last[1] = root[2]; if (std::hypot(d[0], d[1]) > 0.6f) { off[0] = off[1] = v = 0; return any; }      // set down elsewhere
        if (runs) for (unsigned i = 0; i < 2; ++i) off[i] -= d[i];       // after the use it goes along with the root, whatever that does
        float l = std::hypot(off[0], off[1]); if (l > 0.5f) { for (float& o : off) o *= 0.5f / l; l = 0.5f; }
        const float most = std::fmin(0.95f, 0.15f + 8 * l); v = std::fmin(v + 5 * dt, most); if (!runs) v = std::fmax(v, 0.6f);
        const float way = v * dt; if (l <= way || l < 0.002f) { off[0] = off[1] = v = 0; if (!runs) any = false; } else for (float& o : off) o *= 1 - way / l; return any; } };
// The feet meanwhile, in the world: each stays where it is until its place is more than 5 cm away, then it steps there, one after the other; after the use
// back under the body, and at once if that walks away.
constexpr float kStrideS = 0.28f;
struct Stepper { struct Foot { float at[3]{}, from[3]{}, t = -1, far_ = 0; } foot[2]; bool on = false; float over = 0; Ramp ramp;
    void Step(bool runs, const float now[2][3], const float full[2][3], bool walks, float dt) {
        if (!on) { if (!runs) return; on = true; for (unsigned s = 0; s < 2; ++s) { foot[s] = {}; for (unsigned j = 0; j < 3; ++j) foot[s].at[j] = now[s][j]; } }
        over = runs ? 0 : over + dt; const auto& want = runs ? full : now; float off[2];
        for (unsigned s = 0; s < 2; ++s) { auto& f = foot[s];
            if (f.t >= 0) { f.t += dt / kStrideS; const float k = Smooth(f.t, 0, 1); for (unsigned j = 0; j < 3; ++j) f.at[j] = f.from[j] + (want[s][j] - f.from[j]) * k; if (f.t >= 1) f.t = -1; else f.at[1] += std::sin(f.t * 3.14159f) * cp::Clamp(f.far_ * 0.3f, 0, 0.07f); }
            else f.at[1] = want[s][1]; off[s] = std::hypot(want[s][0] - f.at[0], want[s][2] - f.at[2]); }
        for (unsigned round = 0; round < 2; ++round) { const unsigned s = (off[1] > off[0]) != (round == 1); auto &f = foot[s], &o = foot[1 - s]; if (f.t >= 0 || off[s] < 0.05f || (o.t >= 0 && o.t < 0.75f)) continue; f.t = 0; f.far_ = off[s]; for (unsigned j = 0; j < 3; ++j) f.from[j] = f.at[j]; break; }
        ramp.Step(runs || (!walks && over < 1.0f && (foot[0].t >= 0 || foot[1].t >= 0 || off[0] > 0.02f || off[1] > 0.02f || over < 0.1f)), dt, 0.10f, 0.20f); if (!runs && !(ramp.at > 0)) on = false; } };
// The legs to such feet (model space).
inline void Legs(const Rig& r, const float feet[2][3], float w, Trs* out) {
    for (unsigned s = 0; s < 2; ++s) { const cp::Arm leg{r.limbs.thigh[s], r.limbs.thigh[s], r.limbs.calf[s], r.low.foot[s], -1}; const auto& f = out[leg.hand]; float goal[3], turn[4], toe[3], knee[3];
        for (unsigned j = 0; j < 3; ++j) { goal[j] = f.t[j] + (feet[s][j] - f.t[j]) * w; toe[j] = r.low.toe[s] >= 0 ? out[r.low.toe[s]].t[j] - f.t[j] : j == 2 ? 0.1f : 0.f; } for (unsigned j = 0; j < 4; ++j) turn[j] = f.q[j];
        for (unsigned j = 0; j < 3; ++j) knee[j] = out[leg.fore].t[j] + (j == 1 ? 0 : toe[j] * 3); cp::Solve(out, r.count, r.parents, leg, goal, knee, turn); }
}
// How far she stepped to a device or back from it: followed while she comes to it, then kept, or the body would glide after the hand that is taken back.
struct Stepped { float m = 0; uint32_t use = 0; void Follow(uint32_t uses, float want, float work, float w, float dt) {
    if (use != uses) { use = uses; m = want; return; } if (work < 0.5f || (w >= 1 && std::fabs(want - m) < 0.08f)) return; const float most = (w >= 1 ? 0.25f : 1.2f) * dt; m += cp::Clamp(want - m, -most, most); } };
inline void Stand(const Rig& r, const Trs* now, const Trs* upright, const Trs* low, float w, Trs* out, bool stoops = true, float* wants = nullptr, const float* stands = nullptr, const float* off = nullptr, float (*feet)[3] = nullptr) {      // wants: the step it would make now; stands: the one it makes; off: where she stands (Plant); feet: where they belong
    static thread_local Trs base[bones::MaxBones]; const float work[2] = {Works(r, now, 0), Works(r, now, 1)}, sum = work[0] + work[1];
    float mid[3]{}; if (sum > 0.01f) for (unsigned j = 0; j < 3; ++j) mid[j] = (work[0] * now[r.arms[0].hand].t[j] + work[1] * now[r.arms[1].hand].t[j]) / sum;
    Mix(r, upright, low, stoops && sum > 0.01f ? 1 - Smooth(mid[1], 0.85f, 1.15f) : 0, base); if (off) Move(r, base, off[0], off[1], off[2]); Mix(r, now, base, w, out);
    if (sum > 0.01f) {
        const auto reach = [&](float limit, float side) { float most = -9; for (unsigned s = 0; s < 2; ++s) if (work[s] > 0.01f) { const float d = work[s] * side * (Apart(now[r.arms[s].hand], out[r.arms[s].arm]) - limit); if (d > most) most = d; } return most; };
        for (unsigned round = 0; round < 3; ++round) { const float far_ = reach(kFarArmM, 1); if (far_ <= 0.005f) break; float q[4]; cp::AxisQuat(0, cp::Clamp(far_ * 1.2f, 0, 0.18f) * w, q); cp::Turn(out, r.count, r.parents, r.low.spine, q); }
        float step = cp::Clamp(reach(kFarArmM + 0.03f, 1), 0, 0.25f);          // still out of reach: a step to it; too close: one back, the hands not before the face
        if (step <= 0) { step = reach(kNearArmM, -1); if (mid[1] > 1.15f) { const float face = kFaceM - (mid[2] - out[r.low.head].t[2]); if (face > step) step = face; } step = -cp::Clamp(step, 0, kStepM); }
        if (wants) *wants = step; if (!stands) { Move(r, out, 0, 0, step * w); Move(r, base, 0, 0, step); }
        const auto& head = out[r.low.head]; const float away = mid[2] - head.t[2], want = std::atan2(mid[1] - head.t[1] - 0.08f, away > 0.15f ? away : 0.15f) * 0.7f, nod = cp::Clamp(want - Ahead(head), -0.5f, 0.5f) * w;
        float q[4]; cp::AxisQuat(0, -nod * 0.4f, q); cp::Turn(out, r.count, r.parents, r.low.neck, q); cp::AxisQuat(0, -nod * 0.6f, q); cp::Turn(out, r.count, r.parents, r.low.head, q);
    } else if (wants) *wants = 0;
    if (stands) { Move(r, out, 0, 0, *stands * w); Move(r, base, 0, 0, *stands); }
    if (feet) for (unsigned s = 0; s < 2; ++s) for (unsigned j = 0; j < 3; ++j) feet[s][j] = base[r.low.foot[s]].t[j];
    Hands(r, now, work, w, out);
}

// At a story terminal. The first-person clip lowers the camera to the screen and the root with it: neither says where a person stands. The marker does:
// every terminal of the game (59 in 16 levels) has its device 0.90 m ahead of it and 0.71 m up. So the stance is made in the terminal's own space (origin
// on the floor under the marker, z towards the screen) and does not move with the camera: a step up to the desk, a slight lean, both hands on the keys.
struct Desk { float t[3]{}, yaw = 0; };                               // that space seen from the body (model space)
constexpr float kDeskStandM = 0.19f, kDeskCaseM = 0.90f, kDeskScreen[3] = {0, 1.05f, 0.97f}, kDeskKeys[3] = {0.11f, 0.83f, 0.58f};      // the wrists: the fingers are 15 cm ahead and lower
constexpr float kLowHand[3] = {0.11f, 0.82f, 0.38f};                  // the wrists of the clip (android_console_loop)
inline void Type(const Rig& r, const Trs* now, const Trs* up, const Trs* low, const Desk& desk, float clock, float w, Trs* out, float rise = 0) {      // rise: held up although the use is over (Riser)
    static thread_local Trs full[bones::MaxBones], arms[bones::MaxBones]; const float tau = 6.2831853f; Mix(r, up, low, 0.6f, full);
    bool arm[bones::MaxBones]{}; for (unsigned s = 0; s < 2; ++s) arm[r.arms[s].shoulder] = true;                    // the arms are those of two hands at work
    for (unsigned i = 0; i < r.count; ++i) { const int p = r.parents[i]; arm[i] = arm[i] || (p >= 0 && arm[p]); arms[i] = arm[i] && p >= 0 ? bones::Compose(arms[p], LocalOf(r, low, i)) : full[i]; }
    std::memcpy(full, arms, r.count * sizeof(Trs)); Move(r, full, 0, 0, kDeskStandM);
    float q[4]; cp::AxisQuat(0, 0.008f * std::sin(clock * tau / 3.7f), q); cp::Turn(full, r.count, r.parents, r.low.spine, q);      // breath
    for (unsigned round = 0; round < 3; ++round) { float far_ = 0; for (unsigned s = 0; s < 2; ++s) { const auto& t = full[r.arms[s].arm].t; const float d[3] = {(s ? kDeskKeys[0] : -kDeskKeys[0]) - t[0], kDeskKeys[1] - t[1], kDeskKeys[2] - t[2]}; far_ = std::fmax(far_, cp::Length(d) - kFarArmM); }
        if (far_ <= 0.005f) break; cp::AxisQuat(0, cp::Clamp(far_ * 1.2f, 0, 0.05f), q); cp::Turn(full, r.count, r.parents, r.low.spine, q); }      // a little lower if the hands do not reach: 9 degrees at most
    // The head: to the screen, now and then down to the keys, a little to the side.
    const float keys = 0.55f * Smooth(std::sin(clock * tau / 5.3f), 0.45f, 0.85f); const auto& head = full[r.low.head]; const float at[2] = {kDeskScreen[1] + (kDeskKeys[1] - 0.1f - kDeskScreen[1]) * keys, kDeskScreen[2] + (kDeskKeys[2] + 0.15f - kDeskScreen[2]) * keys};
    const float nod = cp::Clamp(std::atan2(at[0] - head.t[1] - 0.08f, at[1] - head.t[2]) * 0.75f - Ahead(head), -0.5f, 0.5f), side = 0.05f * std::sin(clock * tau / 7.1f) * std::sin(clock * tau / 2.9f);
    cp::AxisQuat(0, -nod * 0.4f, q); cp::Turn(full, r.count, r.parents, r.low.neck, q); cp::AxisQuat(0, -nod * 0.6f, q); cp::Turn(full, r.count, r.parents, r.low.head, q); cp::AxisQuat(1, side, q); cp::Turn(full, r.count, r.parents, r.low.head, q);
    for (unsigned s = 0; s < 2; ++s) { const auto& a = r.arms[s]; const float one = s ? 1.f : -1.f, busy = Smooth(std::sin(clock * tau / 4.3f + 0.6f), -0.5f, -0.1f);      // strokes, with a pause to read
        const float stroke = busy * std::fmax(0.f, std::sin(clock * tau * 2.1f + s * 2.4f)), walk = busy * std::sin(clock * tau / 1.7f + s * 1.9f);
        const float goal[3] = {one * kDeskKeys[0] + (low[a.hand].t[0] - one * kLowHand[0]) + 0.018f * walk, kDeskKeys[1] + (low[a.hand].t[1] - kLowHand[1]) + 0.012f * stroke, kDeskKeys[2] + (low[a.hand].t[2] - kLowHand[2]) + 0.008f * walk};
        const float elbow[3] = {full[a.arm].t[0] + one * 0.14f, full[a.arm].t[1] - 0.35f, full[a.arm].t[2] - 0.02f}; float turn[4]; for (unsigned j = 0; j < 4; ++j) turn[j] = full[a.hand].q[j];
        cp::Solve(full, r.count, r.parents, a, goal, elbow, turn); }
    Trs place; for (unsigned j = 0; j < 3; ++j) place.t[j] = desk.t[j]; cp::AxisQuat(1, desk.yaw, place.q); for (unsigned i = 0; i < r.count; ++i) full[i] = bones::Compose(place, full[i]);
    // On the way in and out the camera is already or still at the screen, and `now` hangs on it: stood up again, before the desk.
    static thread_local Trs own[bones::MaxBones]; std::memcpy(own, now, r.count * sizeof(Trs)); const auto& hips = own[r.low.hips].t; const float back = std::fmax(Smooth(w, 0, 0.35f), rise), c = std::cos(desk.yaw), s_ = std::sin(desk.yaw);
    const float ahead = (hips[0] - desk.t[0]) * s_ + (hips[2] - desk.t[2]) * c, least = desk.t[1] + up[r.low.hips].t[1], dz = ahead > 0.10f ? 0.10f - ahead : 0, dy = hips[1] < least ? least - hips[1] : 0;
    Move(r, own, dz * s_ * back, dy * back, dz * c * back);
    Mix(r, own, full, w, out); if (w > 0 || rise > 0) Steps(r, now, full, w, out);
}

// --- on a ladder -----------------------------------------------------------------
// The own clip has the hands on the rungs and the legs hanging a foot's length behind them. A man's climb (two rounds of 42 cm for one of the
// owner's steps) puts the feet on; its hips are 10 cm farther out and 4 cm higher than the owner's.
inline float RungTime(const Use& u, float time, float length) { return u.length < 0.7f ? 0 : std::fmod(cp::Clamp(time / u.length, 0, 0.999f) * 2, 1) * length; }
inline void OnRungs(const Rig& r, const Trs* now, Trs* body, float w, Trs* out) {
    Move(r, body, 0, -0.04f, -0.10f); const float work[2] = {Works(r, now, 0), Works(r, now, 1)}; Mix(r, now, body, w, out); Hands(r, now, work, w, out);
}

// --- through a vent's opening --------------------------------------------------
// The body's root goes the first-person clip's way, so the whole-body one is placed by the difference of the two ways: the same recording cut a
// little otherwise. `map`: seconds of the one -> the other (hands on the edge, the pull up, over it); `shift`: where the other clip's
// place of arrival lies from this one's (its floor is 24 cm higher), taken up until `by`; `floor`: feet stay above the start's until then.
struct Pair { float view, body; };
struct Way { Pair map[4]; float shift[3]; float by, floor; };
constexpr Way kWayIn = {{{0, 0}, {0.65f, 0.67f}, {1.13f, 1.17f}, {2.2667f, 2.3333f}}, {0, -0.04f, -0.11f}, 2.3f, 0};
constexpr Way kWayOut = {{{0, 0}, {0.9f, 0.9f}, {1.5f, 1.3f}, {2.8f, 2.95f}}, {0, -0.24f, -0.20f}, 0.8f, 1.35f};
inline const Way& WayOf(ClipId c) { return c == VentOut ? kWayOut : kWayIn; }
inline float BodyTime(const Way& w, float view) {
    for (unsigned i = 1; i < 4; ++i) if (view <= w.map[i].view || i == 3) { const auto &a = w.map[i - 1], &b = w.map[i]; return a.body + (b.body - a.body) * cp::Clamp((view - a.view) / (b.view - a.view), 0, 1); }
    return 0; }
inline void Through(const Rig& r, const Trs* now, Trs* body, const Way& way, const hc::Root& view, const hc::Root& root, float time, float w, Trs* out) {
    const float k = Smooth(time, 0, way.by); Trs place; float back[4], d[3]; cp::AxisQuat(1, -view.yaw, back); cp::AxisQuat(1, root.yaw - view.yaw, place.q);
    for (unsigned j = 0; j < 3; ++j) d[j] = root.t[j] + way.shift[j] * k - view.t[j]; bones::Rotate(back, d, place.t);
    for (unsigned i = 0; i < r.count; ++i) body[i] = bones::Compose(place, body[i]);
    if (way.floor > 0 && time < way.floor) Feet(r, body, -view.t[1], 1 - Smooth(time, way.floor - 0.2f, way.floor));
    Mix(r, now, body, w, out);
}

// --- inside a vent ---------------------------------------------------------------
// Axel's crawl (hands on the floor, 1.16 m a round), run by the distance its owner covers: forward it goes on, back it goes back.
constexpr float kCrawlFrom = 11.4f, kCrawlTo = 12.6667f, kCrawlM = 1.16f, kCrawlYaw = 0.18f;
struct Crawler {
    float phase = 0, weight = 0, speed = 0, last[3]{}; bool any = false; Ramp ramp;
    // Once a frame. `wanted`: its owner is in a vent, crouched, with nothing in its hands.
    void Step(bool wanted, const float root[3], float yaw, float dt) {      // dt: seconds since the last one, by the precise clock
        const bool known = any && dt < 0.5f; float ahead = 0;
        if (known) { if (!(dt > 0)) return; const float x = root[0] - last[0], z = root[2] - last[2]; ahead = x * std::sin(yaw) + z * std::cos(yaw); if (std::fabs(ahead) > 0.4f || x * x + z * z > 0.16f) ahead = 0; }   // put elsewhere, not moved
        for (unsigned j = 0; j < 3; ++j) last[j] = root[j]; any = true; if (!known) { speed = 0; if (!wanted) weight = ramp.at = 0; return; }
        const float k = cp::Clamp(dt * 6, 0, 1); speed += (std::fabs(ahead) / dt - speed) * k;
        phase += ahead / kCrawlM; phase -= std::floor(phase);
        weight = ramp.Step(wanted && speed > (ramp.at > 0 ? 0.12f : 0.25f), dt, 0.30f, 0.35f);        // it stops: the crouch it has anyway
    }
    float Time() const { return kCrawlFrom + (kCrawlTo - kCrawlFrom) * phase; }
};
inline void CrawlOn(const Rig& r, const Trs* now, Trs* body, float floor, float w, Trs* out) {
    Trs place; cp::AxisQuat(1, kCrawlYaw, place.q); const auto &h = now[r.low.hips], &b = body[r.low.hips]; float at[3]; bones::Rotate(place.q, b.t, at);
    place.t[0] = h.t[0] - at[0]; place.t[1] = -floor; place.t[2] = h.t[2] - at[2];
    for (unsigned i = 0; i < r.count; ++i) body[i] = bones::Compose(place, body[i]);
    Mix(r, now, body, w, out);
}
// --- out of a wall vent -------------------------------------------------------------
// Its owner has no animation there: it walks over the edge and falls. Axel climbs out: on his knees in the opening, one foot down to the floor, the other,
// upright. That part of it, quicker, from the moment the partner leaves the tube's floor, over the place where it really is: the drawn body
// is never elsewhere, only its shape and, while it still kneels, its height are the clip's.
constexpr float kLeaveFrom = 3.15f, kLeaveTo = 5.2f, kLeaveCrouch = 4.45f, kLeaveDown = 4.35f, kLeaveRate = 1.7f, kLeaveLedge = 0.46f;      // seconds of the clip; Down: both feet are on the floor; Ledge: how high his vent lies
struct Leaver {
    float level = 0, time = -1, lift = 0, weight = 0, since = 9, last[3]{}; bool any = false; uint32_t uses = 0; Ramp ramp;
    void Step(bool inVent, bool allowed, const float root[3], float yaw, float dt, bool crouched = false) {      // crouched: its owner is (most are, out of a vent): it ends in the crouch instead of standing up first
        const float end = crouched ? kLeaveCrouch : kLeaveTo; const float d[3] = {root[0] - last[0], root[1] - last[1], root[2] - last[2]}; const bool known = any && dt > 0 && dt < 0.5f && std::fabs(d[0]) + std::fabs(d[2]) < 0.6f && std::fabs(d[1]) < 0.8f; for (unsigned j = 0; j < 3; ++j) last[j] = root[j]; any = true;
        if (!known) { if (dt > 0) { time = -1; since = 9; weight = ramp.at = 0; } return; }
        // The tube's floor under it; not any more once it climbs out: its owner counts as in the vent a moment longer, and she fell 47 cm in one picture.
        if (time < 0 && inVent && std::fabs(d[1]) < 0.25f * dt) { level = root[1]; since = 0; } else since += dt;
        const float ahead = d[0] * std::sin(yaw) + d[2] * std::cos(yaw), down = level - root[1];
        if (time < 0 && allowed && since < 0.7f && down > 0.09f && down < 1.2f && ahead > -0.2f * dt) { time = kLeaveFrom; ++uses; }        // over the edge, and not backwards
        if (time >= 0) { time += dt * kLeaveRate; since = 9; if (time >= kLeaveTo) time = kLeaveTo; const float k = Smooth(time, kLeaveFrom + 0.3f, kLeaveDown); lift = cp::Clamp(level - kLeaveLedge - root[1], -0.7f, 0.7f) * (1 - k); }
        weight = ramp.Step(time >= 0 && time < end - 0.45f && allowed, dt, 0.20f, 0.42f); if (time >= 0 && !(ramp.at > 0) && time > kLeaveFrom + 0.5f) time = -1;
    }
};
inline void LeaveOn(const Rig& r, const Trs* now, Trs* body, float lift, float w, Trs* out) {
    const auto &h = now[r.low.hips], &b = body[r.low.hips]; Move(r, body, h.t[0] - b.t[0], lift, h.t[2] - b.t[2]); Mix(r, now, body, w, out);
}
// Down into a floor vent. A player has no animation for it: it opens the hatch, walks over the edge and falls (1.37 m in half a second). Drawn is the way
// up run backwards (exit_vent): the body hangs with its hands at the edge, lands on both feet, goes down into the crouch it goes on in. The feet are where
// the real body is all the time. `floorOf()`: the height of the floor under it; a step or a staircase is no fall.
constexpr float kDropHang = 1.5f, kDropLand = 1.28f, kDropEnd = 0.15f, kDropLeast = 0.9f, kDropMost = 2.2f, kDropCrouchS = 0.55f;
struct Dropper {
    float level = 0, floor = 0, time = -1, since = 9, down = 0, weight = 0, last[3]{}; bool any = false; uint32_t uses = 0; Ramp ramp;
    template <class Floor> void Step(bool allowed, const float root[3], float dt, const Floor& floorOf) {
        const float d = root[1] - last[1]; const bool known = any && dt > 0 && dt < 0.5f && std::fabs(root[0] - last[0]) + std::fabs(root[2] - last[2]) < 0.6f && std::fabs(d) < 0.8f; for (unsigned j = 0; j < 3; ++j) last[j] = root[j]; any = true;
        if (!known) { if (dt > 0) { time = -1; since = 9; weight = ramp.at = 0; } return; }
        if (std::fabs(d) < 0.25f * dt) { if (time < 0) level = root[1]; since = 0; } else since += dt;
        if (time < 0 && allowed && since > 0 && since < 0.4f && level - root[1] > 0.08f && d < -1.f * dt) { floor = floorOf(); if (level - floor > kDropLeast && level - floor < kDropMost) { time = kDropHang; down = 0; ++uses; } else since = 9; }
        if (time >= 0) { const float up = root[1] - floor;
            if (down <= 0 && up > 0.03f) { const float t = kDropLand + (kDropHang - kDropLand) * Smooth(up, 0, 0.5f); if (t < time) time = t; }
            else { down += dt; time = std::fmax(kDropEnd, time - dt * (kDropLand - kDropEnd) / kDropCrouchS); } }
        const bool on = time >= 0 && allowed && down < kDropCrouchS; weight = ramp.Step(on, dt, 0.14f, allowed ? 0.30f : kCutS); if (time >= 0 && !on && !(ramp.at > 0)) time = -1;
    }
};
inline void DropOn(const Rig& r, const Trs* now, Trs* body, float w, Trs* out) {
    const auto &h = now[r.low.hips], &b = body[r.low.hips]; const float foot = std::fmin(body[r.low.foot[0]].t[1], body[r.low.foot[1]].t[1]); Move(r, body, h.t[0] - b.t[0], cp::kAnkleM - foot, h.t[2] - b.t[2]); Mix(r, now, body, w, out);
}
// The floor under the crawl in its clip: the lowest foot or toe of one round.
inline float FloorOf(const hc::Clip& c, const hc::Skeleton& s) {
    static const uint32_t foot[2] = {0x316AC3F4u, 0x110B8659u}; static thread_local Trs track[bones::MaxBones], pose[bones::MaxBones]; float low = 9;
    for (unsigned k = 0; k < 12; ++k) { c.Sample(kCrawlFrom + (kCrawlTo - kCrawlFrom) * float(k) / 12.f, track); for (unsigned i = 0; i < s.count; ++i) pose[i] = s.rest[i];
        for (unsigned i = 0; i < c.tracks; ++i) if (c.bone[i] >= 0 && unsigned(c.bone[i]) < s.count) pose[c.bone[i]] = track[i];
        for (unsigned i = 0; i < s.count; ++i) if (s.parents[i] >= 0) pose[i] = bones::Compose(pose[s.parents[i]], pose[i]);
        for (const auto hash : foot) { const int f = s.Bone(hash); if (f < 0) continue; low = std::fmin(low, pose[f].t[1] - 0.05f); for (unsigned i = 0; i < s.count; ++i) if (s.parents[i] == f) low = std::fmin(low, pose[i].t[1] - 0.01f); } }
    return low < 9 ? low : 0;
}

// --- searching a cupboard, a box, a drawer ----------------------------------------
// Its owner plays no animation there; the partner stood and stared. How high its hands go is read from its owner's look: it looks at the thing.
constexpr float kEyeM = 1.62f, kSearchM = 0.9f;
inline ClipId SearchOf(float pitch, bool crouched) { const float at = (crouched ? 0.84f : kEyeM) + std::tan(cp::Clamp(pitch, -1.2f, 1.2f)) * kSearchM; return crouched || at < 0.55f ? Kneel : at < 0.95f ? Table : at < 1.25f ? Counter : Wall; }
struct Search {
    bool on = false; ClipId clip = Table; uint32_t at = 0, endAt = 0; float weight = 0, from[3]{}; Ramp ramp;
    static constexpr uint32_t kMostMs = 60000, kEmptiedMs = 900; static constexpr float kLeaveM = 0.30f;
    void Begin(ClipId c, const float root[3], uint32_t now) { if (weight < 0.05f) clip = c; on = true; at = now; endAt = 0; for (unsigned j = 0; j < 3; ++j) from[j] = root[j]; }
    void End(uint32_t now, bool emptied) { if (on && !endAt) { endAt = now + (emptied ? kEmptiedMs : 0); if (!endAt) endAt = 1; } }
    void Step(bool free, const float root[3], float dt, uint32_t now) {
        const float x = root[0] - from[0], z = root[2] - from[2];
        if (on && (!free || x * x + z * z > kLeaveM * kLeaveM || now - at > kMostMs || (endAt && int32_t(now - endAt) >= 0))) on = false;
        weight = ramp.Step(on, dt, 0.45f, 0.40f);
    }
};
}  // namespace aimp::copy_body
