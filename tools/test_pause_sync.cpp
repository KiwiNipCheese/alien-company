// Co-op pause (src/net/pause_sync.h): the PSE1 wire, the frozen session clock that every
// session deadline reads (core/session_clock.h maps the mod's GetTickCount through
// pause_sync::Clock), and the mirrored-pause policy, alone and as two linked games
// holding a 90 s pause across every session_timeouts.h bound. Native menu operations
// are modelled by a flag; the twin scenarios pause_host / pause_client prove them.
#include "net/pause_sync.h"
#include "net/frame_window.h"
#include "net/session_timeouts.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <crtdbg.h>
using namespace aimp;
namespace ps = aimp::pause_sync;
namespace st = aimp::session_timeouts;

namespace {

void Wire()
{
    ps::Notice n; n.stream = 0x1122334455667788ull; n.sequence = 7; n.paused = true; n.reason = ps::Reason::Script; n.heldMs = 91000;
    uint8_t bytes[ps::Bytes];
    assert(ps::Encode(n, bytes, sizeof(bytes)) == ps::Bytes);
    assert(ps::IsNotice(bytes, sizeof(bytes)));
    ps::Notice back;
    assert(ps::Decode(bytes, sizeof(bytes), back));
    assert(back.stream == n.stream && back.sequence == 7 && back.paused && back.reason == ps::Reason::Script && back.heldMs == 91000);
    // A resume carries no reason; a paused notice with an unknown reason is refused.
    ps::Notice resume = n; resume.paused = false; resume.reason = ps::Reason::None;
    assert(ps::Encode(resume, bytes, sizeof(bytes)) == ps::Bytes && ps::Decode(bytes, sizeof(bytes), back) && !back.paused);
    ps::Notice bad = n; bad.paused = false;                     // a reason without a pause
    assert(!ps::Encode(bad, bytes, sizeof(bytes)));
    bad = n; bad.stream = 0;
    assert(!ps::Encode(bad, bytes, sizeof(bytes)));
    // Versioned: another version is still recognised as PSE1 (counted), never decoded.
    assert(ps::Encode(n, bytes, sizeof(bytes)) == ps::Bytes);
    bytes[4] = 2;
    assert(ps::IsNotice(bytes, sizeof(bytes)) && !ps::Decode(bytes, sizeof(bytes), back));
    bytes[4] = ps::Version;
    assert(!ps::Decode(bytes, sizeof(bytes) - 1, back));
    bytes[7] = 1;
    assert(!ps::Decode(bytes, sizeof(bytes), back));
    const uint8_t other[8] = {'N', 'T', 'S', '1', 1, 0, 0, 0};
    assert(!ps::IsNotice(other, sizeof(other)));
    // One stream at a time; old or repeated sequences are stale; a new stream restarts.
    ps::Receiver r;
    ps::Notice a; a.stream = 5; a.sequence = 10;
    assert(r.Admit(a)); assert(!r.Admit(a));
    a.sequence = 9; assert(!r.Admit(a));
    a.sequence = 11; assert(r.Admit(a));
    a.stream = 6; a.sequence = 1; assert(r.Admit(a));
}

void Clock()
{
    // Continuity at both edges and across the 32-bit wrap.
    for (uint32_t start : {1000u, 0xFFFFF000u})
    {
        ps::Clock c;
        uint32_t base = start;
        assert(c.Map(base) == start);
        base += 500;
        const uint32_t before = c.Map(base);
        c.Freeze(base);
        assert(c.Map(base) == before);
        base += 90000;                                   // a 90 s pause
        assert(c.Map(base) == before && c.FrozenFor(base) == 90000);
        assert(c.Thaw(base) == 90000);
        assert(c.Map(base) == before);                   // no jump at the thaw
        base += 250;
        assert(c.Map(base) == before + 250);
        assert(c.offset == 90000);
        c.Freeze(base); base += 1000; c.Thaw(base);      // a second pause adds up
        assert(c.offset == 91000 && c.Map(base) == before + 250);
        assert(c.Thaw(base) == 0);                       // thaw without freeze: no-op
    }
    // Every session_timeouts.h bound armed before a pause survives a 90 s pause and fires
    // only after its own span of running time.
    for (uint32_t bound : {st::kPeerReceiptMs, st::kNativeApplicationMs, st::kPeerSilenceMs, st::kOrderedEventMaxAgeMs,
                           st::kBootstrapReadyMs, st::kLevelTransitionLoadMs})
    {
        ps::Clock c;
        uint32_t base = 0x7FFFFF00u;
        const uint32_t armed = c.Map(base);
        base += 100;
        c.Freeze(base);
        for (int s = 0; s < 90; ++s) { base += 1000; assert(uint32_t(c.Map(base) - armed) <= 100); }
        c.Thaw(base);
        base += bound - 100;
        assert(uint32_t(c.Map(base) - armed) == bound);  // not before its own span
        assert(!(uint32_t(c.Map(base) - armed) > bound));
        base += 1;
        assert(uint32_t(c.Map(base) - armed) > bound);   // and then it fires as before
    }
    // The frame clock (net/frame_window.h) fed from the session clock: a paused frame adds
    // nothing (0 ms is not a frame), and the first frame after the thaw is an ordinary one.
    frame_window::LocalClock local;
    ps::Clock c;
    uint32_t base = 5000;
    for (int i = 0; i < 20; ++i) { base += 33; local.Record(c.Map(base)); }
    assert(local.frameMs.load() == 33);
    c.Freeze(base);
    for (int i = 0; i < 2700; ++i) { base += 33; local.Record(c.Map(base)); }
    assert(local.frameMs.load() == 33);
    base += 10; c.Thaw(base);
    base += 33; local.Record(c.Map(base));
    assert(local.frameMs.load() == 43 || local.frameMs.load() == 33);
    assert(local.frameMs.load() <= frame_window::kMaxFrameMs);
}

ps::Input In(uint64_t now, bool menu, bool connected = true, bool enabled = true)
{
    ps::Input in; in.nowMs = now; in.menuOpen = menu; in.connected = connected; in.enabled = enabled; return in;
}

ps::Notice From(uint64_t stream, uint32_t sequence, bool paused)
{
    ps::Notice n; n.stream = stream; n.sequence = sequence; n.paused = paused; n.reason = paused ? ps::Reason::Menu : ps::Reason::None;
    return n;
}

void OwnerPause()
{
    ps::Policy p;
    uint64_t now = 1000;
    auto o = p.Update(In(now, false));
    assert(o.send && !o.advertise && !o.freeze && o.action == ps::Action::None);   // initial state announced once
    assert(!p.Next(9, now).paused);
    o = p.Update(In(now += 16, false));
    assert(!o.send);
    // twin-pause:1: the owner opens its menu.
    p.ScriptOpen();
    o = p.Update(In(now += 16, false));
    assert(o.action == ps::Action::Open && !o.freeze && p.OpenPending());
    o = p.Update(In(now += 16, true));
    assert(o.advertise && o.freeze && o.send && p.Owner() && !p.Mirrored() && o.action == ps::Action::None);
    const auto n = p.Next(9, now);
    assert(n.paused && n.reason == ps::Reason::Script && n.sequence == 2);
    // Refreshed every RefreshMs while it lasts (real time), frozen throughout.
    unsigned sends = 0;
    for (int i = 0; i < 90 * 60; ++i) { o = p.Update(In(now += 16, true)); assert(o.freeze && o.advertise); sends += o.send; if (o.send) p.Next(9, now); }
    assert(sends >= 85 && sends <= 87);
    // twin-pause:0 resumes it.
    p.ScriptClose();
    o = p.Update(In(now += 16, true));
    assert(o.action == ps::Action::Close);
    o = p.Update(In(now += 16, false));
    assert(!o.advertise && !o.freeze && o.send && !p.Next(9, now).paused);
    assert(p.Stats().ownerPauses == 1 && p.Stats().scriptOpens == 1 && p.Stats().scriptCloses == 1);
    // A player's own Esc (no request of ours) is an owner pause with reason Menu.
    o = p.Update(In(now += 5000, true));
    assert(o.advertise && o.freeze && p.Next(9, now).reason == ps::Reason::Menu);
    // Not connected or not enabled: nothing is frozen or sent, no menu is driven.
    ps::Policy solo;
    o = solo.Update(In(now, true, false));
    assert(!o.freeze && !o.send && !o.advertise && o.action == ps::Action::None);
    ps::Policy off;
    off.Receive(From(3, 1, true), now);
    o = off.Update(In(now, false, true, false));
    assert(!o.freeze && !o.send && o.action == ps::Action::None && !off.PeerPaused());
}

void MirroredPause()
{
    ps::Policy p;
    uint64_t now = 1000;
    p.Update(In(now, false));
    assert(p.Receive(From(7, 1, true), now));
    auto o = p.Update(In(now += 16, false));
    assert(o.freeze && o.action == ps::Action::Open && !o.advertise);   // the partner paused: ours opens
    o = p.Update(In(now += 16, true));
    assert(o.freeze && p.Mirrored() && !p.Owner() && !o.advertise && !o.send);
    // Our player dismisses the partner's pause: it comes back after ReopenMs.
    o = p.Update(In(now += 16, false));
    assert(o.freeze && o.action == ps::Action::None && p.Stats().dismissed == 1);
    uint64_t reopened = 0;
    for (int i = 0; i < 200 && !reopened; ++i) { o = p.Update(In(now += 16, false)); if (o.action == ps::Action::Open) reopened = now; }
    assert(reopened && p.Stats().reasserts == 1);
    o = p.Update(In(now += 16, true));
    assert(p.Mirrored() && p.Stats().mirrorOpens == 2);
    // Refreshes keep it; a stale sequence changes nothing.
    assert(p.Receive(From(7, 2, true), now));
    assert(!p.Receive(From(7, 2, false), now) && p.PeerPaused());
    // The partner resumes: ours closes, the clock thaws once the menu is gone.
    assert(p.Receive(From(7, 3, false), now));
    o = p.Update(In(now += 16, true));
    assert(o.action == ps::Action::Close && o.freeze);                  // our menu is still up this frame
    o = p.Update(In(now += 16, false));
    assert(!o.freeze && p.Stats().mirrorCloses == 1 && p.Stats().dismissed == 1);
    // A refused open (the game could not pause right now) is retried every ReopenMs.
    assert(p.Receive(From(7, 4, true), now));
    unsigned opens = 0;
    for (int i = 0; i < 400; ++i) { o = p.Update(In(now += 16, false)); opens += o.action == ps::Action::Open; assert(o.freeze); }
    assert(opens >= 3 && p.Stats().mirrorRefused >= 2);
    // A partner that stops refreshing lapses after PeerLapseMs (real time): ours closes, the clock runs.
    o = p.Update(In(now += 16, true));
    assert(p.Mirrored() && o.freeze);
    now += ps::PeerLapseMs;
    o = p.Update(In(now, true));
    assert(!o.freeze || o.action == ps::Action::Close);
    assert(o.action == ps::Action::Close && p.Stats().lapses == 1 && !p.PeerPaused());
    o = p.Update(In(now += 16, false));
    assert(!o.freeze);
    // A session that ends while the partner's pause is mirrored closes it too.
    assert(p.Receive(From(7, 5, true), now));
    o = p.Update(In(now += 16, false)); assert(o.action == ps::Action::Open);
    o = p.Update(In(now += 16, true)); assert(p.Mirrored());
    o = p.Update(In(now += 16, true, false));
    assert(o.action == ps::Action::Close && !o.freeze && !p.PeerPaused());
}

// Two games linked by PSE1 (delivered next frame), each with its session clock.
struct Game {
    ps::Policy policy; ps::Clock clock; uint64_t stream; bool menu = false;
    ps::Action pending = ps::Action::None; bool canPause = true;
    uint32_t armed = 0; bool expired = false;
};

void TwoGames(bool hostPauses)
{
    Game host, client; host.stream = 0xA; client.stream = 0xB;
    Game* games[2] = {&host, &client};
    Game& owner = hostPauses ? host : client;
    Game& partner = hostPauses ? client : host;
    uint64_t now = 50000;
    uint32_t base = 0xFFFF0000u;            // both mod clocks wrap during the run
    ps::Notice inflight[2]; bool has[2] = {false, false};
    for (Game* g : games) g->armed = g->clock.Map(base);
    auto frame = [&](int i) {
        Game& g = *games[i];
        if (has[1 - i]) { g.policy.Receive(inflight[1 - i], now); has[1 - i] = false; }
        // The native menu operation queued last frame happened (twin: trigger pass).
        if (g.pending == ps::Action::Open && g.canPause) g.menu = true;
        if (g.pending == ps::Action::Close) g.menu = false;
        g.pending = ps::Action::None;
        const auto o = g.policy.Update(In(now, g.menu));
        if (o.action != ps::Action::None) g.pending = o.action;
        if (o.send) { inflight[i] = g.policy.Next(g.stream, now); has[i] = true; }
        if (o.freeze) g.clock.Freeze(base); else g.clock.Thaw(base);
        // A native-application wait armed before the pause (kNativeApplicationMs).
        if (uint32_t(g.clock.Map(base) - g.armed) > st::kNativeApplicationMs) g.expired = true;
    };
    auto step = [&](uint32_t ms) { now += ms; base += ms; frame(0); frame(1); };
    for (int i = 0; i < 30; ++i) step(33);
    owner.policy.ScriptOpen();
    for (int i = 0; i < 10; ++i) step(33);
    assert(owner.menu && partner.menu && owner.policy.Owner() && partner.policy.Mirrored());
    // Hold 90 s, longer than every 60 s bound; nothing expires on either side.
    for (int i = 0; i < 90 * 30; ++i) { step(33); assert(owner.menu && partner.menu); }
    for (Game* g : games) assert(!g->expired && g->clock.frozen);
    owner.policy.ScriptClose();
    for (int i = 0; i < 10; ++i) step(33);
    assert(!owner.menu && !partner.menu);
    for (Game* g : games) { assert(!g->clock.frozen && !g->expired); assert(g->clock.offset >= 89000 && g->clock.offset <= 91500); }
    // Both clocks were frozen for the same span within a couple of frames: the peers' views agree.
    assert(uint32_t(host.clock.offset - client.clock.offset + 200) <= 400);
    // The wait then fires after its own running time, as before.
    int steps = 0;
    for (; steps < 2000 && !(owner.expired && partner.expired); ++steps) step(33);
    assert(owner.expired && partner.expired);
    assert(steps * 33 >= int(st::kNativeApplicationMs) - 2000);   // ~60 s of running time after the resume, not before
}

void BothPause()
{
    // Both players pause; each stays paused until both resumed.
    ps::Policy a, b; uint64_t now = 1000;
    a.Update(In(now, false)); b.Update(In(now, false));
    auto oa = a.Update(In(now += 16, true)); auto ob = b.Update(In(now, true));
    assert(oa.advertise && ob.advertise);
    b.Receive(From(1, 2, true), now); a.Receive(From(2, 2, true), now);
    oa = a.Update(In(now += 16, false));                          // a resumes; b is still paused: a pauses for b
    assert(oa.freeze && !oa.advertise && oa.send && oa.action == ps::Action::Open);
    oa = a.Update(In(now += 16, true));
    assert(a.Mirrored() && oa.freeze && !oa.advertise);
    a.Receive(From(2, 3, false), now);                            // b resumes
    oa = a.Update(In(now += 16, true));
    assert(oa.action == ps::Action::Close);
    oa = a.Update(In(now += 16, false));
    assert(!oa.freeze);
}

} // namespace

int main()
{
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    Wire();
    Clock();
    OwnerPause();
    MirroredPause();
    TwoGames(true);
    TwoGames(false);
    BothPause();
    std::puts("pause_sync: ok");
    return 0;
}
