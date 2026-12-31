#pragma once
#include "game/copy_life.h"
#include "game/copy_tape.h"
#include "core/device_steps.h"

// The partner's legs and its unused arm at a device or a thing it picks up ([spawn] remote_device_steps). The clips are made for arms under a camera: where the camera goes
// down the body is a post through the floor (31 cm at a lever), where it goes up it hangs in the air (35 cm at the lever over the head), and the arm that does
// nothing stands out to the side. Here the hands that work stay where they are, to the bit, and the rest is made anew under them: where the hips have to
// be for that hand (its height, how far an arm goes), a stance for these hips, and feet that step there one after the other and are set anew when the
// handle goes farther than arm and leg give. Only the drawn pose, last of all; the state goes on once per drawn frame, everything per second.
// World: metres, y up; the way the body faces: (sin yaw, cos yaw). Sides: 0 left, 1 right.
namespace aimp::copy_work {
namespace cb = copy_body; namespace cp = copy_pose; namespace cl = copy_life;
using bones::Trs; using copy_tape::Seen;

enum class Hand : uint8_t { Free, Holds, Seen };                                // Seen: it works while the clip has it before its shoulder
struct Device { uint32_t leaf; Hand hand[2]; };
constexpr Device kDevices[] = {
    {0xB6A1470Cu, {Hand::Seen, Hand::Seen}}, {0x7D3F33C7u, {Hand::Seen, Hand::Seen}}, {0xDEA3FE2Fu, {Hand::Seen, Hand::Seen}},      // Grab_and_pull (both levers, the fuse box, the end of the door brace), Lever_2, the crank
    {0xC1480202u, {Hand::Holds, Hand::Holds}},                                              // Door_Brace. Letting go of them (5B291487) is no use: the way back begins
    {0x93C659D8u, {Hand::Holds, Hand::Free}}, {0xD6692E2Bu, {Hand::Holds, Hand::Free}},                                              // the Rewire box: opened with the left hand, then read
    {0xA7DE8870u, {Hand::Free, Hand::Free}}, {0xF173D145u, {Hand::Free, Hand::Free}}, {0xFAE74B16u, {Hand::Free, Hand::Free}},      // a wall keypad and the other puzzles on a wall: the Rewire box's clip, whose hands touch
                                                                                                                                    // nothing there; its marker may lie half a metre in the floor
    {0xBC53D71Bu, {Hand::Seen, Hand::Seen}}, {0xE07D8443u, {Hand::Seen, Hand::Seen}},      // the motion tracker, taken off a table
    {0x7DEB00C2u, {Hand::Seen, Hand::Seen}}, {0x830A9A37u, {Hand::Seen, Hand::Seen}}, {0x00E55E25u, {Hand::Seen, Hand::Seen}},      // the flamethrower on its stand (the lower one takes the body 37 cm up)
    {0xD4428C37u, {Hand::Seen, Hand::Seen}}, {0x048C3244u, {Hand::Seen, Hand::Seen}}, {0x6384CA07u, {Hand::Seen, Hand::Seen}},      // the lift's part, the map table of mission 15, the weapons laid on the belt before it
};
// The self-destruct in the floor of the tow platform (mission 18): both arms in its hatch, on one knee before it; four rods, a breath between, the way up.
constexpr uint32_t kHatch[] = {0xDE8F2077u, 0x868F8DCDu, 0xAE7139D2u, 0x50F19E3Eu, 0x18B644E9u, 0x0349DBE1u, 0xCE47AE12u, 0x252147CBu};
// What a player does in the space suit: the levers and the dials of the dish. The poses are copy_standin.h's.
constexpr uint32_t kSuit[] = {0x06322D79u, 0x1BA23C1Cu, 0x632270BBu, 0x2067C648u, 0x8A8EFD9Eu, 0x449C4541u, 0x408F2DFFu, 0xDFDE4C9Eu, 0xAC0E1DEFu, 0x122241B4u, 0xBE9D243Du, 0x29161538u};
// The cutting torch is not here: its clips kneel on one knee and stand up again as a person does, both hands at the torch.
// Buttons are the table's Mode::Press (copy_body.h). The hacking device is there too and stays as it is.
// The same push of a button (push_button_01, lift_button_press) where copy_body.h does not name it: the recorder room, a power housing, the Torrens (2), a scene of mission 9, the hospital (8).
constexpr uint32_t kMoreButtons[] = {0x7B10A186u, 0x4D78A657u, 0xCBB9AECFu, 0xF6B08B42u, 0xC10DC3E5u, 0x77A5BD8Bu, 0x5388C1BCu, 0x13C35DF8u, 0xFF161EFFu, 0x1617A0F1u, 0xEDE94042u, 0xAF5E40E8u, 0x983F3CF8u};
inline const Device* DeviceOf(uint32_t leaf) {
    static constexpr Device kPress{0, {Hand::Seen, Hand::Seen}}, kSuits{0, {Hand::Seen, Hand::Seen}};
    for (const auto suit : kSuit) if (leaf == suit) return &kSuits;
    for (const auto arm : kHatch) if (leaf == arm) return &kSuits;
    for (const auto& d : kDevices) if (leaf && d.leaf == leaf) return &d;
    for (const auto more : kMoreButtons) if (leaf == more) return &kPress;
    const auto* u = cb::UseOf(leaf); if (!u || u->mode != cb::Mode::Press) return nullptr; return u->length == cb::kPushS || u->length == cb::kLiftS ? &kPress : nullptr;
}

// Which of the setting's devices that is. `grab`: what the animation belongs to (levers, fuse box and door brace share one name for theirs).
inline unsigned PartOf(uint32_t leaf, uint32_t grab) {
    namespace ds = device_steps; if (!DeviceOf(leaf)) return 0; for (const auto suit : kSuit) if (leaf == suit) return ds::Suit; for (const auto arm : kHatch) if (leaf == arm) return ds::Handwork;
    switch (leaf) {
    case 0xB6A1470Cu: return grab == 0xE8E0C3A7u ? ds::HighLevers : grab == 0xDDE6C914u ? ds::Fuses : grab == 0x659B0FDFu ? ds::Braces : ds::Levers;
    case 0x7D3F33C7u: return ds::Levers; case 0xDEA3FE2Fu: return ds::Cranks; case 0xC1480202u: return ds::Braces; case 0x93C659D8u: case 0xD6692E2Bu: return ds::Rewire; case 0xA7DE8870u: case 0xF173D145u: case 0xFAE74B16u: return ds::Keypads;
    case 0xBC53D71Bu: case 0xE07D8443u: case 0x7DEB00C2u: case 0x830A9A37u: case 0x00E55E25u: case 0xD4428C37u: case 0x048C3244u: case 0x6384CA07u: return ds::Handwork;
    case 0x689F1A99u: case 0x7A8EB876u: case 0x7F77A08Cu: return ds::Cranks | ds::Buttons;                // the generator's own button, right after its crank
    default: return ds::Buttons; }
}

constexpr uint32_t kOverMs = 160;      // no update of the animation for this long: the way back begins
constexpr float kAnkle = 0.063f, kHighest = 0.905f, kLowest = 0.50f, kUsed = 0.965f;      // of this body, standing: ankles, hips; how much of an arm is used before the body follows
constexpr float kNear = 0.40f, kFar = 0.52f, kOver = 0.20f;                     // how far the handle may be before the hips; how much farther over a table
// How high the hips belong for a handle at that height.
inline float HipsFor(float h) {
    constexpr float k[][2] = {{0.40f, 0.50f}, {0.60f, 0.54f}, {0.80f, 0.67f}, {1.00f, 0.79f}, {1.20f, 0.875f}, {1.35f, kHighest}};
    if (h <= k[0][0]) return k[0][1]; for (unsigned i = 1; i < 6; ++i) if (h <= k[i][0]) return k[i - 1][1] + (k[i][1] - k[i - 1][1]) * (h - k[i - 1][0]) / (k[i][0] - k[i - 1][0]); return kHighest; }
// A spring without overshoot, exact for any length of a frame.
struct Spring { float x = 0, v = 0; void Set(float to) { x = to; v = 0; }
    float Step(float to, float seconds, float dt) { const float w = 2 / seconds, y = x - to, t = (v + w * y) * dt, e = std::exp(-w * dt); v = (v - w * t) * e; x = to + (y + t) * e; return x; } };

// Today's pose as far as this looks at it: the world, and which way things are.
struct Look {
    bool ok = false, uses = false, cut = false, item = false; uint32_t leaf = 0; float yaw = 0, floor = 0, root[3]{}, hips[3]{}, neck[3]{}, thigh[2][3]{}, arm[2][3]{}, hand[2][3]{}, foot[2][3]{}, heading[2]{}, turn[2][4]{}; const Seen* seen = nullptr;
    float Along(const float p[3]) const { return p[0] * std::sin(yaw) + p[2] * std::cos(yaw); }
    float Aside(const float p[3]) const { return p[0] * std::cos(yaw) - p[2] * std::sin(yaw); }
    void Lift(float by) { hips[1] += by; neck[1] += by; for (unsigned s = 0; s < 2; ++s) { thigh[s][1] += by; arm[s][1] += by; hand[s][1] += by; foot[s][1] += by; } }
    void Place(float aside, float along, float out[3]) const { const float c = std::cos(yaw), n = std::sin(yaw); out[0] = aside * c + along * n; out[2] = along * c - aside * n; }
};
inline void ToWorld(const float m[16], const float a[3], float to[3]) { for (unsigned j = 0; j < 3; ++j) to[j] = a[0] * m[j] + a[1] * m[4 + j] + a[2] * m[8 + j] + m[12 + j]; }
inline void ToModel(const float m[16], const float w[3], float to[3]) { const float d[3] = {w[0] - m[12], w[1] - m[13], w[2] - m[14]}; for (unsigned j = 0; j < 3; ++j) to[j] = d[0] * m[4 * j] + d[1] * m[4 * j + 1] + d[2] * m[4 * j + 2]; }
inline Look LookAt(const cb::Rig& r, const Trs* pose, const float m[16], const Seen& seen, uint32_t leaf, bool fresh, bool cut, float level) {
    Look l; if (!cb::Usable(r) || r.low.toe[0] < 0 || r.low.toe[1] < 0) return l; for (unsigned i = 0; i < 16; ++i) if (!std::isfinite(m[i])) return l;
    l.yaw = std::atan2(m[8], m[10]); for (unsigned j = 0; j < 3; ++j) l.root[j] = m[12 + j]; l.leaf = leaf; l.cut = cut; l.uses = fresh && !cut && DeviceOf(leaf); l.seen = seen.at ? &seen : nullptr;
    const auto put = [&](int bone, float to[3]) { if (!bones::Valid(pose[bone])) return false; ToWorld(m, pose[bone].t, to); return true; };
    if (!put(r.low.hips, l.hips) || !put(r.low.neck, l.neck)) return l;
    for (unsigned s = 0; s < 2; ++s) { float toe[3]; if (!put(r.limbs.thigh[s], l.thigh[s]) || !put(r.arms[s].arm, l.arm[s]) || !put(r.arms[s].hand, l.hand[s]) || !put(r.low.foot[s], l.foot[s]) || !put(r.low.toe[s], toe)) return l; l.heading[s] = std::atan2(toe[0] - l.foot[s][0], toe[2] - l.foot[s][2]); for (unsigned j = 0; j < 4; ++j) l.turn[s][j] = pose[r.arms[s].hand].q[j]; }
    l.floor = l.seen && std::fabs(l.seen->floor - level) < 0.2f ? l.seen->floor : level; l.ok = std::isfinite(l.floor) && std::fabs(l.floor - l.root[1]) < 0.8f; return l;
}
// Measured on the standing body (Flat::Watch). The foot: how high the ankle is over a flat sole, and how far the ball lies below and before it. In the boots of the space suit
// the ankle is 10 cm up: with the numbers of her shoes the suited body never counted as standing, and nothing here began (the plank at the levers).
struct Size { float thigh = 0.456f, calf = 0.424f, arm = 0.544f, ankle = kAnkle, down = 0.061f, ball = 0.147f; float Leg() const { return (thigh + calf) * 0.991f; } };
constexpr float kBootAnkle = 0.104f, kBootDown = 0.100f, kBootBall = 0.163f;
// The knee of a leg from a hip to an ankle, bent towards `way` (a direction over the floor).
inline void KneeOf(const Size& z, const float hip[3], const float ankle[3], const float way[2], float out[3]) {
    float d[3]; for (unsigned j = 0; j < 3; ++j) d[j] = ankle[j] - hip[j]; const float l = std::fmax(cp::Length(d), 1e-3f), dist = cp::Clamp(l, 0.05f, z.thigh + z.calf - 0.001f); for (float& v : d) v /= l;
    const float along = (z.thigh * z.thigh - z.calf * z.calf + dist * dist) / (2 * dist), off = std::sqrt(cp::Clamp(z.thigh * z.thigh - along * along, 0, 1)), dot = way[0] * d[0] + way[1] * d[2]; float p[3] = {way[0] - dot * d[0], -dot * d[1], way[1] - dot * d[2]}; const float n = std::fmax(cp::Length(p), 1e-3f);
    for (unsigned j = 0; j < 3; ++j) out[j] = hip[j] + d[j] * along + p[j] / n * off; }

struct Foot { float at[3]{}, from[3]{}, to[3]{}, yaw = 0, fromYaw = 0, toYaw = 0, t = -1, seconds = 0.3f, far_ = 0, lift = 0, heel = 0, raised = 0, aim[3]{}, aimYaw = 0; uint32_t steps = 0; };      // at: the ankle over a flat foot; heel: how far it is raised over the toes by the step, raised: by the bend of the leg, radians
enum class Rest : uint8_t { Bent, Panel, Knee };
struct Arm { bool works = false; float work = 0; Spring at[3]; float turn[4]{0, 0, 0, 1}; Rest rest = Rest::Bent; float since = 0; bool set = false; };      // at: seen from the hips: aside, up, along; turn: seen from the body
struct Worker {
    bool on = false, known = false; float age = 0, over = 0, w = 0, wf = 0, speed = 0, last[3]{}, clock = 0, floor = 0; cb::Ramp in, feet; int lead = -1, next = -1; uint32_t uses = 0, steps = 0;
    Foot foot[2]; Arm arm[2]; Spring hips[3], lean, twist, open, nod, push[2]; float spot[2]{}, aim[3]{}, handle[3]{}, was[3]{}, depth = 0; Look idle; float idleS = 0; bool grips = false, leaves = false, snap = false; float height = -1, rests = 0, lowest = 9, walked = 0, raise = 0, freed = 0;      // raise: how far today's body is lifted out of the floor (or let down) after the use: the clips give the root back only within a second
    Size size;
    void Reset() { const auto u = uses, s = steps; const auto z = size; *this = {}; uses = u; steps = s; size = z; }

