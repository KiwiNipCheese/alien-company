#include "net/fair_grab.h"
#include "game/npc_glide.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
using namespace aimp;
using Step = fair_grab::Hold::Step;

int main() {
    // The time: none on a fast link, the way plus what the picture is late, never more than 200.
    CHECK(fair_grab::HoldMs(0) == 0 && fair_grab::HoldMs(42) == 0 && fair_grab::HoldMs(79) == 0);
    CHECK(fair_grab::HoldMs(80) == 140 && fair_grab::HoldMs(120) == 160 && fair_grab::HoldMs(200) == 200 && fair_grab::HoldMs(3000) == 200);
    {   // held once, then left alone for as long as it stays within reach
        fair_grab::Hold h;
        CHECK(h.Ask(7, false, 1000, 200, 2.3f) == Step::Nothing);
        CHECK(h.Ask(7, true, 1016, 200, 2.3f) == Step::Began);
        CHECK(h.Ask(7, true, 1100, 200, 2.3f) == Step::Holds);
        CHECK(h.Ask(7, false, 1116, 200, 2.3f) == Step::Nothing && h.Ask(7, true, 1132, 200, 2.3f) == Step::Holds);      // a flicker does not make it longer
        CHECK(h.Ask(7, true, 1215, 200, 2.3f) == Step::Holds && h.Ask(7, true, 1216, 200, 2.3f) == Step::Released && h.heldMs == 200);
        for (uint32_t t = 1232; t < 9000; t += 16) CHECK(h.Ask(7, true, t, 200, 2.3f) == Step::Allowed);
        CHECK(h.Ask(7, false, 9500, 200, 2.3f) == Step::Nothing && h.Ask(7, true, 9980, 200, 2.3f) == Step::Allowed);     // under a second away
        CHECK(h.Ask(7, true, 11000, 200, 2.3f) == Step::Began);                                                    // the next attack
        CHECK(h.Ask(8, true, 11016, 200, 2.3f) == Step::Began);                                                    // another attacker has its own time
    }
    {   // 30 fps at 7.5 m/s: let go a frame before it is too near, at 60 fps as well
        for (const uint32_t frame : {33u, 16u}) {
            fair_grab::Hold f; float apart = 2.45f; uint32_t t = 1000; Step s = Step::Nothing;
            while ((s = f.Ask(7, true, t, 200, apart)) != Step::Released) { CHECK(fair_grab::Hold::Refuses(s)); apart -= .0075f * frame; t += frame; CHECK(t < 1250); }
            CHECK(apart >= 1.1f && apart < 1.45f && f.heldMs >= 130 && f.heldMs <= 200);
        }
        fair_grab::Hold g; g.Ask(7, true, 1000, 200, 3.f);              // a long frame between two looks is no speed
        CHECK(g.Ask(7, true, 1150, 200, 1.6f) == Step::Holds);
    }
    {   // it never comes nearer than that for it: the grab is another one there
        fair_grab::Hold h;
        CHECK(h.Ask(7, true, 1000, 200, 1.5f) == Step::Began && h.Ask(7, true, 1100, 200, 1.4f) == Step::Holds);
        fair_grab::Hold slow;                                          // 10 fps: 1.4 m now, 0.5 m at the next look
        CHECK(slow.Ask(7, true, 1000, 200, 2.3f) == Step::Began && slow.Ask(7, true, 1100, 200, 1.4f) == Step::Released && slow.heldMs == 100);
        CHECK(h.Ask(7, true, 1130, 200, 1.2f) == Step::Released && h.heldMs == 130 && h.Ask(7, true, 1146, 200, 1.0f) == Step::Allowed);
        fair_grab::Hold n; CHECK(n.Ask(7, true, 1000, 200, .8f) == Step::Released && n.heldMs == 0);
    }
    {   // switched off or a fast link: never refused; the clock wraps
        fair_grab::Hold h;
        const Step s = h.Ask(7, true, 50, 0, 2.3f);
        CHECK(s == Step::Released && !fair_grab::Hold::Refuses(s) && h.heldMs == 0 && h.Ask(7, true, 66, 0, 2.3f) == Step::Allowed);
        fair_grab::Hold w;
        CHECK(w.Ask(7, true, 0xFFFFFFC0u, 200, 2.3f) == Step::Began && w.Ask(7, true, 0x20u, 200, 2.3f) == Step::Holds && w.Ask(7, true, 0x90u, 200, 2.3f) == Step::Released);
    }
    {   // the picture: running is no jump; 1.7 m are gone through in 150 ms, always forward and never in one step
        npc_glide::Glide g; float p[3]{0, 0, 0}, out[3];
        uint32_t t = 1000;
        for (int i = 0; i < 30; ++i, t += 16) { CHECK(!g.Step(p, true, t, out)); p[0] += .13f; }
        const float before = g.drawn[0];
        p[0] = before + 1.7f;
        float last = before; int frames = 0;
        while (g.Step(p, true, t, out)) { CHECK(g.drawn[0] >= last && g.drawn[0] - last < .45f); last = g.drawn[0]; ++frames; t += 16; CHECK(frames < 12); }
        CHECK(frames >= 6 && frames <= 9 && g.glides == 1 && out[0] == 0 && g.drawn[0] == p[0]);
    }
    {   // not seen, another floor, another place, a long frame: drawn where it is
        npc_glide::Glide g; float p[3]{0, 0, 0}, out[3];
        g.Step(p, true, 1000, out); p[0] = 1.7f; CHECK(!g.Step(p, false, 1016, out));
        g.Step(p, true, 1032, out); p[0] = 3.4f; p[1] = 2; CHECK(!g.Step(p, true, 1048, out));
        p[0] = 9; CHECK(!g.Step(p, true, 1064, out));
        p[0] = 10.5f; CHECK(!g.Step(p, true, 1300, out));
        p[0] += 1.3f; CHECK(!g.Step(p, true, 1400, out));       // 100 ms at 13 m/s: running
        CHECK(g.glides == 0);
    }
    std::puts("fair_grab ok");
    return 0;
}
