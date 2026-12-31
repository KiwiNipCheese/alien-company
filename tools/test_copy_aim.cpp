// The partner's gun against its owner's look (src/game/copy_aim.h): look -> barrel over the whole range, both hands on the gun, no jump, nothing without a gun.
#include "game/copy_aim.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp;
namespace cp = copy_pose; using bones::Trs;
// A person of the bones that count, measured on the partner's body aiming a revolver (metres; x right, y up, z ahead); own axes are the model's.
enum { Root, Hips, Sp0, Sp1, Sp2, Sp3, Neck, Head, LSh, LArm, LFore, LHand, LGun, RSh, RArm, RFore, RHand, RGun, Foot, N };
static const int16_t up[N] = {-1, Root, Hips, Sp0, Sp1, Sp2, Sp3, Neck, Sp3, LSh, LArm, LFore, LHand, Sp3, RSh, RArm, RFore, RHand, Root};
static const cp::Arm arms[2] = {{LSh, LArm, LFore, LHand, LGun}, {RSh, RArm, RFore, RHand, RGun}};
static cp::Pivot pivots[cp::MaxPivots];
static const float ahead[3] = {0, 0, 1};
constexpr float kDeg = 57.29578f;
struct Pose { Trs b[N]; };
static float Apart(const float a[3], const float b[3]) { const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; return cp::Length(d); }
static float Turned(const float a[4], const float b[4]) { float d = 0; for (int j = 0; j < 4; ++j) d += a[j] * b[j]; return 2 * std::acos(cp::Clamp(std::fabs(d), 0, 1)) * kDeg; }
static Pose Stand(bool gunUp, bool two = true) {
    static const float at[N][3] = {{0, 0, 0}, {0, 0.92f, -0.10f}, {0, 1.02f, -0.10f}, {0, 1.12f, -0.11f}, {0, 1.22f, -0.12f}, {0, 1.32f, -0.13f}, {0, 1.47f, -0.12f}, {0, 1.57f, -0.08f},
        {-0.03f, 1.42f, -0.12f}, {-0.12f, 1.41f, -0.16f}, {-0.15f, 1.13f, -0.16f}, {-0.16f, 0.87f, -0.12f}, {-0.16f, 0.79f, -0.10f}, {0.03f, 1.42f, -0.12f}, {0.12f, 1.41f, -0.16f}, {0.15f, 1.13f, -0.16f}, {0.16f, 0.87f, -0.12f}, {0.16f, 0.79f, -0.10f}, {0.1f, 0.06f, 0}};
    Pose p; for (int i = 0; i < N; ++i) for (int j = 0; j < 3; ++j) p.b[i].t[j] = at[i][j];
    const float gun[3] = {0.14f, 1.39f, 0.28f}, help[3] = {0.08f, 1.38f, 0.27f}, elbow[2][3] = {{-0.2f, 1.2f, 0}, {0.3f, 1.2f, 0}}, none[4] = {0, 0, 0, 1};
    if (gunUp) { cp::Solve(p.b, N, up, arms[1], gun, elbow[1], none); if (two) cp::Solve(p.b, N, up, arms[0], help, elbow[0], none); }
    return p; }
static cp::Aiming Look(float up_, float yaw = 0, float weight = 1) { cp::Aiming a; a.pitch = up_ / kDeg; a.yaw = yaw / kDeg; a.up = weight; return a; }
static float Today(float deg) { return cp::Clamp(deg / kDeg * cp::kPitchShare, -cp::kPitchDown, cp::kPitchUp); }
static void Now(Pose& p, const cp::Aiming& a, float lean = 0, float hang = 0) { cp::AimBend(p.b, N, up, pivots, cp::MaxPivots, Today(a.pitch * kDeg), lean, arms, true, Neck, Head, ahead, hang, a); }
static void Barrel(const Pose& p, int bone, float out[2]) { cp::AxisOf(p.b[bone].q, 2, out); float v[3] = {}; cp::AxisOf(p.b[bone].q, 2, v); cp::Angles(v, out); out[0] *= kDeg; out[1] *= kDeg; }
static bool Same(const Pose& a, const Pose& b) { return !std::memcmp(&a, &b, sizeof a); }