    void Begin(const Look& l) {
        on = true; ++uses; age = over = clock = 0; lead = next = -1; grips = false; height = -1; rests = 0; lowest = 9; depth = raise = 0; in.at = feet.at = 0; floor = l.floor;
        for (unsigned j = 0; j < 3; ++j) hips[j].Set(l.hips[j]); spot[0] = l.hips[0]; spot[1] = l.hips[2]; lean.Set(Leans(l)); for (auto* s : {&twist, &open, &nod, &push[0], &push[1]}) s->Set(0);
        for (unsigned s = 0; s < 2; ++s) { foot[s] = {}; for (unsigned j = 0; j < 3; ++j) foot[s].at[j] = l.foot[s][j]; foot[s].yaw = l.heading[s]; arm[s] = {}; } }
    static float Leans(const Look& l) { return std::atan2(l.Along(l.neck) - l.Along(l.hips), std::fmax(l.neck[1] - l.hips[1], 0.05f)); }

    // Once per drawn frame, from today's pose.
    void Step(const Look& today, float dt) {
        Look l = today; if (!l.ok || !(dt > 0) || dt > 1 || (known && std::hypot(l.root[0] - last[0], l.root[2] - last[2]) > 0.10f + 7 * dt)) { const bool ok = l.ok; Reset(); if (ok) { known = true; for (unsigned j = 0; j < 3; ++j) last[j] = l.root[j]; } return; }
        const float went = known ? std::hypot(l.root[0] - last[0], l.root[2] - last[2]) / dt : 0; speed = known ? cl::Toward(speed, went, dt, 0.06f) : 0; for (unsigned j = 0; j < 3; ++j) last[j] = l.root[j]; known = true;
        dt = std::fmin(dt, 0.1f); bool late = false; if (!on) { if (!l.uses) { const auto stands = [&](unsigned s) { return std::fabs(l.foot[s][1] - floor - size.ankle) < 0.10f; }; floor = l.floor; idleS += dt; if ((stands(0) || stands(1)) || idleS > 0.25f) { idle = l; idleS = 0; } return; }
            // From the last picture before it: a clip may throw the body half a metre with its first frame.
            Begin(idle.ok ? idle : l); floor = l.floor; for (unsigned s = 0; s < 2; ++s) late = late || std::fabs(foot[s].at[1] - floor - size.ankle) > 0.10f; idle = {}; }
        age += dt; clock += dt; over = l.uses ? 0 : over + dt; floor = l.floor; const float rise = l.root[1] - floor; raise = std::fabs(rise) > 0.75f ? 0 : -rise * cb::Smooth(over, 0, 0.22f);
        // Where the root needs two seconds up again (the hatch), the game's own steps have the feet on the floor long before: only what they still lack.
        if (PartOf(l.leaf, 0) & device_steps::Handwork && raise > 0) raise = std::fmin(raise, std::fmax(0.f, size.ankle + 0.01f - (std::fmin(l.foot[0][1], l.foot[1][1]) - floor))); l.Lift(raise);
        walked = !l.uses && speed > 0.55f ? walked + dt : 0; if (l.uses) leaves = false; Hands(l, dt);      // a clip that gives the root back is as quick as a walk, but short
        if (l.uses) Stance(l, dt); else Home(l, dt);
        if (late) { age = 2; lead = lead < 0 ? 0 : lead; snap = true; Stance(l, dt); snap = false; for (unsigned j = 0; j < 3; ++j) hips[j].Set(aim[j]); for (auto& f : foot) { for (unsigned j = 0; j < 3; ++j) f.at[j] = f.to[j]; f.yaw = f.toYaw; f.t = -1; f.lift = f.heel = 0; } next = -1; in.at = feet.at = 1; }      // first seen in the middle of a use: it stands there already
        Heels(l, dt);
        const bool home = !l.uses && foot[0].t < 0 && foot[1].t < 0 && over > 0.15f && Off(l) < 0.035f; if (!l.uses && (home || (walked > 0.22f && over > 0.35f) || over > 1.7f)) leaves = true; const bool stay = !leaves;
        w = in.Step(stay && !l.cut, dt, 0.25f, l.cut ? cb::kCutS : 0.25f); wf = feet.Step(stay && !l.cut, dt, age < 0.1f ? 0.05f : 0.20f, l.cut ? cb::kCutS : 0.22f); if (!stay && !(in.at > 0) && !(feet.at > 0) && std::fabs(raise) < 0.008f) { on = false; raise = 0; } }
    // The ankle of a foot whose heel is up so far: it turns about the toes.
    void Ankle(const Foot& f, float heel, float out[3]) const { const float c = std::cos(heel), n = std::sin(heel), along = size.ball + size.down * n - size.ball * c; out[0] = f.at[0] + along * std::sin(f.yaw); out[1] = f.at[1] + size.down * (c - 1) + size.ball * n; out[2] = f.at[2] + along * std::cos(f.yaw); }
    // A heel comes up when the shin has to lean farther than an ankle gives.
    void Heels(const Look& l, float dt) { for (unsigned s = 0; s < 2; ++s) { auto& f = foot[s]; float hip[3], heel = 0; Joint(l, s, hip); const float way[2] = {std::sin(f.yaw), std::cos(f.yaw)};
            if (f.t < 0) for (unsigned round = 0; round < 6; ++round) { float ankle[3], knee[3]; Ankle(f, heel, ankle); KneeOf(size, hip, ankle, way, knee); const float ahead = (knee[0] - ankle[0]) * way[0] + (knee[2] - ankle[2]) * way[1], tilt = std::atan2(ahead, std::fmax(knee[1] - ankle[1], 0.02f)); heel += (cp::Clamp(tilt - 0.50f, 0, int(s) == lead ? 0.35f : 1.15f) - heel) * 0.6f; }
            f.raised = cl::Toward(f.raised, heel, dt, 0.06f); } }
    void Joint(const Look& l, unsigned s, float out[3]) const { const float one = s ? 0.09f : -0.09f; out[0] = hips[0].x + one * std::cos(l.yaw); out[1] = hips[1].x; out[2] = hips[2].x - one * std::sin(l.yaw); }
    float Off(const Look& l) const { float m = 0; for (unsigned s = 0; s < 2; ++s) m = std::fmax(m, std::hypot(l.foot[s][0] - foot[s].at[0], l.foot[s][2] - foot[s].at[2])); return std::fmax(m, std::hypot(hips[0].x - l.hips[0], hips[2].x - l.hips[2]) * 0.7f); }

