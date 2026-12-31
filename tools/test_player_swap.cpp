// game/player_swap_policy.h: when a replacement of the own player waits, runs and is over.
#include "game/player_swap_policy.h"
#include <cassert>
#include <cstdio>
using namespace aimp::player_swap;
int main() {
    {   // Alone: it runs at once; the new player is the same world's. Settled once it has stood still.
        Swap s; assert(!s.Trigger(false, false, 100) && s.state == State::Swapping && !s.settled);
        s.Step(0, 200); assert(s.Birth(false, 300) && s.births == 1);
        s.Step(0, 400); s.Step(7, 500); s.Step(7, 800); assert(s.state == State::Swapping); s.Step(8, 850); s.Step(8, 1200); assert(!s.settled);
        s.Step(8, 1250); assert(s.settled && s.state == State::Idle); assert(!s.Birth(false, 1300)); }   // the next player request is a load's
    {   // With a partner: held once, however often the script asks; released it passes through its own hook.
        Swap s; assert(s.Trigger(true, false, 10) && s.holds == 1 && s.Trigger(true, false, 11) && s.holds == 1 && s.repeats == 1);
        assert(!s.Birth(false, 12)); s.Step(5, 20); assert(s.state == State::Held);
        assert(s.Release(30) && !s.Release(31) && s.Trigger(true, false, 32)); assert(!s.Trigger(true, true, 33) && s.state == State::Swapping && s.Birth(false, 40)); }
    {   Swap s; assert(s.Follow(5) && s.state == State::Queued && !s.Follow(6) && !s.Trigger(true, true, 7) && s.Birth(false, 8)); s.Step(3, 10); s.Step(3, 10 + StableMs); assert(s.settled); }
    {   Swap s; s.Trigger(true, false, 1); assert(s.Discard() && !s.Discard() && s.state == State::Idle && !s.Birth(false, 2)); }
    {   // A load made the player, or the script never made one.
        Swap s; s.Trigger(false, false, 1); assert(!s.Birth(true, 2) && s.state == State::Idle);
        s.Trigger(false, false, 1); s.WorldEnds(); assert(!s.Birth(false, 2));
        s.Trigger(false, false, 1); s.Step(0, 2 + BirthMs); assert(s.lost == 1 && s.state == State::Idle && !s.settled);
        s.Trigger(false, false, 1); assert(!s.Birth(false, 2 + BirthMs)); }
    {   // A new player is another world only with a load.
        WorldWatch w; w.Player(); assert(w.byLoad); w.Player(); assert(!w.byLoad); w.Load(); assert(w.loading); w.Player(); assert(w.byLoad && !w.loading); }
    {   // LV-426: the level asks for its player twice in one load. The same world, open for the friend once the second body stands.
        WorldWatch w; assert(!w.Twice(0)); w.Asked(); w.Poll(true); w.Poll(true); w.Player(); w.Requested(1000);
        assert(w.epoch == 2 && w.Twice(1400) && !w.Twice(1000 + WorldWatch::TwiceMs + 1));
        w.Poll(true); w.Poll(false); assert(w.Twice(1500) && w.byLoad);                     // the same load goes on or ends in between
        w.Poll(true); assert(!w.Twice(1500));                                               // another one has begun
        w.Requested(1500); w.Asked(); assert(!w.Twice(1501));                               // or was asked for
        Swap s; assert(s.Twice(100) && s.twice == 1 && s.again && s.state == State::Swapping && !s.settled);
        s.Step(5, 200); s.Step(6, 400); s.Step(6, 700); assert(!s.settled); s.Step(6, 800); assert(s.settled && s.state == State::Idle);
        assert(s.Twice(900)); s.Step(0, 901 + BirthMs); assert(s.state == State::Idle && s.lost == 1);   // never for ever
        Swap h; h.Trigger(true, false, 1); assert(!h.Twice(2) && h.state == State::Held);   // a change of clothes that waits is left alone
        h.Release(3); h.Trigger(false, true, 4); assert(!h.again); }
    {   // A dropped scene's fade: ended once in the host's image when it stands still there, not before, and never one that ends itself.
        Blackout b; assert(!b.Step(1, true, true, 100)); b.Dropped(1); assert(!b.Step(1, true, true, 9000));
        assert(!b.Step(2, false, true, 10000) && !b.Step(2, true, true, 11000) && !b.Step(2, true, true, 11000 + Blackout::StuckMs - 1));
        assert(b.Step(2, true, true, 11000 + Blackout::StuckMs) && !b.Step(2, true, true, 90000));
        b.Dropped(2); assert(!b.Step(3, true, true, 100) && !b.Step(3, true, false, 2100) && !b.Step(3, true, true, 5000) && !b.Step(3, true, true, 8900));   // two fades
        assert(!b.Step(3, true, false, 100 + Blackout::GiveUpMs) && !b.armed);
        b.Dropped(0); assert(!b.Step(3, true, true, 500) && b.Step(3, true, true, 500 + Blackout::StuckMs)); }   // in the world it stands in
    {   // A fade whose value stands still while the world runs: ended after 2.5 s, whatever began it. One that moves, waits its second, or stands in a halted world is not.
        StuckFade s; FadeNow f; assert(!s.Step(f, true, 100) && !s.Step(f, true, 90000));
        f.state = 2; f.ticket = 7; assert(!s.Step(f, true, 1000) && !s.Step(f, true, 1000 + StuckFade::StandsMs - 1) && s.Step(f, true, 1000 + StuckFade::StandsMs) && !s.Step(f, true, 4000));
        StuckFade m; for (uint32_t t = 0; t < 9000; t += 33) { f.value = t < 1000 ? 0.f : float(t) / 9000.f; assert(!m.Step(f, true, 5000 + t)); }
        StuckFade h; f.value = .5f; for (uint32_t t = 0; t < 60000; t += 500) assert(!h.Step(f, false, 5000 + t));                 // a film, the pause menu
        assert(!h.Step(f, true, 70000) && h.Step(f, true, 72500));
        StuckFade b; f.state = 1; assert(!b.Step(f, true, 1) && !b.Step(f, true, 900000));                                         // black on purpose
        StuckFade n; f.state = 3; assert(!n.Step(f, true, 100)); f.ticket = 8; assert(!n.Step(f, true, 2700) && n.Step(f, true, 5200)); }
    assert(Dark({1, 0, 0.7f}) && Dark({2, 0, 0.f}) && !Dark({2, 0, .1f}) && !Dark({0, 0, 1.f}) && !Dark({3, 0, 0.f}));
    View v; assert(Decide(v) == Act::Release);
    v.live = v.host = true; assert(Decide(v) == Act::Wait); v.heldMs = AdmissionMs + 1; assert(Decide(v) == Act::GiveUp);
    v.playing = true; assert(Decide(v) == Act::Begin); v.transitioning = true; assert(Decide(v) == Act::Wait);
    v.transitioning = false; v.suspended = true; assert(Decide(v) == Act::Wait);
    v = {}; v.live = v.playing = true; assert(Decide(v) == Act::Wait); v.heldMs = AskMs + 1; assert(Decide(v) == Act::Ask); v.asked = true; assert(Decide(v) == Act::Wait);
    v.imageWait = true; assert(Decide(v) == Act::Discard); v.imageWait = false; v.heldMs = AnswerMs + 1; assert(Decide(v) == Act::GiveUp);
    std::puts("player swap PASS: alone, held, released, dropped, loads, and what each side does");
}