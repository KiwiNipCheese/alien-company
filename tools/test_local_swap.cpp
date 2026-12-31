// net/local_swap.h: the own player replaced in both running worlds; game/own_player_pin.h: the pins that outlive it.
#include "net/local_swap.h"
#include "game/own_player_pin.h"
#include <cassert>
#include <cstdio>
#include <deque>
using namespace aimp::local_swap;
namespace {
// Two games, a script that asks for its despawn at `asks` (0: never), a copy that takes `clear` ms to go and a body that takes `body` ms.
struct Game { Round r; uint32_t asks = 0, clear = 130, body = 800; uint32_t begunAt = 0, ranAt = 0, opened = 0, done = 0, image = 0; bool asked = false, copy = true, held = false, never = false, followed = false; };
struct Flight { uint32_t at; int to; Message m; };
void Run(Game (&g)[2], uint32_t delay, uint32_t until, bool lose = false) {
    std::deque<Flight> air; unsigned sent = 0;
    for (uint32_t t = 1000; t < until; t += 16) {
        for (auto i = air.begin(); i != air.end();) if (int32_t(t - i->at) >= 0) { g[i->to].r.Heard(i->m); i = air.erase(i); } else ++i;
        for (int k = 0; k < 2; ++k) { auto& x = g[k];
            if (x.asks && !x.asked && t >= x.asks) { x.asked = true; if (x.r.Holds()) x.held = true; else x.ranAt = t; }
            if (x.copy && x.begunAt && t - x.begunAt >= x.clear) x.copy = false;
            In in; in.held = x.held; in.cleared = !x.copy; in.running = x.ranAt && (x.never || t - x.ranAt < x.body); in.stands = !in.running;
            in.follows = k == 1; in.playing = x.opened && g[!k].opened && t - x.opened > 1000 && t - g[!k].opened > 1000;
            switch (x.r.Step(in, t)) {
            case Act::Begin: assert(x.copy || x.done); x.copy = true; x.begunAt = t; x.opened = 0; break;
            case Act::Release: assert(!x.copy && x.held); x.held = false; x.ranAt = t; break;      // never beside a copy
            case Act::Follow: assert(!x.copy && !x.asked && g[0].ranAt); x.ranAt = t; x.followed = true; break;
            case Act::Open: assert(!x.copy); x.opened = t; break;
            case Act::Done: x.done = t; x.copy = true; x.begunAt = 0; break;
            case Act::Image: x.image = t; return;
            default: break; }
            if (x.r.tell && !(lose && ++sent % 3 == 1)) { Message m; m.kind = x.r.Says(); m.hostNonce = 1; m.clientNonce = 2; m.sequence = 1; m.round = x.r.round; if (x.held || x.r.own) m.leaf = 5, m.parent = 6; air.push_back({t + delay, !k, m}); } }
    }
}
}
int main() {
    uint8_t b[Bytes + 1]{}; Message m, d;
    assert(!Encode(m, b, sizeof(b))); m.hostNonce = 0x1122334455667788ull; m.clientNonce = 9; m.sequence = 3; m.round = 2;
    for (auto k : {Kind::Away, Kind::Here}) { m.kind = k; assert(Encode(m, b, sizeof(b)) && Is(b, Bytes) && Decode(b, Bytes, d));
        assert(d.kind == k && d.hostNonce == m.hostNonce && d.clientNonce == 9 && d.sequence == 3 && d.round == 2); }
    assert(!Encode(m, b, Bytes - 1) && !Decode(b, Bytes - 1, d) && !Decode(b, Bytes + 1, d));
    b[35] = 1; assert(!Decode(b, Bytes, d)); b[39] = 1; assert(Decode(b, Bytes, d) && d.leaf == 0x01000000 && d.parent == 0x01000000); b[35] = b[39] = 0; b[6] = 3; assert(!Decode(b, Bytes, d)); b[6] = 1; b[7] = 1; assert(!Decode(b, Bytes, d)); b[7] = 0; b[0] ^= 1; assert(!Is(b, Bytes));
    for (const uint32_t delay : {0u, 100u, 300u}) for (const uint32_t late : {0u, 150u, 900u}) for (const bool lose : {false, true}) {   // both scripts, the second one a little later
        Game g[2]; g[0].asks = 2000; g[1].asks = 2000 + late; Run(g, delay, 12000, lose);
        for (auto& x : g) assert(x.done && !x.image && x.r.round == 1 && x.r.own && !x.r.Active() && x.ranAt);
        assert(g[0].opened - 2000 <= 1100 + late + 2 * delay + (lose ? 2 * TellMs : 0) + 64); }
    {   // Only one game's script does it: the other one only drops the copy and takes it back.
        Game g[2]; g[1].asks = 2000; Run(g, 100, 12000); assert(g[0].done && g[1].done && !g[0].r.own && !g[0].ranAt && g[1].r.own && g[0].r.round == 1 && g[1].r.round == 1); }
    for (const uint32_t delay : {0u, 100u}) {   // Only the host's does it: the friend's game does the same, once its own script had its time.
        Game g[2]; g[0].asks = 2000; Run(g, delay, 14000); assert(g[0].done && g[1].done && g[1].followed && g[1].ranAt - 2000 >= GraceMs && !g[0].image && !g[1].image && g[0].r.round == 1 && g[1].r.round == 1); }
    {   // Its script comes after all, when it has already said that it stands; and once more later, in a round of its own.
        Game g[2]; g[0].asks = 2000; g[0].body = 2500; g[1].asks = 3800; Run(g, 50, 14000); assert(g[0].done && g[1].done && g[1].ranAt && g[1].r.own); }
    {   Game g[2]; g[0].asks = g[1].asks = 2000; Run(g, 20, 9000); assert(g[0].done && g[1].done); for (auto& x : g) { x.asks = 1000; x.asked = false; x.ranAt = x.opened = x.done = 0; }
        Run(g, 20, 9000); assert(g[0].done && g[1].done && g[0].r.round == 2 && g[1].r.round == 2); }
    {   Game g[2]; g[0].asks = g[1].asks = 2000; g[0].clear = 60000; Run(g, 20, 30000); assert(g[0].image && g[0].image - 2000 <= ClearMs + 64 && !g[0].ranAt); }        // the copy never goes: nothing was released
    {   Game g[2]; g[0].asks = g[1].asks = 2000; g[1].never = true; Run(g, 20, 40000); assert(g[1].image && g[1].image - g[1].ranAt <= BodyMs + 64); }
    {   // The other game is gone.
        Round r; In in; in.held = true; assert(r.Step(in, 10) == Act::Begin && r.tell && r.Says() == Kind::Away); in.cleared = true; assert(r.Step(in, 200) == Act::Release);
        in.held = false; in.running = true; assert(r.Step(in, 300) == Act::None && !r.Holds()); in.running = false; in.stands = true; assert(r.Step(in, 1100) == Act::None && r.tell && r.Says() == Kind::Here);
        assert(r.Step(in, 10 + PeerMs) == Act::None && r.Step(in, 11 + PeerMs) == Act::Image && !r.Active() && *r.why); }
    {   // A link that does not come up again; one that is changed again before it did.
        Round r; Message a; a.kind = Kind::Here; a.round = 1; r.Heard(a); In in; in.cleared = in.stands = true; assert(r.Step(in, 1) == Act::Begin && r.Step(in, 100) == Act::None && r.Step(in, 1 + GraceMs) == Act::Open);
        auto n = r; assert(n.Step(in, 1 + GraceMs + LinkMs) == Act::None && n.Step(in, 2 + GraceMs + LinkMs) == Act::Image);
        in.held = true; assert(r.Holds() && r.Step(in, 3000) == Act::Begin && r.round == 2); }
    assert(SceneOf(0xB556D657, 0x2EE58F60) && SceneOf(0xB556D657, 0x2EE58F60)->zoneLeaf == 0x495B6166 && !SceneOf(0x97B42991, 0x1EC7D2E0));   // the suit lockers have none
    {   using namespace aimp::own_player; Replaced t; const Pin a{0x1000, 1, 7}, c{0x2000, 8, 7}; assert(!t.Has(1, a)); t.Add(1, a); t.Add(1, a); assert(t.count == 1 && t.Has(1, a) && !t.Has(1, c) && !t.Has(2, a) && !t.Has(1, {0x1000, 2, 7}));
        for (uint32_t i = 0; i < Replaced::kKept; ++i) t.Add(1, {0x3000 + i, 20 + i, 1}); assert(!t.Has(1, a) && t.Has(1, {0x3007, 27, 1})); t.Add(2, c); assert(t.Has(2, c) && !t.Has(1, {0x3007, 27, 1})); t.Add(2, {}); assert(t.count == 1); }
    std::puts("local swap PASS: frames, both scripts, one of them, late ones, lost frames, and every way back to the image");
}