    void Hands(const Look& l, float dt) {
        const auto* d = DeviceOf(l.leaf); const bool taken = (PartOf(l.leaf, 0) & device_steps::Handwork) != 0; float sum = 0, mid[3]{};
        for (unsigned s = 0; s < 2; ++s) { auto& a = arm[s]; const float ahead = cb::Smooth(l.Along(l.hand[s]) - l.Along(l.arm[s]), 0.12f, 0.28f), before = l.Along(l.hand[s]) - l.Along(l.hips);      // bent over a table the shoulders are nearly as far ahead as the hands: there the hips say it
            const Hand h = d ? d->hand[s] : Hand::Free; a.works = l.uses && (h == Hand::Holds || (h == Hand::Seen && (taken ? before > (a.works ? 0.20f : 0.32f) : ahead > (a.works ? 0.12f : 0.35f))));
            // The hand that has fallen off a lever pulled with one hand holds nothing any more, and nobody bends down after it.
            if (l.leaf == 0xB6A1470Cu && lowest > 0.1f && lowest < 8 && arm[1 - s].work <= 0 && l.hand[s][1] - floor < lowest - 0.14f) a.works = false;
            const bool deep = taken && l.hand[s][1] - floor < 0.60f;      // down to the floor the knees take their time, the hands with them
            a.work = cp::Clamp(a.work + (a.works ? dt / (deep ? 0.55f : 0.18f) : -dt / 0.25f), 0, 1); if (age <= dt * 1.5f) a.work = a.works ? 1.f : 0.f;
            if (a.works) { sum += 1; for (unsigned j = 0; j < 3; ++j) mid[j] += l.hand[s][j]; } }
        freed = sum > 0 ? 0 : freed + dt; if (sum > 0) { for (float& v : mid) v /= sum; if (!grips) for (unsigned j = 0; j < 3; ++j) { handle[j] = was[j] = mid[j]; } grips = true;
            for (unsigned j = 0; j < 3; ++j) was[j] = handle[j]; for (unsigned j = 0; j < 3; ++j) handle[j] = cl::Toward(handle[j], mid[j], dt, 0.05f); } }