static void Table() {
    const Pose level = Stand(true); const auto hold = bones::Relative(level.b[RHand], level.b[LHand]), gun = bones::Relative(level.b[RHand], level.b[RGun]);
    std::puts("  look | before | now | face");
    for (int deg = -76; deg <= 76; deg += 4) for (const float hang : {0.f, 1.f}) {
        Pose old = level; cp::Bend(old.b, N, up, pivots, cp::MaxPivots, Today(float(deg)), 0); float was[2], is[2], face[2];
        Barrel(old, RGun, was); assert(std::fabs(was[0]) < 7.5f);                                             // the fault: a tenth of the look, 7 degrees at most
        Pose p = level; Now(p, Look(float(deg)), 0, hang); Barrel(p, RGun, is); Barrel(p, Head, face);
        if (!hang && deg % 20 == 0) std::printf("  %4d | %5.1f | %5.1f | %5.1f\n", deg, was[0], is[0], face[0]);
        assert(std::fabs(is[0] - deg) < 0.5f && std::fabs(is[1]) < 1.f);                                       // the barrel: where its owner looks
        assert(std::fabs(face[0] - deg) < (hang ? 26.f : 1.f));                                                // the face too, as far as the neck goes
        const auto h = bones::Relative(p.b[RHand], p.b[LHand]), g = bones::Relative(p.b[RHand], p.b[RGun]);
        assert(Apart(h.t, hold.t) < 0.002f && Turned(h.q, hold.q) < 0.5f && Apart(g.t, gun.t) < 0.0005f && Turned(g.q, gun.q) < 0.1f);      // both hands on it as before
        for (int i = 1; i < N; ++i) { assert(bones::Valid(p.b[i])); if (i != Sp0 && i != Hips) assert(std::fabs(Apart(p.b[i].t, p.b[up[i]].t) - Apart(level.b[i].t, level.b[up[i]].t)) < 0.002f); }      // no bone longer or shorter
        for (const int i : {int(Root), int(Hips), int(Foot)}) assert(Apart(p.b[i].t, level.b[i].t) == 0);      // hips and legs stay
        assert(Apart(p.b[RHand].t, p.b[Head].t) > 0.25f && p.b[RHand].t[2] > p.b[Sp0].t[2] + 0.10f - (deg > 0 ? 0.2f : 0));      // neither in its face nor in its belly
    }
}
// The space suit: its clip holds the gun low. Raised to the look at every angle, both hands still on it; without the suit not a bit changes; a gun on its way up is left alone.
static void Low() {
    for (const float low : {-30.f, -25.f, -10.f, 0.f}) for (int deg = -60; deg <= 60; deg += 20) {
        Pose p = Stand(true); float lay[4], down[4], turn[4]; cp::AxisQuat(1, -90 / kDeg, lay); cp::AxisQuat(0, -low / kDeg, down); bones::Mul(down, lay, turn); std::memcpy(p.b[RGun].q, turn, sizeof turn);      // the barrel is the bone's +x, as in the game
        const auto barrel = [](const Pose& o, float out[2]) { float v[3]; cp::AxisOf(o.b[RGun].q, cp::kBarrel, v); cp::Angles(v, out); out[0] *= kDeg; out[1] *= kDeg; };
        float is[2]; barrel(p, is); assert(std::fabs(is[0] - low) < 0.5f && std::fabs(is[1]) < 0.5f);
        const auto hold = bones::Relative(p.b[RHand], p.b[LHand]); Pose plain = p, suited = p; auto a = Look(float(deg)); Now(plain, a); a.level = true; Now(suited, a);
        barrel(plain, is); assert(std::fabs(is[0] - (low + deg)) < 1.f); barrel(suited, is); assert(std::fabs(is[0] - (deg - 1)) < 1.2f && std::fabs(is[1]) < 8.f);
        const auto h = bones::Relative(suited.b[RHand], suited.b[LHand]); assert(Apart(h.t, hold.t) < 0.003f && Turned(h.q, hold.q) < 0.7f); for (int i = 1; i < N; ++i) assert(bones::Valid(suited.b[i])); }
    // Crouched with a long gun: hands and gun 40 degrees low, the hands 65 below the shoulders. Level all the same; the jumpsuit is left as it was; a gun that points at the floor hangs.
    for (const float low : {-40.f, -89.f}) { Pose p = Stand(false); const float gun[3] = {0.12f, 1.41f - 0.36f, -0.16f + 0.17f}, help[3] = {0.02f, 1.41f - 0.33f, -0.16f + 0.27f}, elbow[2][3] = {{-0.3f, 1.2f, -0.2f}, {0.3f, 1.2f, -0.2f}}, none[4] = {0, 0, 0, 1};
        cp::Solve(p.b, N, up, arms[1], gun, elbow[1], none); cp::Solve(p.b, N, up, arms[0], help, elbow[0], none); float lay[4], down[4], turn[4]; cp::AxisQuat(1, -90 / kDeg, lay); cp::AxisQuat(0, -low / kDeg, down); bones::Mul(down, lay, turn); std::memcpy(p.b[RGun].q, turn, sizeof turn);
        auto a = Look(0); a.level = true; Pose suited = p; Now(suited, a); float v[3], is[2]; cp::AxisOf(suited.b[RGun].q, cp::kBarrel, v); cp::Angles(v, is); is[0] *= kDeg; std::printf("  held %.0f: %.1f\n", low, is[0]); if (low > -50) assert(std::fabs(is[0] + 1) < 1.5f); else assert(is[0] < -60 && suited.b[RHand].t[1] < 1.2f); }
    { Pose p = Stand(true), as = p; auto a = Look(20, 0, 0); a.level = true; Now(p, a); cp::Bend(as.b, N, up, pivots, cp::MaxPivots, Today(20), 0); assert(Same(p, as)); }      // no gun up: nothing
    { float lay[4], down[4], turn[4], out[4]; cp::AxisQuat(1, -90 / kDeg, lay); cp::AxisQuat(0, 80 / kDeg, down); bones::Mul(down, lay, turn); cp::Level(turn, out); assert(std::fabs(out[3]) > 0.9999f); }
}
static void Beside() {
    for (int deg = -40; deg <= 40; deg += 10) for (int pitch : {-40, 0, 40}) { Pose p = Stand(true); Now(p, Look(float(pitch), float(deg))); float is[2]; Barrel(p, RGun, is); assert(std::fabs(is[0] - pitch) < 0.5f && std::fabs(is[1] - deg) < 0.8f); }
    for (const float lean : {-cp::kLean, cp::kLean}) for (int pitch : {-60, 0, 60}) { Pose p = Stand(true); Now(p, Look(float(pitch)), lean); float is[2]; Barrel(p, RGun, is); assert(std::fabs(is[0] - pitch) < 0.5f && std::fabs(is[1]) < 0.8f); }      // it leans round a corner
}
static void NoGun() {
    for (const bool gun : {false, true}) for (int deg : {-76, -30, 0, 45, 76}) { Pose a = Stand(gun), b = a; cp::Bend(a.b, N, up, pivots, cp::MaxPivots, Today(float(deg)), 0.2f); Now(b, Look(float(deg), 0, 0), 0.2f); assert(Same(a, b)); }      // as before, to the bit
    assert(cp::Gun(0) && cp::Gun(1) && cp::Gun(4) && cp::Gun(5) && !cp::Gun(2) && !cp::Gun(3) && !cp::Gun(6) && !cp::Gun(9) && !cp::Gun(10));
    // The gun is only being drawn: arms that hang are not swung through the legs or over the head.
    for (int deg : {-76, 76}) { Pose p = Stand(false), old = p; cp::Aiming a = Look(float(deg)); Now(p, a); for (int h : {int(LHand), int(RHand)}) assert(p.b[h].t[1] < 1.05f && Apart(p.b[h].t, old.b[h].t) < 0.30f); }
    // One hand on the gun, the other hangs: it stays with the body.
    { Pose p = Stand(true, false); Now(p, Look(60)); float is[2]; Barrel(p, RGun, is); assert(std::fabs(is[0] - 60) < 0.5f && p.b[LHand].t[1] < 1.05f); }
    Pose broken = Stand(true), as = broken; cp::Aiming bad = Look(30); cp::AimBend(broken.b, N, up, pivots, cp::MaxPivots, 0, 0, arms, true, -1, Head, ahead, 0, bad); cp::Bend(as.b, N, up, pivots, cp::MaxPivots, 0, 0); assert(Same(broken, as));
}
static void Smooth() {
    for (const int fps : {15, 30, 60, 144}) {
        cp::Aiming a; const float dt = 1.f / fps; Pose last{}; float fastest = 0, widest = 0; bool any = false;
        for (float t = 0; t < 7; t += dt) { const float look = 1.2f * std::sin(t * 2.f + 0.8f); a.Step(t > 0.5f && t < 5.5f, look, 0, dt); assert(a.up >= 0 && a.up <= 1);
            Pose p = Stand(true); Now(p, a); if (any) { fastest = std::fmax(fastest, Apart(p.b[RHand].t, last.b[RHand].t) / dt); widest = std::fmax(widest, Turned(p.b[RHand].q, last.b[RHand].q) / dt); } last = p; any = true;
            if (t > 1.2f && t < 5.4f) assert(std::fabs(a.pitch - look) * kDeg < 10); }                       // close behind a fast look
        assert(fastest < 4.5f && widest < 520 && a.up == 0); }
    cp::Aiming a; a.Step(true, 0.9f, 0, 0.02f); assert(a.pitch == 0.9f && a.up > 0);                          // it comes up where its owner looks, not from level
    a.Step(true, NAN, 0, 0.1f); assert(a.pitch == 0.9f && a.up == 0);                                          // a look that is no number: down, nothing taken over
    a.Step(true, 9, 9, 0.02f); assert(a.pitch == cp::kLookMost && a.yaw == cp::kTwistMost);
    float before = -100; for (int k = 0; k <= 50; ++k) { Pose p = Stand(true); Now(p, Look(60, 0, k / 50.f)); float is[2]; Barrel(p, RGun, is); assert(is[0] > before - 0.01f && is[0] < 60.5f); before = is[0]; }      // on its way up it never swings back
}
// The engine leaves the second hand beside the gun (it draws it after the gun as drawn): it goes to its owner's place on that gun, and stays there with the look.
static void Second() {
    const Pose rest = Stand(false); Trs local[N]; for (int i = 0; i < N; ++i) local[i] = up[i] < 0 ? rest.b[i] : bones::Relative(rest.b[up[i]], rest.b[i]);
    cp::Rest body; body.hips = Hips; body.neck = Neck; body.foot[0] = body.foot[1] = Foot; const float reach[2] = {1, 1};
    for (const auto& gun : cp::kGrips) { assert(cp::Gun(gun.slot) && cp::GripOf(gun.slot) == &gun.hold && bones::Valid(gun.hold));
        for (const bool low : {false, true}) for (const float off : {0.f, 0.16f, 0.40f}) for (int deg : {-60, 0, 60}) {
            Pose p = Stand(true, false); float t[4]; bones::Mul(p.b[RHand].q, gun.hold.q, t); const float beside[3] = {-0.05f, 1.35f - off, 0.25f}, elbow[3] = {-0.3f, 1.1f, 0}; cp::Solve(p.b, N, up, arms[0], beside, elbow, t);      // turned right, in the wrong place
            if (low) { float bow[4]; cp::AxisQuat(0, 0.85f, bow); cp::Turn(p.b, N, up, Hips, bow); }
            Pose old = p; cp::Pin(p.b, N, up, local, arms, reach, body, 1, true, nullptr, &gun.hold, 1); Now(p, Look(float(deg)), 0, low ? 1.f : 0.f);
            const auto hold = bones::Relative(p.b[RHand], p.b[LHand]); assert(Apart(hold.t, gun.hold.t) < 0.006f && Turned(hold.q, gun.hold.q) < 1);
            for (int i = 1; i < N; ++i) assert(bones::Valid(p.b[i]));
            Pose none = old, same = old; cp::Pin(none.b, N, up, local, arms, reach, body, 1, true); cp::Pin(same.b, N, up, local, arms, reach, body, 1, true, nullptr, &gun.hold, 0); assert(Same(none, same)); } }      // no share: as without it
    // It reloads: the hand is turned otherwise and stays where the clip has it.
    auto away = cp::kRevolverHold; const float turn[4] = {0.5f, 0.5f, 0.5f, 0.5f}; std::memcpy(away.q, turn, sizeof turn); assert(cp::OnGun(away, cp::kRevolverHold) == 0 && cp::OnGun(cp::kRevolverHold, cp::kRevolverHold) == 1);
    assert(!cp::GripOf(2) && !cp::GripOf(6) && !cp::GripOf(9));
}
static void Axis() {
    float q[4], v[3]; const float none[4] = {0, 0, 0, 1}; assert(cp::BarrelAxis(none) == 2);
    cp::AxisQuat(1, -1.5707963f, q); assert(cp::BarrelAxis(q) == 0); cp::AxisOf(q, 0, v); assert(v[2] > 0.99f);      // the revolver's bone: +x ahead
    cp::AxisQuat(1, 1.5707963f, q); assert(cp::BarrelAxis(q) == 3); cp::AxisOf(q, 3, v); assert(v[2] > 0.99f); cp::AxisQuat(1, 0.78f, q); assert(cp::BarrelAxis(q) == -1);
}
int main() {
    float trunk = 0; for (unsigned i = 0; i < cp::MaxPivots; ++i) { const auto& k = cp::kShares[i]; const int bone[] = {Sp0, Sp1, Sp2, Sp3, Neck, Head}; pivots[i] = {bone[i], k.pitch, k.lean, k.aim}; trunk += k.aim; } assert(std::fabs(trunk - 1) < 1e-5f);
    Table(); Beside(); Low(); NoGun(); Smooth(); Second(); Axis(); std::puts("copy_aim ok"); return 0;
}
