// The partner's head in the space suit's helmet (src/game/copy_helmet.h): never further out than there is room, no jump, the crouched torso comes up, and nothing changes that need not.
#include "game/copy_helmet.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace aimp;
namespace cp = copy_pose; namespace ch = copy_helmet; using bones::Trs;
enum { Root, Hips, Sp0, Sp1, Sp2, Sp3, Neck, Head, Eye, Arm, Hand, Foot, N };
static const int16_t up[N] = {-1, Root, Hips, Sp0, Sp1, Sp2, Sp3, Neck, Head, Sp3, Arm, Root};
constexpr float kDeg = 57.29578f;
struct Pose { Trs b[N]; };
static float Turned(const float a[4], const float b[4]) { float d = 0; for (int j = 0; j < 4; ++j) d += a[j] * b[j]; return 2 * std::acos(cp::Clamp(std::fabs(d), 0, 1)) * kDeg; }
static float Apart(const float a[3], const float b[3]) { const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; return cp::Length(d); }
int main() {
    // The skeleton's own pose, z up, and the same body standing in the game, y up and z ahead: x to -x, y to z, z to y.
    static const float at[N][3] = {{0, 0, 0}, {0, 0, 0.95f}, {0, 0, 1.05f}, {0, 0, 1.15f}, {0, 0, 1.27f}, {0, -0.04f, 1.40f}, {0, -0.05f, 1.54f}, {0, -0.02f, 1.64f}, {0.03f, 0.06f, 1.70f}, {0.2f, -0.06f, 1.44f}, {0.4f, 0.1f, 1.1f}, {0.1f, 0, 0.1f}};
    Trs ref[N]{}; for (int i = 0; i < N; ++i) { cp::AxisQuat(0, 0, ref[i].q); for (int j = 0; j < 3; ++j) { ref[i].s[j] = 1; ref[i].t[j] = at[i][j] - (up[i] < 0 ? 0 : at[up[i]][j]); } }
    ch::Rig rig; const int spine[3] = {Sp0, Sp1, Sp2}; rig.Make(N, up, ref, Sp3, Neck, Head, spine); assert(rig.ok);
    const float h = std::sqrt(0.5f); Pose stand; for (int i = 0; i < N; ++i) { stand.b[i] = ref[i]; if (up[i] < 0) { const float q[4] = {0, h, h, 0}; std::memcpy(stand.b[i].q, q, sizeof q); } else stand.b[i] = bones::Compose(stand.b[up[i]], ref[i]); }
    assert(std::fabs(stand.b[Head].t[1] - 1.64f) < 1e-3f && std::fabs(ch::Lean(rig, stand.b)) < 0.001f);
    float turn[4]; assert(ch::Off(rig, stand.b, turn) < 0.002f);
    const auto same = [](const Pose& a, const Pose& b) { return !std::memcmp(&a, &b, sizeof a); };
    const auto near_ = [](const Pose& a, const Pose& b, float m) { for (int i = 0; i < N; ++i) if (Apart(a.b[i].t, b.b[i].t) > m || Turned(a.b[i].q, b.b[i].q) > 0.1f) return false; return true; };
    // Standing, and a look within the room: as it was.
    { Pose p = stand; ch::Raise(rig, p.b, N, up, 1); assert(same(p, stand)); ch::Keep(rig, p.b, N, up); assert(near_(p, stand, 1e-4f)); }
    { Pose p = stand; float q[4]; cp::AxisQuat(1, 12 / kDeg, q); cp::Turn(p.b, N, up, Head, q); const Pose was = p; ch::Keep(rig, p.b, N, up); assert(Turned(p.b[Head].q, was.b[Head].q) < 0.1f && Apart(p.b[Head].t, was.b[Head].t) < 0.01f); }
    // A look back, down, aside and a tilt of any size: within its room, the same way, no jump from one degree to the next; the body below the neck stays. Leaning too.
    static const struct { int axis, sign; float most; } ways[] = {{0, -1, 5.3f}, {0, 1, 11.6f}, {1, 1, 20.8f}, {1, -1, 20.8f}, {2, 1, 8.7f}, {2, -1, 8.7f}};
    for (const float lean : {0.f, 40.f}) for (const auto& w : ways) { float last = 0; Pose before{}; for (int deg = 0; deg <= 80; ++deg) {
        Pose p = stand; float q[4]; cp::AxisQuat(w.axis, w.sign * deg * 0.45f / kDeg, q); cp::Turn(p.b, N, up, Neck, q); cp::AxisQuat(w.axis, w.sign * deg * 0.55f / kDeg, q); cp::Turn(p.b, N, up, Head, q);
        cp::AxisQuat(0, lean / kDeg, q); cp::Turn(p.b, N, up, Root, q); const Pose was = p;
        assert(std::fabs(ch::Off(rig, p.b, turn) * kDeg - deg) < 0.2f); ch::Keep(rig, p.b, N, up); const float off = ch::Off(rig, p.b, turn) * kDeg;
        assert(off < w.most && off <= deg + 0.2f && off > last - 0.01f - 0.1f); if (!lean) assert(turn[w.axis] * w.sign >= -1e-4f); last = off;
        for (int i = 0; i < N; ++i) { assert(bones::Valid(p.b[i])); if (i != Neck && i != Head && i != Eye) assert(!std::memcmp(&p.b[i], &was.b[i], sizeof(Trs))); }
        if (deg) assert(Turned(p.b[Head].q, before.b[Head].q) < 1.3f && Apart(p.b[Head].t, before.b[Head].t) < 0.004f); before = p;
        assert(std::fabs(Apart(p.b[Head].t, p.b[Neck].t) - Apart(stand.b[Head].t, stand.b[Neck].t)) < 1e-4f && std::fabs(Apart(p.b[Eye].t, p.b[Head].t) - Apart(stand.b[Eye].t, stand.b[Head].t)) < 1e-4f); } }
    // A clip that has the neck elsewhere: back at its place in the suit.
    { Pose p = stand; for (int i : {int(Neck), int(Head), int(Eye)}) p.b[i].t[2] -= 0.05f; ch::Keep(rig, p.b, N, up); assert(near_(p, stand, 1e-4f)); }
    // Crouched: the chest leans 55 degrees, the face looks ahead. Afterwards the helmet looks ahead too and the head is in it.
    { Pose p = stand; float q[4]; cp::AxisQuat(0, 55 / kDeg / 3, q); for (int b : spine) cp::Turn(p.b, N, up, b, q); cp::AxisQuat(0, -55 / kDeg, q); cp::Turn(p.b, N, up, Neck, q); const Pose bent = p; assert(std::fabs(ch::Lean(rig, p.b) * kDeg - 55) < 0.5f && ch::Off(rig, p.b, turn) * kDeg > 54);
        ch::Raise(rig, p.b, N, up, 0); assert(same(p, bent)); Pose half = bent; ch::Raise(rig, half.b, N, up, 0.5f); ch::Raise(rig, p.b, N, up, 1);
        assert(std::fabs(ch::Lean(rig, p.b) - ch::kLean) < 0.01f && ch::Lean(rig, half.b) > ch::Lean(rig, p.b) && ch::Lean(rig, half.b) < ch::Lean(rig, bent.b) && p.b[Head].t[1] > bent.b[Head].t[1] + 0.05f && !std::memcmp(&p.b[Foot], &bent.b[Foot], sizeof(Trs)) && !std::memcmp(&p.b[Hips], &bent.b[Hips], sizeof(Trs)));
        ch::Keep(rig, p.b, N, up); assert(ch::Off(rig, p.b, turn) * kDeg < 5.3f); std::printf("crouched: chest %.0f to %.0f degrees, head out of the helmet 55 to %.0f\n", ch::Lean(rig, bent.b) * kDeg, ch::Lean(rig, p.b) * kDeg, ch::Off(rig, p.b, turn) * kDeg); }
    // A skeleton without one of the bones: nothing.
    { ch::Rig none; const int lost[3] = {Sp0, -1, Sp2}; none.Make(N, up, ref, Sp3, Neck, Head, lost); Pose p = stand; float q[4]; cp::AxisQuat(0, 1, q); cp::Turn(p.b, N, up, Head, q); const Pose was = p; ch::Raise(none, p.b, N, up, 1); ch::Keep(none, p.b, N, up); assert(!none.ok && same(p, was)); }
    std::puts("copy_helmet ok"); return 0;
}