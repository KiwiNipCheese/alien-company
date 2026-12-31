// One player at a device at a time: the message, this player's use, the partner's, and what is refused (src/net/device_in_use_wire.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "net/device_in_use_wire.h"
using namespace aimp::device_in_use;
int main() {
    const Key save{0x447656CDu, 7}, read{0x023A6349u, 9}, hack{0xEB790540u, 9}; uint8_t b[32]{}; Message m, out;
    m = {State::Held, 5, save, 1200}; assert(Encode(m, b, sizeof(b)) == Bytes && Decode(b, Bytes, out) && out.icon == save && out.state == State::Held && out.sequence == 5 && out.ageMs == 1200);
    assert(!Decode(b, Bytes - 1, out) && !Decode(b, Bytes + 1, out) && !Encode(m, b, Bytes - 1));
    b[4] = Version + 1; assert(!Decode(b, Bytes, out)); b[4] = Version; b[5] = 3; assert(!Decode(b, Bytes, out)); b[5] = 2; b[0] ^= 1; assert(!Decode(b, Bytes, out));
    m.icon = {}; assert(!Encode(m, b, sizeof(b))); m.state = State::Free; assert(Encode(m, b, sizeof(b))); m.sequence = 0; assert(!Encode(m, b, sizeof(b)));

    Now none, held, still, away; none.able = held.able = still.able = away.able = true;
    held.interaction = still.interaction = away.interaction = 0xD0FD9417u; held.device = still.device = away.device = true; held.animated = held.authored = away.animated = away.authored = true; away.at[0] = 5;
    {   // a press, the weapon goes away, the device holds, lets go
        Own o; o.Press(save, 2, 1000); assert(o.Says(1000) == State::Pressed); o.Step(none, 1500); assert(o.Says(1500) == State::Pressed);
        o.Step(held, 1800); assert(o.Says(1800) == State::Held); o.Step(none, 2000); assert(o.Says(2000) == State::Held); o.Step(held, 2300); o.Step(none, 2700); o.Step(none, 2900); assert(o.Says(2900) == State::Free);
    }
    {   // it never begins: said for a moment only. A prompt that is not known to hold: never said before it does. Things to take: never.
        Own o; o.Press(save, 2, 0); assert(o.Says(kBeginMs) == State::Pressed && o.Says(kBeginMs + 1) == State::Free); o.Step(none, kWaitMs + 1); assert(o.state == State::Free);
        o.Press(save, 1, 0); assert(o.Says(1) == State::Free); o.Step(held, 700); assert(o.Says(700) == State::Held); o.Clear("x"); o.Press(save, 0, 0); assert(o.state == State::Free);
        o.Step(held, 5); assert(o.state == State::Free);                       // held by a script, not by a prompt
    }
    {   // down, dead or alone; far from it; nothing moves in a device that always moves its user; the longest use
        Own o; o.Press(save, 2, 0); o.Step(held, 1); Now down = held; down.able = false; o.Step(down, 2); assert(o.state == State::Free);
        o.Press(save, 2, 0); o.Step(held, 1); o.Step(away, 2); assert(o.state == State::Free);
        o.Press(save, 2, 0); o.Step(held, 1); for (uint32_t t = 100; t <= kStillMs; t += 100) o.Step(still, t); assert(o.state == State::Held); o.Step(still, kStillMs + 200); assert(o.state == State::Free);
        o.Press(save, 2, 0); uint32_t t = 1; for (; o.state == State::Free || t < 5; t += 100) o.Step(held, t); for (; o.state != State::Free; t += 100) o.Step(held, t); assert(t > kDeviceMs && t < kDeviceMs + 500);
        Now screen = still; screen.device = false; o.Press(read, 2, 0); for (t = 1; t < kScreenMs - 200; t += 100) { o.Step(screen, t); assert(o.state != State::Free); } o.Step(screen, kScreenMs + 200); assert(o.state == State::Free);
    }
    Own idle;
    {   // the partner's use, said again; one lost message changes nothing; its end, silence, down
        Partner p; assert(p.Hear({State::Pressed, 1, read, 0}, 0) && Refuses(p, idle, read, 2, 0) && Refuses(p, idle, hack, 2, 0) && !Refuses(p, idle, save, 2, 0) && !Refuses(p, idle, read, 0, 0));
        assert(p.Hear({State::Held, 3, read, 0}, 500) && !p.Hear({State::Free, 2, {}, 0}, 510)); p.Step(true, 2400); assert(Refuses(p, idle, read, 2, 2400));      // 2 came late
        assert(p.Hear({State::Free, 4, {}, 0}, 2450) && !Refuses(p, idle, read, 2, 2450)); assert(!p.Hear({State::Held, 3, read, 0}, 2460) && !p.At(read));
        p.Hear({State::Held, 5, read, 0}, 3000); p.Step(true, 3000 + kSilentMs); assert(p.At(read)); p.Step(true, 3001 + kSilentMs); assert(!p.At(read));
        p.Hear({State::Held, 6, read, 0}, 9000); p.Step(false, 9001); assert(!p.At(read));
        // Down: its own game says "at it" until it knows. Up again it has let go in between, and the next use counts.
        p.Hear({State::Held, 7, read, 0}, 9050); assert(!p.At(read) && !Refuses(p, idle, read, 2, 9050)); p.Step(true, 9060); assert(!p.At(read));
        p.Hear({State::Free, 8, {}, 0}, 9100); p.Hear({State::Held, 9, read, 0}, 9200); assert(p.At(read));
    }
    {   // never for good: a partner that says it for ever is not believed for ever, until it has let go
        Partner p; uint32_t t = 0, n = 0; for (; t <= kMaxMs + 1000; t += kSayMs) { p.Hear({State::Held, ++n, save, t}, t); p.Step(true, t); } assert(!p.At(save));
        p.Hear({State::Held, ++n, save, 0}, t); assert(!p.At(save)); p.Hear({State::Held, ++n, read, 0}, t); assert(p.At(read)); p.Hear({State::Free, ++n, {}, 0}, t); p.Hear({State::Held, ++n, save, 0}, t); assert(p.At(save));
    }
    {   // both pressed within the link's delay: whoever is in it stays in it, and its device's other prompts answer
        Partner p; Own o; o.Press(read, 2, 100); p.Hear({State::Pressed, 1, read, 0}, 200); o.Step(held, 600); assert(!Refuses(p, o, hack, 2, 700));
        o.Clear("x"); assert(Refuses(p, o, read, 2, 1200));
    }
    std::puts("device in use: message, own use, partner's use, refusals PASS"); return 0;
}
