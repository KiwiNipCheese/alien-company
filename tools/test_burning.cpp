// A player that burns for good (src/game/burning_policy.h), and the save that kills both again and again (src/game/spectate_policy.h SaveLoop).
#include "game/burning_policy.h"
#include "game/checkpoint_slot.h"
#include "game/spectate_policy.h"
#include <cassert>
#include <cstdio>
#include <map>
#undef NDEBUG
#include <cassert>
namespace bn = aimp::burning; namespace sp = aimp::spectate;

// Fire_Volume and shared_fire as TECH_HUB has them: both gates ask Is_fire_enabled, set_false writes the value before its link runs.
struct Script {
    std::map<uint32_t, bool> on; int count = 0; bool burns = false;
    void Enter(uint32_t v) { if (on[v]) Up(); }
    void Exit(uint32_t v) { if (on[v]) Down(); }
    void Stop(uint32_t v) { on[v] = false; Exit(v); }          // set_to_false -> Stop.trigger: the gate reads the new value
    void Up() { if (++count == 1) burns = true; }
    void Down() { if (--count < 1) burns = false; else if (count == 1) burns = true; }
};
struct World {
    Script s; bn::Watch w; uint32_t now; float at[3]{5.13f, 17.25f, 0.65f}; int healedAt = -1, downs = 0, resets = 0; bool watch = true;
    explicit World(uint32_t t) : now(t) {}
    void Enter(uint32_t v) { s.Enter(v); w.Event(v, true, at); }
    void Exit(uint32_t v) { s.Exit(v); w.Event(v, false, at); }
    // Milliseconds until the player burns no more; -1: it still does after `ms`.
    int Run(int ms) {
        int out = s.burns ? -1 : 0;
        for (int i = 0; i < ms; i += 50) { now += 50; if (!watch) continue;
            w.Look(at, [&](uint32_t v) { return s.on.count(v) && s.on[v]; });
            const auto a = w.Step(s.count, s.burns, now); const bool did = a.downs > 0;
            for (int k = 0; k < a.downs; ++k) { s.Down(); ++downs; } if (a.reset) { s.count = 0; ++resets; }
            if (did && !s.burns && out < 0) out = i + 50; }
        return s.burns ? -1 : out;
    }
};
constexpr uint32_t F = 0x11, G = 0x22;