    // How far the thing before it is, along the way it faces, from the world's origin.
    float Wall(const Look& l, unsigned rows) const { float near_ = 9; if (!l.seen) return 1e6f; for (unsigned i = 0; i < rows * copy_tape::kColumns; ++i) near_ = std::fmin(near_, l.seen->ahead[i]); return near_ > copy_tape::kRayM - 0.01f ? 1e6f : l.Along(l.seen->from) + near_; }

    void Stance(const Look& l, float dt) {
        const unsigned holds = unsigned(arm[0].works) + unsigned(arm[1].works); const unsigned part = PartOf(l.leaf, 0); const bool brief = (part & device_steps::Buttons) != 0;
        const bool at = grips && !(part & device_steps::Handwork && freed > 0.35f);      // what was taken is put away: nobody goes on looking down at the empty table
        if (at) height = height < 0 ? handle[1] - floor : height + cp::Clamp(cl::Toward(height, handle[1] - floor, dt, 0.35f) - height, -0.30f * dt, 0.60f * dt);
        // A lever is let go at the end of its way with the hand falling: that is no lower handle. Not below where the hand first rested on it (not at a
        // door brace, whose last stage goes under the same name and really is low).
        if (l.leaf == 0xC1480202u) lowest = 0; if (grips && l.leaf == 0xB6A1470Cu) { const float v = std::fabs(handle[1] - was[1]) / dt; rests = v < 0.12f && age > 0.3f ? rests + dt : 0; if (rests > 0.25f && lowest > 8) lowest = handle[1] - floor; if (lowest < 8) height = std::fmax(height, lowest - 0.05f); }      // a hand that only comes back past the thigh takes nobody to his knees
        const float up = at ? height : 1.35f; float high = HipsFor(up); 
        // The clip stands upright: so does the body, however low it holds a tool; else as low as the handle asks for.
        high = std::fmax(high, std::fmin(kHighest - (brief ? 0.01f : 0), l.hips[1] - floor)); const float wall = Wall(l, 3);
        // Where the hips stand: where they are as long as the hand reaches the handle from there, then after it.
        const float stood[3] = {spot[0], 0, spot[1]}; float anchor[2] = {l.Aside(stood), l.Along(stood)};       // to the side, ahead
        const float aside = l.Aside(l.hips), d = cp::Clamp(aside - anchor[0], -0.5f, 0.5f); if (std::fabs(d) > 0.05f) anchor[0] += d > 0 ? d - 0.05f : d + 0.05f;
        // Over a table one bends, the hips before its edge; at a handle the body goes after it.
        const float reach = up > 1.35f ? kFar - 0.03f : part & device_steps::Handwork ? kFar + kOver * (1 - cb::Smooth(up, 1.00f, 1.25f)) : kFar;
        // Where the clip stands upright the body stays by it, however near it holds its hands.
        const float upright = cb::Smooth(l.hips[1] - floor, 0.80f, 0.90f), off = l.Along(l.hips) - anchor[1], most = 0.07f + 0.6f * (1 - upright); if (std::fabs(off) > most) anchor[1] += off > 0 ? off - most : off + most;
        if (at) { const float hold = l.Along(handle), gap = hold - anchor[1], near_ = kNear + (cp::Clamp(hold - l.Along(l.hips), 0, kNear) - kNear) * upright; if (gap > reach) anchor[1] = hold - reach; if (gap < near_) anchor[1] += (gap - near_) * (1 - upright); }
        else { const float gap = l.Along(l.hips) - anchor[1]; if (std::fabs(gap) > 0.12f) anchor[1] += gap > 0 ? gap - 0.12f : gap + 0.12f; }
        depth = cl::Toward(depth, cp::Clamp((kHighest - high) / 0.38f, 0, 1), dt, 0.12f); float ahead = brief ? 0.10f : 0.13f + 0.22f * depth, back = brief ? 0.10f : 0.13f + 0.20f * depth;
        // On one knee, both hands down at the floor: the hips come to 30 to 50 cm, and the foot belongs a shin behind the knee that lies on the floor before them; else that knee is in the floor or out to the side.
        if (part & device_steps::Handwork && up < 0.60f) { const float hip = 0.30f + 0.45f * cp::Clamp(up - 0.10f, 0, 0.45f), knee = std::sqrt(std::fmax(size.thigh * size.thigh - (hip - 0.07f) * (hip - 0.07f), 0.f)); back += (size.calf * 0.97f - knee - 0.075f - back) * depth; }
        // Room for foot and knee before the thing: the hips farther back, then higher.
        if (wall < 1e5f) { ahead = cp::Clamp(wall - 0.19f - anchor[1], -0.05f, ahead);
            for (unsigned k = 0; k < 3; ++k) { const float hip[3] = {0, high + 0.0f, 0}, ankle[3] = {0, size.ankle, ahead}, way[2] = {0, 1}; float knee[3]; KneeOf(size, hip, ankle, way, knee); float much = anchor[1] + knee[2] + 0.07f - wall; if (much <= 0) break;
                const float give = at ? cp::Clamp(anchor[1] - (l.Along(handle) - reach), 0, much) : much; anchor[1] -= give; much -= give; high = std::fmin(kHighest, high + much * 0.8f); } }
        { float at[3]; l.Place(anchor[0], anchor[1], at); spot[0] = at[0]; spot[1] = at[2]; }
        if (lead < 0 && (grips || age > 0.5f)) lead = holds == 1 ? (arm[0].works ? 1 : 0) : l.Along(foot[0].at) >= l.Along(foot[1].at) ? 0 : 1;
        // The body gives way a little to what the hand does: back and down with a pull, over the foot that stands while the other steps, and it never stands quite still.
        const float hand[2] = {grips ? (l.Along(handle) - l.Along(was)) / dt : 0, grips ? std::fabs(handle[1] - was[1]) / dt : 0}, pull = push[0].Step(cp::Clamp(hand[0], -0.9f, 0.9f), 0.25f, dt), effort = push[1].Step(cp::Clamp(std::fabs(hand[0]) + hand[1], 0, 1), 0.30f, dt);
        const int swings = foot[0].t >= 0 ? 0 : foot[1].t >= 0 ? 1 : -1; const float over_ = swings < 0 ? 0.014f * std::sin(clock * 1.53f) : swings ? -0.045f : 0.045f;
        float to[3]; l.Place(anchor[0] + over_, anchor[1] - 0.05f * pull + 0.010f * std::sin(clock * 1.1f + 1), to); to[1] = floor + high - 0.035f * effort - (swings >= 0 ? 0.012f : 0) + 0.004f * std::sin(clock * 1.9f);
        for (unsigned j = 0; j < 3; ++j) { aim[j] = to[j]; hips[j].Step(to[j], j == 1 ? (up < 0.6f && part & device_steps::Handwork ? 0.22f : 0.30f) : 0.26f, dt); }
        // A clip that takes the body up bows it for the camera; with the feet on the floor the same thing is before the eyes, and nobody bows to it.
        const float now = Leans(l) * (part & (device_steps::Handwork | device_steps::Suit) ? 1 - cb::Smooth(up, 1.15f, 1.40f) : 1), bow = 0.06f + 0.34f * depth; lean.Step(cp::Clamp(bow + (cp::Clamp(now, 0, 0.55f) - bow) * (now > bow ? 0.6f : 0) - 0.10f * pull, -0.05f, 0.60f), 0.30f, dt);
        twist.Step(holds == 1 && !brief ? (arm[0].works ? 1.f : -1.f) * (0.12f + 0.10f * cp::Clamp(pull, 0, 1)) : 0, 0.30f, dt); open.Step(lead < 0 ? 0 : (lead ? -1.f : 1.f) * (brief ? 0.05f : 0.08f + 0.14f * depth), 0.35f, dt); nod.Step(at ? 1.f : 0.f, 0.35f, dt);
        // The feet: under these hips, half a step apart, turned out a little.
        const float side = (brief ? 0.095f : 0.11f) + 0.04f * depth, first = lead < 0 ? 0.f : 1.f;
        for (unsigned s = 0; s < 2; ++s) { const bool leads = int(s) == lead; const float one = s ? 1.f : -1.f; float at[3]; l.Place(anchor[0] + one * side, anchor[1] + (leads ? ahead : -back) * first, at); at[1] = floor + size.ankle; for (unsigned j = 0; j < 3; ++j) foot[s].to[j] = at[j]; foot[s].toYaw = l.yaw + one * (leads ? 0.14f : 0.24f + (part & device_steps::Handwork ? -0.14f : 0.26f) * depth); }
        if (lead >= 0) Walk(dt, age < 1.2f ? 0.06f : 0.15f, brief ? 0.27f : 0.33f); else Walk(dt, 9, 0.3f);
        Unused(l, dt, holds, brief); }

