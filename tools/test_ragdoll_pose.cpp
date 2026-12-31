// The ragdoll pose at high frame rates (src/game/ragdoll_pose.h): a small engine that does what retail does each frame (29CAC0): animation pose -> ragdoll pose
// with the lengths that one has -> back into the animation pose. Between two evaluations of a far character (1/15 s) the error grows with every round.
#include "game/ragdoll_pose.h"
#include "game/evaluated_pose_snapshot.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <memory>
namespace {
namespace rp = aimp::ragdoll_pose;
using aimp::bones::Trs;
constexpr unsigned N = 9;
struct Skeleton { int16_t parents[N]{-1, 0, 1, 2, 3, 4, 5, 6, 1}; Trs reference[N]; Skeleton() { for (unsigned i = 1; i < N; ++i) reference[i].t[0] = .2f + .03f * float(i); } };
struct Arrays { Trs local[N], model[N]; uint32_t flags[N]{}; uint8_t sync[2]{1, 1}; rp::Pose View() { rp::Pose p; p.count = N; p.local = local; p.model = model; p.flags = flags; p.sync = sync; return p; } };
float Norm(const Trs& t) { return t.q[0] * t.q[0] + t.q[1] * t.q[1] + t.q[2] * t.q[2] + t.q[3] * t.q[3]; }
struct Engine {
    Skeleton s; Arrays anim, rag; unsigned frame = 0;
    Engine() { std::memcpy(rag.local, s.reference, sizeof(rag.local)); Sync(rag); }
    void Sync(Arrays& a) { for (unsigned i = 0; i < N; ++i) if (!a.sync[0] || true) a.model[i] = s.parents[i] < 0 ? a.local[i] : aimp::evaluated_pose::ComposeNativeModel(a.model[s.parents[i]], a.local[i]); a.sync[0] = 1; for (auto& f : a.flags) f = 0; }
    void Evaluate(float error) {        // one clip frame; a quaternion a hair too long, as rounding makes them
        const float a = .02f * float(++frame % 40);
        for (unsigned i = 0; i < N; ++i) { auto& t = anim.local[i]; t = s.reference[i]; t.q[2] = std::sin(a) * (1 + error); t.q[3] = std::cos(a) * (1 + error); }
        anim.sync[0] = 0; Sync(anim);
    }
    void Worker() {                     // turns from the animation's model space times the inverse of the parent's, lengths from the ragdoll pose, and back
        for (unsigned i = 0; i < N; ++i) {
            const int p = s.parents[i]; float q[4]; std::memcpy(q, anim.model[i].q, sizeof(q));
            if (p >= 0) { const float inverse[4] = {-anim.model[p].q[0], -anim.model[p].q[1], -anim.model[p].q[2], anim.model[p].q[3]}; aimp::bones::Mul(inverse, anim.model[i].q, q); }
            std::memcpy(rag.local[i].q, q, sizeof(q));
            const float k = p >= 0 ? Norm(anim.model[p]) : 1; for (unsigned j = 0; j < 3; ++j) rag.local[i].t[j] *= k;
        }
        rag.sync[0] = 0; Sync(rag); std::memcpy(anim.model, rag.model, sizeof(anim.model)); std::memcpy(anim.local, rag.local, sizeof(anim.local));
    }
    float Worst() const { float w = 0; for (unsigned i = 1; i < N; ++i) { const float r = rp::Length(rag.local[i].t) / rp::Length(s.reference[i].t); if (!(std::fabs(r - 1) <= w)) w = std::isfinite(r) ? std::fabs(r - 1) : 1e30f; } return w; }
};
float Play(unsigned framesPerEvaluation, float seconds, bool hold, bool heal, float error = 2e-6f, unsigned* held = nullptr) {
    auto e = std::make_unique<Engine>(); auto h = std::make_unique<rp::Hold>(); float worst = 0; unsigned n = 0;
    for (unsigned i = 0; i < unsigned(seconds * 15) * framesPerEvaluation; ++i) {
        if (i % framesPerEvaluation == 0) e->Evaluate(error);
        n += h->Before(e->anim.View(), hold); e->Worker(); h->After(e->anim.View());
        if (heal) { rp::Heal(e->rag.View(), e->s.parents, e->s.reference, [](unsigned) { return false; }); e->Sync(e->rag); }
        worst = (std::max)(worst, e->Worst());
    }
    if (held) *held = n; return worst;
}
}
int main() {
    printf("bone length off by: 60 fps %.3g, 240 fps %.3g; held %.3g; held and healed %.3g\n", Play(4, 20, false, false), Play(16, 20, false, false), Play(16, 20, true, false), Play(16, 20, true, true));
    assert(Play(16, 20, false, false) > 1);                 // retail at 240 frames a second: gone
    unsigned held = 0; assert(Play(16, 20, true, true, 2e-6f, &held) < .02f && held == 300 * 15);
    assert(Play(16, 20, true, true, -2e-6f) < .02f && Play(1, 20, true, true) < .02f && Play(4, 60, true, true) < .02f);

    // A pose somebody worked out anew is never put back, not even when only one bone changed.
    auto h = std::make_unique<rp::Hold>(); auto e = std::make_unique<Engine>(); e->Evaluate(0);
    assert(!h->Before(e->anim.View(), true)); h->After(e->anim.View()); assert(h->Before(e->anim.View(), true)); h->After(e->anim.View());
    const Trs before = e->anim.model[3]; e->anim.model[3].t[0] += .01f; assert(!h->Before(e->anim.View(), true) && e->anim.model[3].t[0] != before.t[0]); h->After(e->anim.View());
    assert(h->Before(e->anim.View(), false) == false && h->rounds == 1); h->Forget(); assert(!h->Before(e->anim.View(), true));

    // The engine's evaluation writes the local pose and marks the model pose out of date; the model pose still holds the old numbers. It is a new pose all the
    // same (one build took it for the old one: the character stood still, and every other check was green).
    h->Forget(); assert(!h->Before(e->anim.View(), true)); h->After(e->anim.View());
    for (unsigned n = 0; n < 5; ++n) {
        e->anim.local[2].q[2] = .1f * float(n + 1); for (auto& f : e->anim.flags) f = rp::ModelDirty; e->anim.sync[0] = 0; const auto fresh = e->anim;
        assert(!h->Before(e->anim.View(), true) && !std::memcmp(&fresh, &e->anim, sizeof(fresh))); e->Sync(e->anim); h->After(e->anim.View());
        for (unsigned k = 0; k < 3; ++k) { assert(h->Before(e->anim.View(), true) && !std::memcmp(&fresh, &e->anim, sizeof(fresh))); e->Sync(e->anim); h->After(e->anim.View()); }
    }

    // The guard: the numbers of the snapshot. Everything is set right; what physics moves is left alone unless it is no number.
    for (const float bad : {1e5f, 1.1e22f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        Engine g; const auto simulated = [](unsigned i) { return i == 8; };
        for (unsigned i = 1; i < N; ++i) g.rag.local[i].t[1] = .0004f; g.Sync(g.rag);
        const auto sound = g.rag; auto out = rp::Heal(g.rag.View(), g.s.parents, g.s.reference, simulated);
        assert(!out.set && !std::memcmp(&sound, &g.rag, sizeof(sound)));                   // a sound pose is not touched
        g.rag.local[8].t[0] = 4.1f; g.rag.local[4].t[2] = bad; g.rag.local[6].q[1] = std::isfinite(bad) ? 1e4f : bad;
        out = rp::Heal(g.rag.View(), g.s.parents, g.s.reference, simulated); assert(out.set == 2 && out.broken >= 1 && out.bone == 4);
        assert(g.rag.local[8].t[0] == 4.1f && !(g.rag.flags[8] & rp::ModelDirty) && !(g.rag.flags[3]) && (g.rag.flags[5] & rp::ModelDirty) && !g.rag.sync[0]);
        g.Sync(g.rag); for (unsigned i = 0; i < N; ++i) assert(aimp::bones::Valid(g.rag.model[i]));
        g.rag.local[8].t[0] = std::numeric_limits<float>::quiet_NaN(); assert(rp::Heal(g.rag.View(), g.s.parents, g.s.reference, simulated).broken == 1 && std::isfinite(g.rag.local[8].t[0]));
    }
    // A bone physics moves under one that was set right: its place among its parents is worked out again from where it is.
    Engine g; g.rag.local[1].t[0] = 7; const auto out = rp::Heal(g.rag.View(), g.s.parents, g.s.reference, [](unsigned i) { return i == 8; });
    assert(out.broken == 1 && g.rag.flags[8] == rp::LocalDirty && !g.rag.sync[1]);
    puts("ragdoll pose ok"); return 0;
}
