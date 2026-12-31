// Handing an item over: the message, what is chosen, the giver's open offer, the receiver's memory (src/net/give_item_wire.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "net/give_item_wire.h"
using namespace aimp::give_item;
int main() {
    const auto kit = uint8_t(Find("small_medikit")), shells = uint8_t(Find("shotgun_shells")), scrap = uint8_t(Find("scrap")), gel = uint8_t(Find("gel")); assert(Find("keycard") < 0 && Find(nullptr) < 0);
    for (unsigned i = 0; i < Count; ++i) { assert(Items[i].amount && std::strlen(Items[i].name) < 32 && Find(Items[i].name) == int(i)); }
    uint8_t b[32]{}; Message m, out;
    m = {Kind::Offer, Why::Taken, shells, 7, 4}; assert(Encode(m, b, sizeof(b)) == Bytes && Decode(b, Bytes, out) && out.item == shells && out.count == 4 && out.serial == 7);
    assert(!Decode(b, Bytes - 1, out) && !Encode(m, b, Bytes - 1)); b[4] = 2; assert(!Decode(b, Bytes, out));
    m.count = 5; assert(!Encode(m, b, sizeof(b))); m.count = 0; assert(!Encode(m, b, sizeof(b)));                      // never more than one press hands over
    m = {Kind::Answer, Why::Full, kit, 7, 0}; assert(Encode(m, b, sizeof(b)) && Decode(b, Bytes, out) && out.why == Why::Full); m.why = Why::Taken; assert(!Encode(m, b, sizeof(b))); m.count = 1; assert(Encode(m, b, sizeof(b)));
    m.item = Count; assert(!Encode(m, b, sizeof(b)));
    {   // the hand first, then the gun's spare rounds, then parts
        Stock s; assert(Choose(s).item < 0); s.have[scrap] = 40; s.limit[scrap] = 100; s.have[gel] = 5; s.limit[gel] = 6; auto c = Choose(s); assert(c.item == gel && c.count == 1);
        s.friendHas[gel] = 6; assert(Choose(s).item == scrap); s.friendHas[scrap] = 100; assert(Choose(s).item < 0); s.friendHas[scrap] = 99; assert(Choose(s).count == 10); s.friendHas[gel] = 0;
        s.have[gel] = 1; c = Choose(s); assert(c.item == scrap && c.count == 10); s.gun = true; assert(Choose(s).item < 0);                       // a gun without spare rounds: not parts instead
        s.ammo = shells; assert(Choose(s).item < 0); s.have[shells] = 3; c = Choose(s); assert(c.item == shells && c.count == 3); s.have[shells] = 30; assert(Choose(s).count == 4);
        s.held = kit; assert(Choose(s).item < 0); s.have[kit] = 2; c = Choose(s); assert(c.item == kit && c.count == 1);
    }
    {   // nothing is lost: all taken, some taken, none taken, no answer
        Open o; o.Begin(9, shells, 4, 1000); assert(!o.Again(1500) && o.Again(2000) && !o.Again(2100) && !o.Late(4999) && o.Late(5000));
        assert(o.Answer({Kind::Answer, Why::Taken, shells, 8, 4}) == -1 && o.Answer({Kind::Offer, Why::Taken, shells, 9, 4}) == -1 && o.Answer({Kind::Answer, Why::Taken, shells, 9, 1}) == 3 && !o.on);
        assert(o.Answer({Kind::Answer, Why::Taken, shells, 9, 1}) == -1 && o.GiveUp() == 0);                                  // said twice
        o.Begin(10, kit, 1, 0); assert(o.Answer({Kind::Answer, Why::Full, kit, 10, 0}) == 1); o.Begin(11, kit, 1, 0); assert(o.Answer({Kind::Answer, Why::Taken, kit, 11, 1}) == 0);
        o.Begin(12, kit, 1, 0); assert(o.GiveUp() == 1 && o.Answer({Kind::Answer, Why::Taken, kit, 12, 1}) == -1);
    }
    {   Known k; assert(!k.Of(0) && !k.Of(5)); k.Keep({Kind::Answer, Why::Taken, kit, 5, 1}); assert(k.Of(5) && k.Of(5)->count == 1); for (uint32_t i = 6; i < 14; ++i) k.Keep({Kind::Answer, Why::Full, kit, i, 0}); assert(!k.Of(5) && k.Of(13)); }
    {   // the held button: once, not before its time, never when a prompt took the press
        Hold h; assert(!h.Step(true, 100) && !h.Step(true, 699) && h.Step(true, 700) && !h.Step(true, 2000) && !h.Step(false, 2100) && !h.Step(true, 2200) && h.Step(true, 2800));
        h.Step(false, 3000); h.Step(true, 3100); h.Prompt(); assert(!h.Step(true, 9000)); h.Step(false, 9100); h.Step(true, 9200); assert(h.Step(true, 9800));
    }
    char text[64]; Amount(text, sizeof(text), kit, 1); assert(std::string(text) == "1 medkit"); Amount(text, sizeof(text), shells, 4); assert(std::string(text) == "4 shotgun shells");
    std::puts("give item: message, choice, offer, memory PASS"); return 0;
}