    // The use is over: back to where the game has the body, which comes up from the clip's height by itself.
    void Home(const Look& l, float dt) {
        depth = cl::Toward(depth, 0, dt, 0.15f); const float to[3] = {l.hips[0], l.hips[1], l.hips[2]}; for (unsigned j = 0; j < 3; ++j) hips[j].Step(to[j], j == 1 ? 0.32f : 0.22f, dt);
        lean.Step(Leans(l), 0.28f, dt); for (auto* s : {&twist, &open, &nod, &push[0], &push[1]}) s->Step(0, 0.25f, dt);
        for (unsigned s = 0; s < 2; ++s) { for (unsigned j = 0; j < 3; ++j) foot[s].to[j] = l.foot[s][j]; foot[s].to[1] = std::fmax(foot[s].to[1], floor + size.ankle - 0.01f); foot[s].toYaw = l.heading[s]; }
        Walk(dt, 0.03f, 0.27f); Unused(l, dt, 0, true); }

    // One foot at a time (as copy_life.h does it on the spot): it goes in an arc to where it belongs by then, the other comes along.
    void Walk(float dt, float least, float seconds) {
        float need[2];
        for (unsigned s = 0; s < 2; ++s) { auto& f = foot[s]; if (f.t >= 0) { f.t += dt / f.seconds; const float t = cp::Clamp(f.t, 0, 1), k = cl::Ease(t); for (unsigned j = 0; j < 3; ++j) { f.aim[j] = cl::Toward(f.aim[j], f.to[j], dt, 0.07f); f.at[j] = f.from[j] + (f.aim[j] - f.from[j]) * k; } f.aimYaw += cl::Wrap(f.toYaw - f.aimYaw) * (1 - std::exp(-dt / 0.07f)); f.yaw = f.fromYaw + cl::Wrap(f.aimYaw - f.fromYaw) * k; f.lift = std::sin(cl::kPi * t) * cp::Clamp(0.035f + 0.15f * f.far_, 0.04f, 0.10f);
                f.heel = t < 0.5f ? std::sin(2 * cl::kPi * t) * cp::Clamp(f.far_ * 1.6f, 0.1f, 0.5f) : -std::sin(2 * cl::kPi * (t - 0.5f)) * cp::Clamp(f.far_ * 0.5f, 0, 0.15f); if (f.t >= 1) { f.t = -1; f.lift = f.heel = 0; ++f.steps; ++steps; } }
            else f.at[1] = cl::Toward(f.at[1], f.to[1], dt, 0.08f);
            need[s] = std::fmax(std::hypot(f.to[0] - f.at[0], f.to[2] - f.at[2]) / least, std::fabs(cl::Wrap(f.toYaw - f.yaw)) / (least < 0.1f ? 0.35f : 0.6f));
            if (least < 8) { const float hip[3] = {hips[0].x, hips[1].x, hips[2].x}, far_ = std::hypot(f.at[0] - hip[0], f.at[2] - hip[2]); if (std::hypot(far_ - 0.03f, hip[1] - f.at[1]) > size.Leg() + 0.02f && need[s] * least > 0.05f) need[s] = std::fmax(need[s], 1.5f); } }
        const bool still = foot[0].t < 0 && foot[1].t < 0, late = (foot[0].t < 0 || foot[0].t > 0.85f) && (foot[1].t < 0 || foot[1].t > 0.85f); int s = -1;
        if (next >= 0 && late && foot[next].t < 0) { if (need[next] * least > 0.045f || need[next] > 1) s = next; next = -1; } else if (still && (need[0] > 1 || need[1] > 1)) { s = need[0] >= need[1] ? 0 : 1; next = 1 - s; }
        if (s >= 0) { auto& f = foot[s]; f.t = 0; for (unsigned j = 0; j < 3; ++j) { f.from[j] = f.at[j]; f.aim[j] = f.to[j]; } f.aimYaw = f.toYaw; f.fromYaw = f.yaw; f.far_ = std::hypot(f.to[0] - f.at[0], f.to[2] - f.at[2]); f.seconds = cp::Clamp(seconds * (0.7f + f.far_), 0.20f, 0.38f); } }

