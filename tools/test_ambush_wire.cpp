// The Alien's trap in a ceiling vent for two players: the message, what the host knows, what the friend shows (src/net/ambush_wire.h).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "net/ambush_wire.h"
using namespace aimp::vent_ambush;
int main() {
    const Key node{0x4753283E, 0xE9757763}, other{0xCBB5BCB8, 0x11}, alien{0xB360341C, 0x137AE874}, second{0xB360341C, 0x183B2F86};
    assert(VariantOf(node.leaf) && VariantOf(node.leaf)->victim == 0x463BBFB7u && !VariantOf(0) && !VariantOf(0x15E2A7D8u));
    assert(!Armed(3, true) && Armed(4, true) && Armed(5, true) && Armed(6, true) && !Armed(6, false) && !Armed(7, true) && !Armed(0, true));
    uint8_t b[96]{};
    {   // both messages, and nothing else
        Tell t, o; t.stream = 5; t.sequence = 1; assert(Encode(t, b, sizeof(b)) == kTellBytes && Decode(b, kTellBytes, o) && !o.count);
        t.count = 2; t.vents[0] = {node, alien}; assert(!Encode(t, b, sizeof(b))); t.vents[1] = {other, second}; t.kill = {3, node, Victim::Client, 70};
        assert(Encode(t, b, sizeof(b)) && Decode(b, kTellBytes, o) && o.vents[1] == t.vents[1] && o.kill.serial == 3 && o.kill.victim == Victim::Client && o.kill.ageMs == 70 && o.kill.node == node);
        Answer a, p; assert(!Decode(b, kTellBytes, p) && !Decode(b, kTellBytes - 1, o)); b[0] ^= 1; assert(!Decode(b, kTellBytes, o)); b[0] ^= 1; b[4] = 2; assert(!Decode(b, kTellBytes, o));
        t.vents[1].node = node; assert(!Encode(t, b, sizeof(b))); t.vents[1].node = {0x15E2A7D8u, 1}; assert(!Encode(t, b, sizeof(b)));
        a.stream = 5; a.sequence = 1; a.count = 1; a.shown[0].node = node; a.shown[0].shownMs = 9; assert(Encode(a, b, sizeof(b)) == kAnswerBytes && Decode(b, kAnswerBytes, p) && p.shown[0].shownMs == 9 && !Decode(b, kAnswerBytes, o));
    }
    // One vent from the Alien's arrival to its kill, over a link of 100 ms each way.
    Host h; h.stream = 77; Friend f; Tell t; Answer a; Vent v; unsigned row = 9; Kill k;
    assert(!h.Next(1000, t) && !h.See(0x1000, {}, 1000));                                                      // nothing armed: nothing is said
    assert(h.See(0x1000, {node, alien}, 10000) && !h.See(0x1000, {node, alien}, 10010) && h.Next(10010, t) && t.count == 1 && !h.Next(10020, t));
    assert(!h.Warned(node, 10020) && !h.Visible(node, 12499) && h.Visible(node, 12500));
    assert(f.Hear(t) && !f.Stop(v) && f.Start(v, row) && v.node == node && row == 0); f.Started(row, v, 10110); assert(!f.Start(v, row));
    assert(f.Next(10110, a) && a.shown[0].shownMs == 0 && !f.Next(10200, a) && h.Hear(a, 10210) && !h.Warned(node, 10210));
    assert(!h.Next(10400, t) && h.Next(10510, t));                                                             // the whole state again every half second
    assert(f.Next(12580, a) && a.shown[0].shownMs == 2470 && h.Hear(a, 12680) && !h.Warned(node, 12680));      // not long enough yet, whatever the host's clock says
    assert(f.Next(12830, a) && h.Hear(a, 12930) && h.Warned(node, 12930) && !h.Warned(other, 12930) && !h.Warned(node, 16000));      // ... and an old answer proves nothing
    assert(f.Next(13900, a) && h.Hear(a, 14000) && h.Warned(node, 14100));
    h.Killed(node, Victim::Client, 14100); assert(h.See(0x1000, {}, 14100) && !h.Warned(node, 14100) && h.Next(14110, t) && t.count == 0 && t.kill.victim == Victim::Client);
    assert(f.Hear(t) && f.KillDue(14210, 14215, k) && k.node == node && !f.KillDue(14210, 14220, k) && f.Stop(v) && v.node == node && !f.Stop(v) && !f.Start(v, row));
    assert(f.Next(14230, a) && a.killSerial == 1 && !a.count && h.Hear(a, 14330) && !h.Next(20000, t));         // answered, nothing armed: silence
    // Armed again at once: the friend is warned anew, its old answer does not count.
    assert(h.See(0x1000, {node, alien}, 15000) && !h.Warned(node, 15001)); assert(h.Next(15001, t)); auto late = a; late.count = 1; late.shown[0].node = node; late.shown[0].shownMs = 9000; late.sequence = t.sequence; h.seen[0] = {node, 9000, 14900}; assert(!h.Warned(node, 15002));
    // The other Alien above another vent, and a third that finds no row; one leaves.
    assert(h.See(0x2000, {other, second}, 16000) && !h.See(0x3000, {{0xD27F06DE, 4}, second}, 16000) && h.Next(16001, t) && t.count == 2);
    assert(f.Hear(t) && f.Start(v, row)); f.Started(row, v, 16100); assert(f.Start(v, row)); f.Started(row, v, 16100); assert(!f.Start(v, row));
    assert(h.See(0x2000, {}, 17000) && h.Next(17001, t) && t.count == 1 && f.Hear(t) && f.Stop(v) && v.node == other && !f.Stop(v));
    // Older words arrive late; a repeated one counts; a kill told too late is not begun.
    Tell old = t; old.sequence -= 1; assert(!f.Hear(old) && f.Hear(t));
    h.Killed(node, Victim::Host, 18000); assert(h.Next(18000, t) && f.Hear(t) && !f.KillDue(18100, 19700, k) && f.playedKill == 2 && !f.KillDue(18100, 18101, k));
    // Two Aliens above one vent drool once.
    h.See(0x1000, {node, alien}, 19000); h.See(0x2000, {node, second}, 19000); assert(h.Next(19000, t) && t.count == 1);
    // A partner that never answers (an older one): told ten times quickly, then rarely, and never warned.
    unsigned said = 0; for (uint32_t now = 19000; now < 49000; now += 50) said += h.Next(now, t); assert(said > 10 && said < 20 && !h.Warned(node, 49000));
    // It is gone and comes again: everything is told anew, the old kill is not. A new world: nothing drools, and it begins again there.
    h.Partner(); assert(h.Next(49100, t) && t.count == 1 && t.kill.victim == Victim::None && !h.seen[0].node);
    Friend g; assert(g.Hear(t) && g.Start(v, row)); g.Started(row, v, 49200); g.NewWorld(); assert(!g.Start(v, row) && !g.Stop(v) && !g.Next(49250, a));
    // ... only when the host has said it again (the friend's own reload), not from what was said of the old world (the host's load of a save).
    assert(g.Hear(t) && g.Start(v, row)); g.Started(row, v, 49300); g.Silent(); assert(g.Stop(v) && !g.Start(v, row) && !g.Next(50000, a));
    h.NewWorld(); assert(h.Next(50000, t) && !t.count);
    {   // The Alien leaves and is above the same vent again at once; the friend's word about the first time is still under way (300 ms here, 400 with a resend).
        Host q; q.stream = 5; Friend r; q.See(0x1000, {node, alien}, 1000); assert(q.Next(1000, t) && r.Hear(t) && r.Start(v, row)); r.Started(row, v, 1100);
        assert(r.Next(5000, a) && a.shown[0].shownMs == 3900); const Answer way = a;
        assert(q.See(0x1000, {}, 5050) && q.Next(5050, t) && q.See(0x1000, {node, alien}, 5070) && q.Hear(way, 5100) && !q.Warned(node, 5101));
        assert(q.Next(5101, t) && q.Hear(way, 5102) && !q.Warned(node, 5103)); auto fresh = way; fresh.sequence = t.sequence; assert(q.Hear(fresh, 5200) && q.Warned(node, 5201));
        // The host loads a save: the same vent armed in the new world, the answer from the old one.
        q.NewWorld(); q.See(0x1000, {node, alien}, 6000); assert(q.Next(6000, t) && q.Hear(fresh, 6100) && !q.Warned(node, 6101));
        // The link falls silent for a moment right after a kill and the kill is told again: it is not played twice.
        q.Killed(node, Victim::Client, 7000); assert(q.Next(7000, t) && r.Hear(t) && r.KillDue(7100, 7101, k)); r.Silent(); assert(r.Hear(t) && !r.KillDue(7200, 7201, k)); }
    std::puts("vent ambush: message, host, friend PASS"); return 0;
}
