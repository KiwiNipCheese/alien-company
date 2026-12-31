// The last scene of the campaign for two players (game/ending_policy.h).
#include "game/ending_policy.h"
#include <cstdio>
#include <initializer_list>
using namespace aimp::ending;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
using Do = Policy::Do;
int main() {
    CHECK(HandOf(0xD6D447C4u) == Hand::Down && HandOf(0xDA2C2A4Fu) == Hand::Use && HandOf(1) == Hand::None && kCount == 6);
    CHECK(Candidate(kScene, kStarted) && Candidate(kScene, 0xA3E52435u) && !Candidate(kScene, 0x050A8E4Eu) && Candidate(kFilm, kFilmEnd) && !Candidate(0, 0));

    {State s; s.running = s.late = true; s.opened = 5; s.passed = 4; uint8_t b[Bytes]; State t; CHECK(Encode(s, b, sizeof b) == Bytes && Decode(b, Bytes, t) && t == s);
     CHECK(!Decode(b, Bytes - 1, t)); b[8] = 9; CHECK(!Decode(b, Bytes, t)); b[8] = 5; b[9] = 6; CHECK(!Decode(b, Bytes, t)); b[9] = 4; b[4] = 2; CHECK(!Decode(b, Bytes, t)); CHECK(!Encode(s, b, 4)); }

    Hand h;
    {Policy p; p.Begin(); p.Open(Hand::Down, 1000);                                             // alone: everything is the game's own
     CHECK(p.Late(false, false, 9000) && p.Late(false, true, 9000) && p.Dies(false) && p.Step(false, true, 60000, h) == Do::None); }

    {Policy p; p.Begin(); p.Open(Hand::Down, 1000); State m; m.running = true; m.opened = 1; p.Hear(m, true);
     CHECK(!p.Late(true, false, 3500) && !p.own.late && p.Step(true, true, 3500, h) == Do::None);       // two seconds behind, as in the game: nothing happens yet
     CHECK(!p.Late(true, false, 6000) && p.own.late && p.waited == 1 && p.Step(true, true, 6000, h) == Do::None);     // late, the partner still has its time
     m.passed = 1; p.Hear(m, true); CHECK(p.Step(true, true, 6100, h) == Do::Press && h == Hand::Down && p.helped == 1);       // it has pressed: for both
     CHECK(p.Step(true, true, 6200, h) == Do::None && p.Step(true, true, 6300, h) == Do::Press && p.helped == 1);              // again until the script has taken it
     p.Passed(6350); CHECK(p.own.passed == 1 && !p.own.late && p.Step(true, true, 6400, h) == Do::None);
     CHECK(p.Step(true, true, 6700, h) == Do::LetGo && h == Hand::Down && p.Step(true, true, 6800, h) == Do::None);            // the stick is let go, else the next one passes by itself
     CHECK(!p.Late(true, false, 7000) && !p.own.late);                                           // the clocks stay apart after it: late for nothing
     p.Open(Hand::Left, 8000); CHECK(!p.Late(true, false, 8010) && !p.own.late && p.Step(true, true, 8020, h) == Do::None); }   // nor is the next prompt late as it opens

    {Policy a, b; for (auto* p : {&a, &b}) { p->Begin(); p->Open(Hand::Down, 1000); p->Late(true, false, 6000); }          // nobody presses
     a.Hear(b.own, true); b.Hear(a.own, false); CHECK(b.Step(true, false, 6100, h) == Do::None);                          // the host says so
     CHECK(a.Step(true, true, 6100, h) == Do::Over && a.own.over && a.Step(true, true, 6200, h) == Do::None && !a.Dies(true));
     b.Hear(a.own, false); CHECK(b.Step(true, false, 6200, h) == Do::Over && b.Step(true, false, 6300, h) == Do::None && !b.Dies(true));
     CHECK(b.Late(true, false, 6400)); }                                                         // and now the script's own way is free

    {Policy p; p.Begin(); State m; m.running = true; for (unsigned i = 0; i < 6; ++i) { p.Open(Hand::Down, 1000 + i); if (i < 5) p.Passed(1000 + i); } p.hands[5] = Hand::Use; p.openedAt = 2000;
     m.opened = 6; p.Hear(m, false); CHECK(!p.Late(true, true, 5000) && p.button && p.own.late);     // the button's clock says it only once
     {Policy q = p; CHECK(q.Step(false, false, 5100, h) == Do::Over && q.Dies(false)); }           // the partner's game is gone: the game's own end after all
     m.passed = 6; p.Hear(m, false); CHECK(p.Step(true, false, 5200, h) == Do::Press && h == Hand::Use && p.held == Hand::None); p.Passed(5250); CHECK(!p.button && p.Waits() == Hand::None); }

    {Policy p; p.Begin(); p.Open(Hand::Right, 1000); CHECK(p.Step(true, false, 5000, h) == Do::None && p.Step(true, false, 13000, h) == Do::Press);        // the partner is not in the scene: nobody dies for want of it
     p.NewLoad(); CHECK(!p.own.running && p.Step(true, false, 14000, h) == Do::None); }
    std::printf(failures ? "%d failures\n" : "ending: ok\n", failures); return failures != 0;
}