    // The arm that does nothing. On the panel beside the device when that is within reach, on the raised knee when it is deep down, else bent before the body, and it
    // goes back as the other one goes out.
    void Unused(const Look& l, float dt, unsigned holds, bool brief) {
        const float hip[3] = {hips[0].x, hips[1].x, hips[2].x};
        for (unsigned s = 0; s < 2; ++s) { auto& a = arm[s]; const float one = s ? 1.f : -1.f, up = hip[1] - floor; a.since += dt; float at[3], finger[3], palm[3];
            const float now[3] = {l.Aside(l.hand[s]) - l.Aside(l.hips), l.hand[s][1] - l.hips[1], l.Along(l.hand[s]) - l.Along(l.hips)}; if (!a.set || a.work >= 1) { a.set = true; for (unsigned j = 0; j < 4; ++j) a.turn[j] = l.turn[s][j]; a.at[0].Set(l.Aside(l.hand[s]) - l.Aside(hip)); a.at[1].Set(l.hand[s][1] - hip[1]); a.at[2].Set(l.Along(l.hand[s]) - l.Along(hip)); if (a.work >= 1) { a.rest = Rest::Bent; a.since = 0; continue; } }
            const float shoulder[3] = {one * 0.155f, 0.46f, 0.46f * std::sin(lean.x)}; float spot[3]; const bool panel = l.uses && !brief && Panel(l, s, hip, shoulder, spot); float knee[3]; Raised(l, s, knee); const bool thigh = l.uses && !brief && int(s) == lead && up < 0.70f && foot[s].t < 0 && knee[1] > floor + 0.34f;
            const Rest want = thigh ? Rest::Knee : panel && std::fabs(hips[0].v) + std::fabs(hips[2].v) < (a.rest == Rest::Panel ? 0.6f : 0.12f) ? Rest::Panel : Rest::Bent;
            if (want != a.rest && (a.since > 0.5f || want == Rest::Bent) && (want == Rest::Bent || age > 0.4f)) { a.rest = want; a.since = 0; }
            if (!l.uses) { for (unsigned j = 0; j < 3; ++j) at[j] = now[j]; finger[0] = 0; finger[1] = -1; finger[2] = 0.05f; palm[0] = -one; palm[1] = palm[2] = 0; }
            else if (a.rest == Rest::Panel && panel) { for (unsigned j = 0; j < 3; ++j) at[j] = spot[j]; finger[0] = one * 0.25f; finger[1] = 1; finger[2] = 0.12f; palm[0] = 0; palm[1] = 0; palm[2] = 1; }
            else if (a.rest == Rest::Knee) { at[0] = l.Aside(knee) - l.Aside(hip) + one * 0.01f; at[1] = knee[1] - hip[1] + 0.085f; at[2] = l.Along(knee) - l.Along(hip) - 0.075f; finger[0] = -one * 0.15f; finger[1] = -0.28f; finger[2] = 1; palm[0] = 0; palm[1] = -1; palm[2] = -0.2f; }
            else { const float bend = brief ? 0.25f : cp::Clamp(0.55f + 0.6f * depth, 0, 1), out = grips && holds == 1 ? cp::Clamp(l.Along(handle) - l.Along(hip) - 0.46f, -0.10f, 0.10f) : 0;
                at[0] = one * (0.245f - 0.055f * bend); at[1] = -0.05f + 0.19f * bend + 0.02f * std::sin(clock * 1.7f + one); at[2] = 0.05f + 0.20f * bend - 0.7f * out - 0.06f * push[0].x + 0.46f * std::sin(lean.x) * 0.5f; finger[0] = -one * 0.45f * bend; finger[1] = -1 + 0.75f * bend; finger[2] = 0.15f + 0.75f * bend; palm[0] = -one; palm[1] = -0.35f * bend; palm[2] = 0; }
            for (unsigned j = 0; j < 3; ++j) if (snap) a.at[j].Set(at[j]); else a.at[j].Step(at[j], a.rest == Rest::Bent ? 0.34f : 0.30f, dt); float turn[4]; if (l.uses) Turned(s, finger, palm, turn); else for (unsigned j = 0; j < 4; ++j) turn[j] = l.turn[s][j]; cp::Blend(a.turn, turn, snap ? 1 : 1 - std::exp(-dt / 0.12f), a.turn); } }
    // A hand by where its fingers and its palm look: +x along the fingers, the palm +y on the left and -y on the right hand (measured on the standing body).
    static void Turned(unsigned s, const float finger[3], const float palm[3], float q[4]) {
        float x[3], y[3], z[3]; const float l = std::fmax(cp::Length(finger), 1e-4f); for (unsigned j = 0; j < 3; ++j) x[j] = finger[j] / l; const float dot = palm[0] * x[0] + palm[1] * x[1] + palm[2] * x[2], one = s ? -1.f : 1.f; for (unsigned j = 0; j < 3; ++j) y[j] = (palm[j] - dot * x[j]) * one; const float n = std::fmax(cp::Length(y), 1e-4f); for (float& v : y) v /= n;
        z[0] = x[1] * y[2] - x[2] * y[1]; z[1] = x[2] * y[0] - x[0] * y[2]; z[2] = x[0] * y[1] - x[1] * y[0];
        const float ex[3] = {1, 0, 0}, ey[3] = {0, 1, 0}; float a[4], t[3], b[4]; cp::Between(ex, x, a); bones::Rotate(a, ey, t); (void)z; cp::Between(t, y, b); bones::Mul(b, a, q); }
    bool Panel(const Look& l, unsigned s, const float hip[3], const float shoulder[3], float out[3]) const {
        if (!l.seen) return false; const unsigned k = s ? 3 : 0; const auto* a = l.seen->ahead; const float low = a[3 * 4 + k], high = a[4 * 4 + k], beside = a[3 * 4 + (s ? 2 : 1)]; if (low > copy_tape::kRayM - 0.01f || std::fabs(low - high) > 0.05f || std::fabs(low - beside) > 0.08f) return false;
        const float one = s ? 1.f : -1.f, at = l.Along(l.seen->from) + low - 0.055f - l.Along(hip); out[0] = one * 0.31f; out[1] = cp::Clamp(shoulder[1] - 0.16f, 0.98f - (hip[1] - floor), 1.22f - (hip[1] - floor)); out[2] = at;
        const float d[3] = {out[0] - shoulder[0], out[1] - shoulder[1], out[2] - shoulder[2]}, far_ = cp::Length(d); return far_ < (arm[s].rest == Rest::Panel ? 0.52f : 0.48f) && out[2] > shoulder[2] + 0.14f; }
    void Raised(const Look& l, unsigned s, float out[3]) const { const auto& f = foot[s]; float hip[3], ankle[3]; Joint(l, s, hip); Ankle(f, f.heel + f.raised, ankle); const float way[2] = {std::sin(f.yaw), std::cos(f.yaw)}; KneeOf(size, hip, ankle, way, out); }
};

// What of the skeleton stays the same: how a foot stands flat, and the fingers of a hand at rest as last seen on the walking body.
struct Flat { Size size; bool ok = false, boots = false, flat[2]{}, seen[2]{}; float foot[2][4]{}, toe[2][3]{}; Trs relaxed[2][32]{};
    // Of the partner as it stands: both soles on the floor (root: how high that is). The skeleton's own rest pose lies on another axis and says nothing about it.
    void Watch(const cb::Rig& r, const Trs* pose, float floor) {
        for (unsigned s = 0; s < 2; ++s) { const auto &f = pose[r.low.foot[s]], &t = pose[r.low.toe[s]]; const float d[3] = {t.t[0] - f.t[0], t.t[1] - f.t[1], t.t[2] - f.t[2]};
            const bool shoe = std::fabs(f.t[1] - floor - kAnkle) < 0.025f && std::fabs(d[1] + 0.06f) < 0.02f, boot = !shoe && std::fabs(f.t[1] - floor - kBootAnkle) < 0.015f && std::fabs(d[1] + kBootDown) < 0.02f;
            if ((shoe || boot) && std::hypot(d[0], d[2]) > 0.10f) { boots = boot; float q[4]; cp::AxisQuat(1, -std::atan2(d[0], d[2]), q); bones::Mul(q, f.q, foot[s]); bones::Rotate(q, d, toe[s]); flat[s] = true; } }
        ok = flat[0] && flat[1]; const auto& a = r.arms[1]; Size z{cb::Apart(pose[r.limbs.thigh[1]], pose[r.limbs.calf[1]]), cb::Apart(pose[r.limbs.calf[1]], pose[r.low.foot[1]]), cb::Apart(pose[a.arm], pose[a.fore]) + cb::Apart(pose[a.fore], pose[a.hand])}; if (boots) { z.ankle = kBootAnkle; z.down = kBootDown; z.ball = kBootBall; }
        if (z.thigh > 0.35f && z.thigh < 0.6f && z.calf > 0.3f && z.calf < 0.6f && z.arm > 0.4f && z.arm < 0.75f) size = z; else ok = false;
        for (unsigned s = 0; s < 2; ++s) { const int hand = r.arms[s].hand; unsigned n = 0; for (unsigned i = unsigned(hand) + 1; i < r.count && n < 32; ++i) { int p = r.parents[i]; while (p > hand) p = r.parents[p]; if (p != hand) break; relaxed[s][n++] = cb::LocalOf(r, pose, i); } seen[s] = n > 10; } }
};

// The pose: `out` is today's and becomes the new one. Hands that work end exactly where they were.
inline void Apply(const cb::Rig& r, const Flat& flat, const Worker& k, const Look& l, const float m[16], Trs* out) {
    if (!k.on || !flat.ok) return; if (k.raise != 0) cb::Move(r, out, 0, k.raise, 0); if (!(k.w > 0 || k.wf > 0)) return; static thread_local Trs was[bones::MaxBones]; std::memcpy(was, out, r.count * sizeof(Trs)); const float w = k.w; float q[4], a[4];
    { const float to[3] = {k.hips[0].x, k.hips[1].x, k.hips[2].x}; float at[3]; ToModel(m, to, at); const float* h = was[r.low.hips].t; cb::Move(r, out, (at[0] - h[0]) * w, (at[1] - h[1]) * w, (at[2] - h[2]) * w); }
    // Trunk: the hips open towards the foot behind, the back bows from hips and waist, the shoulder of the hand that works goes with it.
    const float bow = (k.lean.x - Worker::Leans(l)) * w, open = k.open.x * w, twist = k.twist.x * w;
    // The pelvis stays nearly level (tipped with the back it sticks out behind); the back rounds from the waist to between the shoulder blades.
    int chain[6]; unsigned links = 0; for (int i = r.parents[r.arms[0].shoulder]; i >= r.low.spine && links < 6; i = r.parents[i]) chain[links++] = i;
    const auto round_ = [&](float pitch, float yaw) { for (unsigned i = 0; i < links; ++i) { float p[4], y[4], b[4]; cp::AxisQuat(0, pitch / float(links), p); cp::AxisQuat(1, yaw / float(links), y); bones::Mul(y, p, b); cp::Turn(out, r.count, r.parents, chain[links - 1 - i], b); } };
    cp::AxisQuat(0, bow * 0.08f - 0.10f * k.depth * w, a); { float b[4]; cp::AxisQuat(1, open, b); bones::Mul(b, a, q); } cp::Turn(out, r.count, r.parents, r.low.hips, q);
    round_(bow * 0.92f + 0.10f * k.depth * w, twist - open);
    // What an arm still lacks to its hand: a little more bow, then the whole body. The newer parts reach with both arms far apart: after the one that lacks more
    // the body would hop from side to side (8 cm at the hatch of the self-destruct), so it goes by both.
    const bool hands = (PartOf(l.leaf, 0) & (device_steps::Handwork | device_steps::Suit)) != 0;
    const auto lacks = [&](float far_[3]) { float most = 0, both[3]{}; for (unsigned s = 0; s < 2; ++s) { const float work = cl::Ease(k.arm[s].work); if (!(work > 0)) continue; const auto &h = was[r.arms[s].hand].t, &t = out[r.arms[s].arm].t; const float d[3] = {h[0] - t[0], h[1] - t[1], h[2] - t[2]}, much = (cp::Length(d) - k.size.arm * kUsed) * work * w; if (much > 0) for (unsigned j = 0; j < 3; ++j) both[j] += d[j] / cp::Length(d) * much; if (much > most) { most = much; for (unsigned j = 0; j < 3; ++j) far_[j] = d[j] / cp::Length(d); } }
        if (const float l_ = cp::Length(both); hands && l_ > 1e-4f) for (unsigned j = 0; j < 3; ++j) far_[j] = both[j] / l_; return most; };
    // Straight below the shoulder a bow brings a hand no nearer: there the whole body goes. For the newer parts one passes into the other, or kneeling down has a jump of 8 cm in it.
    const auto bows = [&](const float d[3]) { return hands ? cb::Smooth(d[2], 0.02f, 0.40f) : d[2] < 0.2f ? 0.f : 1.f; };
    float extra = 0, way[3]{}; for (unsigned round = 0; round < 3; ++round) { const float much = lacks(way); if (much < 0.002f || !(bows(way) > 0)) break; const float by = cp::Clamp(much * 1.5f * bows(way), 0, (hands ? 0.22f + 0.40f * k.depth : 0.22f) - extra); if (by <= 0) break; extra += by; round_(by, 0); }
    for (unsigned round = 0; round < 3; ++round) { const float much = lacks(way); if (much < 0.001f) break; cb::Move(r, out, way[0] * much, way[1] * much, way[2] * much); }
    // It looks at what it does; else where it looked.
    { const auto& head = out[r.low.head]; float at[3]; ToModel(m, k.handle, at); const float keeps = cb::Ahead(was[r.low.head]), wants = k.grips ? std::atan2(at[1] - head.t[1] - 0.08f, std::fmax(at[2] - head.t[2], 0.20f)) * 0.55f : keeps, by = cp::Clamp(keeps + (wants - keeps) * k.nod.x - cb::Ahead(head), -0.6f, 0.6f) * w;
        cp::AxisQuat(0, -by * 0.4f, a); { float b[4]; cp::AxisQuat(1, -twist * 0.5f, b); bones::Mul(b, a, q); } cp::Turn(out, r.count, r.parents, r.low.neck, q); cp::AxisQuat(0, -by * 0.6f, a); { float b[4]; cp::AxisQuat(1, -twist * 0.5f, b); bones::Mul(b, a, q); } cp::Turn(out, r.count, r.parents, r.low.head, q); }
    // Legs: the feet where they stand, the knees over the toes; a heel comes up when the shin has to lean farther than an ankle gives; the hips come down by what a leg lacks.
    struct Goal { float at[3], turn[4], way[3]; } goal[2];
    const auto place = [&](unsigned s, float heel, Goal& g) { const auto& f = k.foot[s]; const float yaw = f.yaw - l.yaw; float turn[4], flat_[4], up[4], toe[3], d[3], ball[3], at[3]; cp::AxisQuat(1, yaw, turn); bones::Rotate(turn, flat.toe[s], toe); const float spot[3] = {f.at[0], f.at[1] + f.lift, f.at[2]}; ToModel(m, spot, at);
        for (unsigned j = 0; j < 3; ++j) { ball[j] = at[j] + toe[j]; d[j] = -toe[j]; } float tip[4]; cp::AxisQuat(0, heel, tip); bones::Mul(turn, tip, up); const float undo[4] = {-turn[0], -turn[1], -turn[2], turn[3]}; float whole[4]; bones::Mul(up, undo, whole); float e[3]; bones::Rotate(whole, d, e);
        bones::Mul(turn, flat.foot[s], flat_); float full[4]; bones::Mul(whole, flat_, full); const auto& c = was[r.low.foot[s]]; for (unsigned j = 0; j < 3; ++j) g.at[j] = c.t[j] + (ball[j] + e[j] - c.t[j]) * k.wf; cp::Blend(c.q, full, w * k.wf, g.turn); g.way[0] = std::sin(yaw); g.way[1] = 0; g.way[2] = std::cos(yaw); };
    const auto misses = [&](unsigned s) { const auto& h = out[r.limbs.thigh[s]].t; const float x = goal[s].at[0] - h[0], z = goal[s].at[2] - h[2], high = std::sqrt(cp::Clamp(k.size.Leg() * k.size.Leg() - x * x - z * z, 0, 9)); return h[1] - goal[s].at[1] - high; };
    float lack = 0;
    for (unsigned s = 0; s < 2; ++s) { float heel = k.foot[s].heel + k.foot[s].raised; place(s, heel, goal[s]);
        for (unsigned round = 0; round < 2; ++round) if (const float much = misses(s); much > 0 && heel < 0.75f) { heel = std::fmin(0.75f, heel + much / 0.13f); place(s, heel, goal[s]); }
        lack = std::fmax(lack, misses(s)); }
    if (lack > 0) cb::Move(r, out, 0, -std::fmin(lack, 0.25f) * std::fmax(w, k.wf), 0);
    for (unsigned round = 0; round < 4; ++round) { const float much = lacks(way); if (much < 0.002f || !(bows(way) > 0)) break; const float by = cp::Clamp(much * 1.7f * bows(way), 0, (hands ? 0.45f + 0.35f * k.depth : 0.45f) - extra); if (by <= 0) break; extra += by; round_(by, 0); }
    for (unsigned s = 0; s < 2; ++s) { const cp::Arm leg{r.limbs.thigh[s], r.limbs.thigh[s], r.limbs.calf[s], r.low.foot[s], -1}; const auto& c = was[leg.fore].t; const auto &h = out[leg.arm].t; float knee[3], old[3]; for (unsigned j = 0; j < 3; ++j) { old[j] = c[j] - (was[leg.arm].t[j] + was[leg.hand].t[j]) * 0.5f; } old[2] += 0.05f; const float size = std::fmax(cp::Length(old), 1e-3f);
        for (unsigned j = 0; j < 3; ++j) knee[j] = (h[j] + goal[s].at[j]) * 0.5f + (old[j] / size * (1 - w) + goal[s].way[j] * w) * 0.5f; cp::Solve(out, r.count, r.parents, leg, goal[s].at, knee, goal[s].turn); }
    // Arms.
    // Hands that come and go hang between two things they do: an elbow asked for below the shoulder has no side then and swings through to the front (the weapon scanner, 42 cm in a frame).
    // A stand-in's hand is where its owner's is, off its arm (copy_standin.h Make): back on the wrist first, the arm is measured by it.
    if (PartOf(l.leaf, 0) & device_steps::Suit) for (const auto& arm : r.arms) { const auto want = bones::Compose(out[r.parents[arm.hand]], r.reference[arm.hand]); const float by[3] = {want.t[0] - out[arm.hand].t[0], want.t[1] - out[arm.hand].t[1], want.t[2] - out[arm.hand].t[2]}; if (cp::Length(by) < 0.02f) continue;
        bool below[bones::MaxBones]{}; for (unsigned i = unsigned(arm.hand); i < r.count; ++i) { below[i] = int(i) == arm.hand || (r.parents[i] >= 0 && below[r.parents[i]]); if (below[i]) for (unsigned j = 0; j < 3; ++j) out[i].t[j] += by[j]; } }
    for (unsigned s = 0; s < 2; ++s) { const auto& arm = r.arms[s]; const auto& u = k.arm[s]; const float one = s ? 1.f : -1.f, work = cl::Ease(u.work), mine = (1 - work) * w; const auto& t = out[arm.arm].t; const auto& hand = was[arm.hand];
        const float old[3] = {t[0] + was[arm.fore].t[0] - was[arm.arm].t[0], t[1] + was[arm.fore].t[1] - was[arm.arm].t[1], t[2] + was[arm.fore].t[2] - was[arm.arm].t[2]}, hint[3] = {t[0] + one * (hands ? 0.30f : 0.17f), t[1] - (hands ? 0.27f : 0.35f), hands ? t[2] - 0.13f : t[2] - 0.09f * (1 - work) + 0.02f * work}; float elbow[3]; for (unsigned j = 0; j < 3; ++j) elbow[j] = old[j] + (hint[j] - old[j]) * w;
        if (mine < 0.001f) { cp::Solve(out, r.count, r.parents, arm, hand.t, elbow, hand.q); bool below[bones::MaxBones]{}; below[arm.hand] = true; out[arm.hand] = hand; for (unsigned i = unsigned(arm.hand) + 1; i < r.count; ++i) { const int p = r.parents[i]; below[i] = p >= 0 && below[p]; if (below[i]) out[i] = was[i]; } continue; }
        const float* h = out[r.low.hips].t; const float at[3] = {h[0] + u.at[0].x, h[1] + u.at[1].x, h[2] + u.at[2].x}; float to[3], turn[4]; for (unsigned j = 0; j < 3; ++j) to[j] = hand.t[j] + (at[j] - hand.t[j]) * mine; cp::Blend(hand.q, u.turn, mine, turn); cp::Solve(out, r.count, r.parents, arm, to, elbow, turn);
        unsigned n = 0; for (unsigned i = unsigned(arm.hand) + 1; i < r.count && n < 32; ++i) { int p = r.parents[i]; while (p > arm.hand) p = r.parents[p]; if (p != arm.hand) break; auto local = cb::LocalOf(r, was, i); if (int(i) != arm.weapon && flat.seen[s]) cp::Blend(local.q, flat.relaxed[s][n].q, mine, local.q); ++n; out[i] = bones::Compose(out[r.parents[i]], local); } }
}

// A tool that is put away for a moment. Where its user needs both hands (the door brace, seconds 7.5 to 11.6) the clip leaves the bone the tool hangs on behind
// and below the camera, half a metre from the hand, and brings the hand back to it at the end: out of its user's sight, in the air for everybody else. As
// far as that bone is from its hand it goes to the belt over that hip; the way the tool lies stays the clip's.
constexpr float kBeltAside = 0.185f, kBeltUp = -0.05f, kBeltAhead = -0.075f, kInHandM = 0.20f, kAwayM = 0.36f;
inline float ToBelt(const cb::Rig& r, Trs* pose) {
    float most = 0; for (unsigned s = 0; s < 2; ++s) { const auto& a = r.arms[s]; if (a.weapon < 0 || !bones::Valid(pose[a.weapon]) || !bones::Valid(pose[a.hand])) continue; const float far_ = cb::Smooth(cb::Apart(pose[a.weapon], pose[a.hand]), kInHandM, kAwayM); if (!(far_ > 0)) continue;
        const float* h = pose[r.low.hips].t; const float belt[3] = {h[0] + (s ? kBeltAside : -kBeltAside), h[1] + kBeltUp, h[2] + kBeltAhead}; for (unsigned j = 0; j < 3; ++j) pose[a.weapon].t[j] += (belt[j] - pose[a.weapon].t[j]) * far_; most = std::fmax(most, far_); }
    return most; }

// Without the game: a tape's frames through the same steps (tools/steps_lab.cpp, tools/test_copy_work.cpp).
struct Lab { Worker worker; Flat flat; double at = 0; bool first = true; Look look;
    void Frame(const copy_tape::Frame& f, const cb::Rig& r, Trs* pose) {
        for (unsigned i = 0; i < r.count; ++i) pose[i].t[1] += f.ground;                 // with it the drawn body is not lifted or lowered by the ground's step (copy_pose.cpp GroundStep)
        const float dt = first ? 0 : float((f.at - at) / 1000); at = f.at; first = false; look = LookAt(r, pose, f.m, f.seen, f.leaf, f.clipAt < kOverMs, f.cut != 0, f.level);
        if (!worker.on && !f.item && f.clipAt > 1500) flat.Watch(r, pose, f.level - f.m[13]); worker.size = flat.size; if (flat.ok) worker.Step(look, dt); Apply(r, flat, worker, look, f.m, pose); }
};
}  // namespace aimp::copy_work