int main() {
    for (const uint32_t t : {1000u, 0xFFFFFE00u}) {
        {   // the host goes down in the flames, 6 s later they are put out, 3 minutes later it stands up elsewhere. Retail burns on.
            World r(t); r.watch = false; r.s.on[F] = true; r.Enter(F); assert(r.s.burns); r.s.Stop(F); r.Run(3000); r.Exit(F); assert(r.s.burns && r.s.count == 1 && r.Run(60000) == -1);
            World h(t); h.s.on[F] = true; h.Enter(F); assert(h.Run(6000) == -1 && !h.downs); h.s.Stop(F); const int ms = h.Run(3000);
            assert(ms > 0 && ms <= 400 && h.s.count == 0 && h.downs == 1); h.at[2] -= 27; h.Exit(F); h.Run(5000); assert(h.s.count == 0 && h.downs == 1 && !h.resets);
            h.s.on[G] = true; h.Enter(G); assert(h.s.burns); h.Run(5000); assert(h.s.burns); h.Exit(G); assert(!h.s.burns && h.s.count == 0); }      // the next fire is a fire
        {   // Its save, and the image a friend joins with: count 1, and nobody in any fire.
            World s(t); s.s.count = 1; s.s.burns = true; const int ms = s.Run(5000); assert(ms > 0 && ms <= 800 && s.s.count == 0); }
        {   // A save made in the flames, loaded in them: the box says "in" once more. One too many goes, the burning stays until the player walks out.
            World s(t); s.s.on[F] = true; s.s.count = 1; s.s.burns = true; s.Enter(F); assert(s.s.count == 2); assert(s.Run(5000) == -1 && s.s.count == 1); s.Exit(F); assert(!s.s.burns && s.s.count == 0); }
        {   // Honest fires are left alone: one, two that overlap, one of two put out.
            World s(t); s.s.on[F] = s.s.on[G] = true; s.Enter(F); s.Enter(G); assert(s.Run(4000) == -1 && !s.downs); s.s.Stop(F); s.Run(1000); assert(s.s.count == 1 && s.s.burns && s.downs == 1);
            s.Exit(F); s.Run(4000); assert(s.s.burns && s.downs == 1); s.Exit(G); assert(!s.s.burns && s.s.count == 0); }
        {   // Two boxes of one volume (the level's own boxes beside the archetype's): two in, two out.
            World s(t); s.s.on[F] = true; s.Enter(F); s.Enter(F); assert(s.w.Wanted() == 2 && s.Run(3000) == -1); s.Exit(F); assert(s.Run(3000) == -1); s.Exit(F); assert(!s.s.burns && !s.downs); }
        {   // The exit is lost with a teleport: out by distance. If it comes after all, the counter is not left below zero.
            World s(t); s.s.on[F] = true; s.Enter(F); s.at[0] += 20; const int ms = s.Run(4000); assert(ms >= 1500 && ms <= 1700 && s.w.lost == 1); s.s.Exit(F); s.w.Event(F, false, s.at);
            assert(s.s.count == -1); s.Run(3000); assert(s.s.count == 0 && s.resets == 1); }
        {   // Another body (clothes) has walked into nothing.
            World s(t); s.s.on[F] = true; s.Enter(F); s.w.NewBody(); const int ms = s.Run(4000); assert(ms >= 1500 && ms <= 1700); }
        {   // Lit again around the player: the script turns its box off and on, which says "in" once more.
            World s(t); s.s.on[F] = true; s.Enter(F); s.s.Stop(F); s.Run(1000); assert(!s.s.burns); s.w.Event(F, false, s.at); s.s.on[F] = true; s.Enter(F); assert(s.s.burns && s.Run(4000) == -1); }
        {   // Walked in before it was lit, out while it burns: retail counts -1. Not this one's doing, not its business.
            World s(t); s.s.on[F] = false; s.Enter(F); s.s.on[F] = true; s.Run(2000); s.Exit(F); s.Run(5000); assert(s.s.count == -1 && !s.resets && !s.downs); }
        {   // The key, whatever the reason; nothing burns: nothing is done.
            World s(t); s.s.on[F] = true; s.Enter(F); const auto a = s.w.LetGo(s.s.count); assert(a.downs == 1 && !s.w.Wanted()); s.s.Down(); assert(!s.s.burns); assert(!s.w.LetGo(0).downs && !s.w.LetGo(-2).downs); }
        {   // Gas that is gone and still chokes; gas that is there; a hurter that has stopped.
            bn::Gas g; g.parent = 7; uint32_t now = t; int stops = 0; for (int i = 0; i < 40; ++i) { now += 50; if (i % 10 == 0) g.thoughtAt = now; stops += g.Step(true, now); } assert(!stops);
            for (int i = 0; i < 25; ++i) { now += 50; if (i % 10 == 0) g.thoughtAt = now; stops += g.Step(false, now); } assert(stops == 1); now += 5000; assert(!g.Hurts(now) && !g.Step(false, now)); }

        {   // A row of game overs, 14 s after each load. The third one loads the other save, and only that one.
            sp::SaveLoop l; uint32_t now = t; l.Over(false, now); assert(!l.Wants()); now += 16000; l.Loaded(now); now += 14000; l.Over(false, now); assert(!l.Wants());
            now += 3000; l.Loaded(now); now += 14000; l.Over(false, now); assert(l.Wants()); l.Took(); assert(!l.Wants() && l.times == 1);
            now += 3000; l.Loaded(now); now += 14000; l.Over(false, now); assert(!l.Wants());                  // the older one kills as well: no way back into the trap
            now += 3000; l.Loaded(now); now += 60000; l.Over(false, now); assert(!l.Wants() && !l.tried); }
        {   // A level's own game over in between, or a minute lived, ends the row.
            sp::SaveLoop l; uint32_t now = t; l.Loaded(now); now += 9000; l.Over(false, now); l.Loaded(now); now += 9000; l.Over(true, now); assert(!l.Wants()); l.Loaded(now); now += 9000; l.Over(false, now); assert(!l.Wants());
            l.Loaded(now); now += 26000; l.Over(false, now); assert(!l.Wants() && !l.quick); now += 100; l.Over(false, now); assert(!l.quick); }
    }
    {   // Which slot is an earlier save of this campaign: only when both were written since the title.
        namespace cs = aimp::checkpoint_slot; assert(cs::Older(0) == -1 && cs::Older(1) == -1); cs::Wrote("CHSV01.ais"); assert(cs::Older(1) == -1 && cs::Older(0) == -1);
        cs::Wrote("MSSV14.ais"); cs::Wrote(nullptr); assert(cs::Older(1) == -1); cs::Wrote("CHSV00.ais"); assert(cs::Older(0) == 1 && cs::Older(1) == 0 && cs::Older(-1) == -1);
        ++cs::era; assert(cs::Older(0) == -1); cs::Wrote("CHSV01.ais"); assert(cs::Older(1) == -1); }
    std::puts("burning: ok");
}
