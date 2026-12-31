// OAC1 and what is done with it (net/own_acts_wire.h, net/own_acts_policy.h): the friend's throws, shots, hidden bit; bullets at this player.
#include "net/own_acts_policy.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>
using namespace aimp::own_acts;
namespace ow = aimp::own_acts_wire;
using Hand = Throws::Hand;

static ow::Act Throw(uint32_t serial, uint32_t item, ow::Way way = ow::Way::Throw) {
    ow::Act a; a.kind = ow::Kind::Throw; a.stream = 5; a.sequence = serial; a.serial = serial; a.item = item; a.way = uint8_t(way);
    const float m[12] = {1, 0, 0, 4.7f, 0, 1, 0, 1.2f, 0, 0, 1, 38.81f}; std::memcpy(a.place, m, sizeof(m));
    if (way == ow::Way::Throw) { a.velocity[0] = 3; a.velocity[1] = 4; a.velocity[2] = 12; }
    return a;
}
static ow::Act Shot(uint32_t sequence, bool again = false) {
    ow::Act a; a.kind = ow::Kind::Shot; a.stream = 5; a.sequence = sequence; a.item = 1; a.amount = 1; a.again = again; a.place[0] = 2; a.place[2] = 3; return a;
}
static void Wire() {
    uint8_t b[ow::Bytes + 4]{}; ow::Act d;
    auto a = Throw(7, 0x1234ABCD); a.amount = 21.5f; a.ageMs = 40;
    assert(ow::Encode(a, b, sizeof(b)) == ow::Bytes && ow::Decode(b, ow::Bytes, d));
    assert(d.kind == a.kind && d.serial == 7 && d.item == a.item && d.sequence == 7 && d.stream == 5 && d.ageMs == 40 && d.amount == 21.5f && !std::memcmp(d.place, a.place, 48) && !std::memcmp(d.velocity, a.velocity, 12));
    assert(!ow::Decode(b, ow::Bytes - 1, d) && !ow::Decode(b, ow::Bytes + 1, d) && !ow::Encode(a, b, ow::Bytes - 1));
    for (unsigned at : {0u, 4u, 30u, 96u}) { b[at] ^= 1; assert(!ow::Decode(b, ow::Bytes, d)); b[at] ^= 1; }
    b[7] = 2; assert(!ow::Decode(b, ow::Bytes, d)); b[7] = 0; assert(ow::Decode(b, ow::Bytes, d));
    for (auto way : {ow::Way::Place, ow::Way::Drop}) { auto p = Throw(8, 3, way); assert(ow::Encode(p, b, sizeof(b)) && ow::Decode(b, ow::Bytes, d) && d.way == uint8_t(way)); }
    auto bad = a; bad.serial = 0; assert(!ow::Valid(bad)); bad = a; bad.item = 0; assert(!ow::Valid(bad)); bad = a; bad.way = 3; assert(!ow::Valid(bad));
    bad = a; bad.place[3] = std::nanf(""); assert(!ow::Valid(bad)); bad = a; bad.place[0] = 9; assert(!ow::Valid(bad)); bad = a; bad.velocity[1] = 501; assert(!ow::Valid(bad));
    bad = a; bad.amount = -1; assert(!ow::Valid(bad)); bad = a; bad.ageMs = uint16_t(ow::MaxAgeMs + 1); assert(!ow::Valid(bad)); bad = a; bad.stream = 0; assert(!ow::Valid(bad));
    ow::Act blast; blast.kind = ow::Kind::Blast; blast.stream = 5; blast.sequence = 9; blast.serial = 7; blast.item = 24; blast.place[0] = 1; assert(ow::Encode(blast, b, sizeof(b)) && ow::Decode(b, ow::Bytes, d) && d.item == 24);
    bad = blast; bad.place[3] = 1; assert(!ow::Valid(bad)); bad = blast; bad.velocity[0] = 1; assert(!ow::Valid(bad)); bad = blast; bad.serial = 0; assert(!ow::Valid(bad));
    auto shot = Shot(10, true); assert(ow::Encode(shot, b, sizeof(b)) && ow::Decode(b, ow::Bytes, d) && d.again);
    bad = shot; bad.amount = 0; assert(!ow::Valid(bad)); bad = shot; bad.serial = 1; assert(!ow::Valid(bad)); bad = shot; bad.item = 11; assert(!ow::Valid(bad));
    ow::Receiver r; assert(r.Admit(a) && !r.Admit(a)); auto next = a; next.sequence = 6; assert(!r.Admit(next)); next.sequence = 9; assert(r.Admit(next)); next.stream = 6; next.sequence = 1; assert(r.Admit(next) && !r.Admit(next));
}
static void Throwing() {
    ow::Act out;
    {   // The word, then the hand in time: once, by the hand, with the owner's numbers.
        Throws t; t.Told(Throw(1, 50), 1000); assert(!t.Due(1300, out)); assert(t.Own(50, 1310, out) == Hand::Make && out.serial == 1 && out.velocity[2] == 12);
        for (uint32_t at = 1310; at < 9000; at += 100) assert(!t.Due(at, out)); assert(t.made == 1 && !t.without); }
    {   // The hand first: nothing leaves it until the word.
        Throws t; assert(t.Own(50, 1000, out) == Hand::Keep && !t.Due(1200, out)); bool hand = false; t.Told(Throw(1, 50), 1210); assert(t.Due(1210, out, &hand) && hand && out.serial == 1); t.Made(1, true, 1210);
        assert(!t.Due(1211, out) && !t.Due(3000, out) && t.made == 1 && t.handFirst == 1 && !t.without); }
    {   // The hand never gets it out; and one that comes later than that has nothing left.
        Throws t; bool hand = true; t.Told(Throw(1, 50), 1000); assert(t.Due(1400, out, &hand) && !hand); t.Made(1, true, 1400); assert(t.without == 1 && !t.Due(1500, out)); assert(t.Own(50, 2600, out) == Hand::Nothing && t.late == 1 && t.made == 1);
        t.Told(Throw(2, 50), 6000); assert(t.Own(50, 6100, out) == Hand::Make && out.serial == 2); }
    {   // Its owner's screen showed no throw: nothing is thrown, and the next throw is not taken for it.
        Throws t; assert(t.Own(50, 1000, out) == Hand::Keep); assert(!t.Due(2600, out) && t.alone == 1); t.Told(Throw(1, 50), 2700); assert(!t.Due(2700, out) && t.Due(3100, out)); }
    {   // Another item is another throw.
        Throws t; t.Told(Throw(1, 50), 1000); assert(t.Own(51, 1010, out) == Hand::Keep); assert(t.Own(50, 1020, out) == Hand::Make); }
    {   // Refused natively: again without the hand, until it is given up.
        Throws t; t.Told(Throw(1, 50), 1000); assert(t.Own(50, 1100, out) == Hand::Make); t.Failed(1, 1100); assert(t.Due(1100, out)); t.Made(1, false, 1100); assert(!t.Due(1120, out) && t.Due(1160, out)); t.Made(1, true, 1160);
        assert(t.made == 1 && !t.Due(1300, out));
        Throws u; u.Told(Throw(1, 50), 1000); for (uint32_t at = 1400; u.Due(at, out); at += 60) u.Made(1, false, at); assert(u.givenUp == 1); }
    {   // Two in a row, the first without its hand.
        Throws t; t.Told(Throw(1, 50), 1000); assert(t.Due(1400, out)); t.Made(1, true, 1400); t.Told(Throw(2, 50), 2000); assert(t.Own(50, 2100, out) == Hand::Nothing); assert(t.Due(2400, out) && out.serial == 2); }
    // Any order, any delay: every throw of the owner once, nothing else.
    std::mt19937 rng(7); for (unsigned round = 0; round < 3000; ++round) {
        Throws t; struct Event { uint32_t at; bool word; uint32_t serial; }; std::vector<Event> events; uint32_t at = 1000 + rng() % 5000;
        const unsigned throwsOf = 1 + rng() % 4; for (unsigned i = 1; i <= throwsOf; ++i) { at += 1500 + rng() % 2500; events.push_back({at + rng() % 400, true, i}); if (rng() % 4) events.push_back({at + rng() % 900, false, i}); }
        std::vector<unsigned> thrown(throwsOf + 1); size_t done = 0; const uint32_t end = at + 6000;
        for (uint32_t now = 900; now < end; now += 16) {
            for (size_t i = 0; i < events.size(); ++i) if (events[i].at >= now && events[i].at < now + 16) { ++done;
                if (events[i].word) t.Told(Throw(events[i].serial, 50), now); else if (t.Own(50, now, out) == Hand::Make) { ++thrown[out.serial]; } }
            while (t.Due(now, out)) { ++thrown[out.serial]; t.Made(out.serial, true, now); } }
        assert(done == events.size()); for (unsigned i = 1; i <= throwsOf; ++i) assert(thrown[i] == 1); }
}
static void Shooting() {
    ow::Act out;
    { Shots s; s.Told(Shot(1), 1000); assert(!s.Due(1390, out)); assert(s.Copies(1395)); assert(!s.Due(5000, out) && s.byCopy == 1 && !s.published); }                 // the copy fires in time
    { Shots s; assert(s.Copies(1000)); s.Told(Shot(1), 1100); assert(!s.Due(3000, out) && s.byCopy == 1); }                                                                // it was first
    { Shots s; s.Told(Shot(1), 1000); assert(s.Due(1400, out) && out.place[2] == 3); assert(!s.Due(1401, out)); assert(!s.Copies(1900)); assert(s.Copies(1950) && s.silenced == 1); }   // heard, then its gun after all
    { Shots s; s.Told(Shot(1), 1000); assert(s.Due(1400, out)); assert(s.Copies(3500)); }                                                                                   // much later: a shot of its own
    { Shots s; assert(s.Copies(1000)); s.Told(Shot(1), 1050); s.Told(Shot(2), 1100); assert(s.Due(1500, out) && out.sequence == 2); }                                   // one sound answers for one shot
    { Shots s; s.Told(Shot(1), 1000); for (uint32_t i = 2; i < 12; ++i) s.Told(Shot(i, true), 1000 + 150 * i); }
    {   // A flame: the copy burns too, and the two do not count alike.
        Shots s; uint32_t q = 1; for (uint32_t now = 1000; now < 4000; now += 10) { if (now % 150 == 0) s.Told(Shot(q, q > 1), now), ++q; if (now % 230 == 0) assert(s.Copies(now)); assert(!s.Due(now, out)); } }
    {   // And one it does not have: heard as long as the friend burns.
        Shots s; uint32_t q = 1, heard = 0; for (uint32_t now = 1000; now < 4000; now += 10) { if (now % 150 == 0) s.Told(Shot(q, q > 1), now), ++q; heard += s.Due(now, out); } assert(heard > 10 && heard < q); }
}
static void Hiding() {
    using Do = Hidden::Do;
    const uint32_t flags = (1u << 13) | (1u << 31); const uint8_t told = PackHidden(flags, true);
    assert((told & kHidden) && HiddenFlags(told) == flags && !PackHidden(flags, false) && !PackHidden(1u << 31, true));
    assert(HiddenFlags(PackHidden((1u << 13) | (1u << 14) | (1u << 21) | (1u << 31), true)) == ((1u << 13) | (1u << 14) | (1u << 21) | (1u << 31)));
    assert(HiddenValid(0, 0) && !HiddenValid(0, 1) && HiddenValid(told, 0) && HiddenValid(told, 200) && !HiddenValid(2, 0) && !HiddenValid(64, 0) && !HiddenValid(kHidden, 0));
    HiddenInput i; i.body = 1; i.enabled = i.stream = i.fresh = true; i.told = told;
    { Hidden h; assert(h.Step(i, 1000) == Do::Nothing && h.Step(i, 1160) == Do::Hide && h.Step(i, 1200) == Do::Hide);                // the channel is down
      auto late = i; late.fresh = false; assert(h.Step(late, 5000) == Do::Hide);                                                       // samples that stop do not show it
      auto out = i; out.told = 0; assert(h.Step(out, 5100) == Do::Show && h.Step(out, 5110) == Do::Nothing); }
    { Hidden h; auto up = i; up.channel = true; assert(h.Step(up, 1000) == Do::Nothing && h.Step(up, 1900) == Do::Nothing && h.Step(up, 2000) == Do::Hide);   // up, but silent
      up.channelHolds = true; assert(h.Step(up, 2100) == Do::Nothing && !h.on);                                                       // it takes over
      up.channelHolds = up.channel = false; assert(h.Step(up, 2200) == Do::Nothing && h.Step(up, 2350) == Do::Hide); }                 // and breaks: hidden again
    { Hidden h; auto up = i; up.channel = true; up.fresh = false; for (uint32_t now = 1000; now < 9000; now += 100) assert(h.Step(up, now) == Do::Nothing); }   // the last sample before it went out
    { Hidden h; auto off = i; off.enabled = false; for (uint32_t now = 1000; now < 3000; now += 100) assert(h.Step(off, now) == Do::Nothing); }
    { Hidden h; h.Step(i, 1000); assert(h.Step(i, 1200) == Do::Hide); auto other = i; other.body = 2; assert(h.Step(other, 1210) == Do::Nothing); assert(h.Step(HiddenInput{}, 1300) == Do::Nothing); }
}
static void Covered() {
    const float gun[3] = {0, 1.4f, 0}, body[2][3] = {{0, 1.6f, 10}, {0, 1.1f, 10}};
    auto open = SeeCover(gun, body, 2, [](const float*, const float*) { return 1.f; }); assert(open.known && open.clear && open.point == 0 && open.metres > 10 && open.metres < 10.1f);
    auto desk = SeeCover(gun, body, 2, [](const float*, const float* to) { return to[1] > 1.5f ? 1.f : 0.4f; }); assert(desk.clear);
    auto lean = SeeCover(gun, body, 2, [](const float*, const float* to) { return to[1] > 1.5f ? 0.3f : 1.f; }); assert(lean.clear && lean.point == 1);
    auto wall = SeeCover(gun, body, 2, [](const float*, const float*) { return 0.5f; }); assert(wall.known && !wall.clear && wall.wallAt > 4.9f && wall.wallAt < 5.1f);
    auto none = SeeCover(gun, body, 2, [](const float*, const float*) { return -1.f; }); assert(!none.known && !none.clear);
}
static void Falling() {
    Falls f; assert(!f.Step(8, 1000)); float y = 8, v = 0; bool fell = false; unsigned told = 0;
    for (uint32_t now = 1125; now < 9000; now += 125) { v += 1.2f; y -= v * 0.125f; if (f.Step(y, now)) fell = true; else { ++told; assert(!fell && y > 7.f); } } assert(fell && told <= 3);   // through the floor: never again
    Falls r; float x = 7.3f; for (uint32_t now = 1000; now < 5000; now += 33) { x -= 0.01f; assert(!r.Step(x, now)); }                                                                      // rolls down a ramp
    Falls s; s.Step(8, 1000); assert(s.Step(6, 1200) && s.Step(5.99f, 1210) && !s.Step(5.95f, 1400));                                                                                        // drops a step and lies
}
int main() { Falling(); Wire(); Throwing(); Shooting(); Hiding(); Covered(); std::puts("own acts: wire, throws once, shots once, hidden bit, cover PASS"); }
