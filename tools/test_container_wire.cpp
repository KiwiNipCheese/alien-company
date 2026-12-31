#undef NDEBUG
#include <cassert>
#include "net/container_wire.h"
using namespace aimp::container_doors;
int main() {
    const Key k{0x799824AAu, 7}, other{0xE0BCEFBCu, 9}; uint8_t bytes[32]{}; Message m, out;
    // the message
    m = {Event::Opened, k, 1}; assert(Encode(m, bytes, sizeof(bytes)) == Bytes && Decode(bytes, Bytes, out) && out.key == k && out.event == Event::Opened && out.serial == 1);
    assert(!Decode(bytes, Bytes - 1, out) && !Decode(bytes, Bytes + 1, out) && !Encode(m, bytes, Bytes - 1));
    bytes[4] = Version + 1; assert(!Decode(bytes, Bytes, out)); bytes[4] = Version; bytes[5] = 4; assert(!Decode(bytes, Bytes, out)); bytes[5] = 1; bytes[0] ^= 1; assert(!Decode(bytes, Bytes, out));
    m.key.leaf = 0x12345678u; assert(!Encode(m, bytes, sizeof(bytes)));                          // only a known housing
    m = {Event::Emptied, {k.leaf, 0}, 1}; assert(!Encode(m, bytes, sizeof(bytes)));
    for (const auto& h : kHousings) { assert(h.script && HousingOf(h.script) == &h && (SpoolsOf(h.script) || (h.usable && h.openSound && h.closeSound))); }
    {   // a recorder's spools: named by the delay that starts them, no housing and no sound of its own; both listen to it: they turn until the last one is through
        const auto* r = HousingOf(kSpoolsStart); assert(r && !r->usable && !r->openSound && !HousingOf(kSpoolsStop) && SpoolsOf(kSpoolsStop) && !SpoolsOf(k.leaf));
        Message s{Event::Opened, {kSpoolsStart, 0xF0814595u}, 7}, back; uint8_t b[Bytes]; assert(Encode(s, b, sizeof(b)) == Bytes && Decode(b, Bytes, back) && back.key == s.key);
        Doors d; bool said = false; assert(d.Partner(s.key, Event::Opened, false) == Move::Open); d.Press(s.key, 1); assert(d.Own(s.key, Event::Opened, 1, said) && said);
        assert(d.Partner(s.key, Event::Closed, false) == Move::None && !d.Own(s.key, Event::Closed, 9, said) && said);
        assert(d.Partner(s.key, Event::Opened, false) == Move::Open); Key left; bool own = true; assert(d.Left(left, own) && left == s.key && !own);
    }
    bool tell = false;
    {   // the partner opens, closes: the door follows once each; a repeat changes nothing
        Doors d; assert(d.Partner(k, Event::Opened, false) == Move::Open && d.Partner(k, Event::Opened, false) == Move::None);
        assert(d.Partner(k, Event::Closed, false) == Move::Close && d.Partner(k, Event::Closed, false) == Move::None);
        assert(d.Partner(k, Event::Opened, false) == Move::Open && d.Partner(k, Event::Emptied, false) == Move::None && d.Partner(k, Event::Closed, false) == Move::None);
        // emptied open: this player opens the open one (its door does not swing again), leaves something in it (it stays open), told both times
        d.Press(k, 100); assert(d.Own(k, Event::Opened, 200, tell) && tell); assert(d.Own(k, Event::Closed, 900, tell) && tell);
    }
    {   // both at it: whoever leaves last shuts it
        Doors d; d.Press(k, 1); assert(!d.Own(k, Event::Opened, 2, tell) && tell); assert(d.Partner(k, Event::Opened, false) == Move::None);
        assert(d.Partner(k, Event::Closed, false) == Move::None); assert(!d.Own(k, Event::Closed, 9, tell) && tell);
        d.Press(k, 10); assert(!d.Own(k, Event::Opened, 11, tell)); assert(d.Partner(k, Event::Opened, false) == Move::None);
        assert(d.Own(k, Event::Closed, 12, tell) && tell); assert(d.Partner(k, Event::Closed, false) == Move::Close);
    }
    {   // this player emptied it: its door is done
        Doors d; d.Press(k, 1); assert(!d.Own(k, Event::Opened, 2, tell)); assert(!d.Own(k, Event::Emptied, 3, tell) && tell); assert(!d.Own(k, Event::Closed, 4, tell) && tell);
        assert(d.Partner(k, Event::Opened, true) == Move::None && d.Partner(k, Event::Closed, true) == Move::None);
    }
    {   // without a press it is the level's own business (empty from the start, a loaded save), and a press does not wait for ever
        Doors d; assert(!d.Own(k, Event::Opened, 5, tell) && !tell && !d.Own(k, Event::Emptied, 5, tell) && !tell);
        d.Partner(k, Event::Opened, false); assert(!d.Own(k, Event::Opened, 5, tell) && !tell && !d.Own(k, Event::Emptied, 6, tell) && !tell && !d.Own(k, Event::Closed, 6, tell) && !tell);
        d.Press(k, 100); assert(!d.Own(k, Event::Opened, 100 + kPressMs + 1, tell) && !tell);
    }
    {   // the partner is gone: what it held open is shut, what it emptied stays
        Doors d; d.Partner(k, Event::Opened, false); d.Partner(other, Event::Opened, false); d.Partner(other, Event::Emptied, false);
        Key left; bool own = true; assert(d.Left(left, own) && left == k && !own && !d.Left(left, own)); assert(d.Partner(k, Event::Closed, false) == Move::None);
    }
    {   // bounded: the one longest untouched makes room
        Doors d; for (uint32_t i = 1; i <= kDoors + 3; ++i) d.Partner({k.leaf, i}, Event::Opened, false);
        assert(d.count == kDoors && !d.Find({k.leaf, 1}) && !d.Find({k.leaf, 3}) && d.Find({k.leaf, 4}) && d.Find({k.leaf, kDoors + 3}));
    }
    return 0;
}
