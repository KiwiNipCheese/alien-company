// Offline: movies watched together (net/movie_sync.h): the MOV1 wire and the policy of both machines, run against a
// model of the native chain (head -> 2 s fade -> movie -> end, or skipped and end), over a link with latency. Every
// case ends with both scripts having fired the same outputs exactly once and neither clock held. Also the generated
// movie catalog (tools/trigger-manifest/generate.py).
#include "net/movie_sync.h"
#include "game/movie_catalog.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

namespace ms = aimp::movie_sync;
namespace mc = aimp::movie_catalog;
namespace {
constexpr ms::Pair kMovie{0xF4BDABF5u, 0x7BA207BCu};
constexpr uint64_t kStep = 20, kLatency = 60;

struct Machine {
    ms::Policy policy;
    bool host = false, missing = false, chainBroken = false;
    uint64_t length = 76000, fade = 2000, stream = 0;
    bool headFired = false, playing = false; uint64_t fadeAt = 0, startedAt = 0, endsAt = 0;
    int starts = 0, ends = 0, skips = 0, presses = 0; bool frozen = false, everFrozen = false;
    uint64_t overAt = 0;
    bool press = false;

    void Script(uint64_t now, bool replayed = false) {       // the head's trigger
        if (headFired) return;
        if (!policy.LocalHead(kMovie, replayed, now)) return;
        headFired = true; fadeAt = now + fade;
    }
    void Movie(uint64_t now) {
        if (!policy.LocalMovie(kMovie, now)) return;
        ++starts; playing = true; startedAt = now; endsAt = now + (missing ? 40 : length);
    }
    void Over(bool skipped, uint64_t now) { playing = false; overAt = now; skips += skipped; ++ends; policy.LocalEnd(kMovie, skipped, now); }
    void Native(uint64_t now) {
        if (fadeAt && now >= fadeAt) { fadeAt = 0; if (!chainBroken) Movie(now); }
        if (playing && press) { press = false; ++presses; if (policy.LocalSkip(now)) Over(true, now); }
        if (playing && now >= endsAt) Over(false, now);
    }
    ms::Output Tick(uint64_t now, bool live) {
        ms::Input in; in.nowMs = now; in.host = host; in.live = live; in.playerActive = playing;
        const auto out = policy.Update(in, [this](ms::Pair) { return headFired ? 1 : 0; });
        frozen = out.freeze; everFrozen |= frozen;
        switch (out.act) {
        case ms::Act::Head: if (headFired) policy.HeadRefused(out.movie, now); else Script(now, true); break;
        case ms::Act::Movie: Movie(now); break;
        case ms::Act::Skip: if (playing) Over(true, now); break;
        case ms::Act::Cut: if (playing) Over(false, now); break;
        case ms::Act::LateSkipped: ++skips; break;
        default: break;
        }
        return out;
    }
};
struct World {
    Machine m[2]; uint64_t now = 1000; bool live = true;
    struct Packet { uint64_t at; int to; uint8_t bytes[ms::Bytes]; };
    std::vector<Packet> wire;
    World() { m[0].host = true; m[0].stream = 11; m[1].stream = 22; Run(100); }
    void Run(uint64_t ms_, const std::function<void(uint64_t)>& each = {}) {
        for (const uint64_t end = now + ms_; now < end; now += kStep) {
            if (each) each(now);
            for (size_t i = 0; i < wire.size();) {
                if (wire[i].at > now) { ++i; continue; }
                ms::State s; assert(ms::Decode(wire[i].bytes, ms::Bytes, s));
                if (live) m[wire[i].to].policy.Receive(s, now);
                wire.erase(wire.begin() + i);
            }
            for (int i = 0; i < 2; ++i) {
                m[i].Native(now);
                if (!m[i].Tick(now, live).send) continue;
                Packet p{now + kLatency, 1 - i, {}};
                const auto st = m[i].policy.Current(m[i].stream, now);
                if (!ms::Valid(st)) std::fprintf(stderr, "invalid state of %d: %s %s run %u movie %08X\n", i, ms::Name(st.phase), ms::Name(st.outcome), st.run, st.movie.leaf);
                assert(ms::Encode(st, p.bytes, sizeof(p.bytes)) == ms::Bytes);
                wire.push_back(p);
            }
        }
    }
    void Same(int skips, uint64_t apartMs = 1500) const {
        for (const auto& x : m) {
            if (x.starts != 1 || x.ends != 1 || x.skips != skips || x.frozen)
                std::fprintf(stderr, "host %d: starts %d ends %d skips %d playing %d frozen %d %s fired %s\n", x.host, x.starts, x.ends, x.skips, x.playing, x.frozen, ms::Name(x.policy.GetPhase()), ms::Name(x.policy.Fired()));
            assert(x.starts == 1 && x.ends == 1 && x.skips == skips && !x.playing && !x.frozen);
            assert(x.policy.GetPhase() == ms::Phase::Done && x.policy.Fired() == (skips ? ms::Outcome::Skipped : ms::Outcome::End));
        }
        assert((m[0].overAt > m[1].overAt ? m[0].overAt - m[1].overAt : m[1].overAt - m[0].overAt) <= apartMs);
    }
};

void Wire() {
    ms::State s; s.stream = 0x1122334455667788ull; s.sequence = 5; s.run = 3; s.movie = kMovie; s.phase = ms::Phase::Playing;
    s.outcome = ms::Outcome::Skipped; s.wish = true; s.elapsedMs = 41000;
    uint8_t b[ms::Bytes]; ms::State d;
    assert(ms::Encode(s, b, sizeof(b)) == ms::Bytes && ms::IsState(b, sizeof(b)) && ms::Decode(b, sizeof(b), d));
    assert(d.stream == s.stream && d.sequence == 5 && d.run == 3 && d.movie == kMovie && d.phase == s.phase && d.outcome == s.outcome && d.wish && d.elapsedMs == 41000);
    assert(!ms::Decode(b, sizeof(b) - 1, d));
    for (const int at : {4, 5, 6, 7, 36}) { uint8_t bad[ms::Bytes]; std::memcpy(bad, b, sizeof(bad)); bad[at] = 9; assert(!ms::Decode(bad, sizeof(bad), d)); }
    ms::State z = s; z.movie = {}; assert(!ms::Encode(z, b, sizeof(b)));
    z = s; z.phase = ms::Phase::Done; z.outcome = ms::Outcome::None; assert(!ms::Valid(z));
}

void Cases() {
    { World w; w.m[0].Script(w.now); w.Run(10000); assert(w.m[0].playing && w.m[1].playing && w.m[0].frozen && w.m[1].frozen);
      w.Run(90000); w.Same(0); assert(w.m[1].policy.Stats().asks == 0); }                                   // the host's script
    { World w; w.m[1].Script(w.now); assert(!w.m[1].headFired); w.Run(90000); w.Same(0); assert(w.m[1].policy.Stats().asks == 1); }   // the client's
    { World w; w.m[0].Script(w.now); w.m[1].Script(w.now); w.Run(90000); w.Same(0); }                        // both at once
    for (int presser = 0; presser < 2; ++presser) {                                                          // either player's skip
        World w; w.m[0].Script(w.now); w.Run(12000); w.m[presser].press = true; w.Run(1000); w.Same(1, 200);
        assert(w.m[1].policy.Stats().skipsHeld == unsigned(presser)); }
    { World w; w.m[0].Script(w.now); w.Run(12000); w.m[0].press = w.m[1].press = true; w.Run(1000); w.Same(1, 200); }
    // The client's playback ends a moment before the host's skip reaches it: it fires the skipped output late.
    { World w; w.m[0].Script(w.now); w.m[1].length = 9000; w.Run(14000, [&](uint64_t t) { if (t == w.m[0].startedAt + 9080) w.m[0].press = true; });
      w.Run(3000); w.Same(1); assert(w.m[1].policy.Stats().lateSkipped == 1); }
    // A wish that reaches the host just after its movie ended: end only, on both.
    { World w; w.m[0].Script(w.now); w.m[1].length = 80000; w.Run(90000, [&](uint64_t t) { if (w.m[0].startedAt && t == w.m[0].startedAt + 75960) w.m[1].press = true; });
      w.Same(0); }
    // A movie file that does not open, on either side: the other's is cut, both scripts take end.
    for (int bad = 0; bad < 2; ++bad) { World w; w.m[bad].missing = true; w.m[0].Script(w.now); w.Run(8000); w.Same(0, 1500); }
    // The client's chain stops between its head and its movie: the movie itself is started.
    { World w; w.m[1].chainBroken = true; w.m[0].Script(w.now); w.Run(100000); w.Same(0, 12000); assert(w.m[1].policy.Stats().movieStarts >= 1); }
    // The client's head had fired before the relay was up: only its movie is started.
    { World w; w.m[1].headFired = true; w.m[0].Script(w.now); w.Run(90000); w.Same(0, 4000); }
    // The host has played it already: the asking client catches up with a movie cut at once.
    { World w; w.live = false; w.m[0].length = 100; w.m[0].Script(w.now); w.Run(4000); w.live = true; w.Run(40); w.m[1].Script(w.now); assert(!w.m[1].headFired); w.Run(6000);
      assert(w.m[1].starts == 1 && w.m[1].ends == 1 && w.m[1].skips == 0 && w.m[1].overAt - w.m[1].startedAt < 200 && w.m[0].starts == 1); }
    // A client that joined with a script from before it catches up by itself; one whose image has the fired head does not.
    for (int late = 0; late < 2; ++late) { World w; w.live = false; w.m[0].length = 100; w.m[0].Script(w.now); w.Run(4000); w.m[1].headFired = late != 0; w.live = true; w.Run(8000);
      assert(w.m[1].starts == 1 - late && w.m[1].ends == 1 - late && !w.m[1].frozen); }
    // The partner goes away: the movie plays on and skips alone; a held request runs.
    for (int left = 0; left < 2; ++left) { World w; w.m[0].Script(w.now); w.Run(12000); w.live = false; w.Run(1000); assert(w.m[left].playing && !w.m[left].frozen);
      w.m[left].press = true; w.Run(1000); assert(w.m[left].ends == 1 && w.m[left].skips == 1); }
    { World w; w.m[1].Script(w.now); w.live = false; w.Run(90000); assert(w.m[1].starts == 1 && w.m[1].ends == 1 && w.m[0].starts == 0); }
    // A wish the host had no time to answer survives the loss.
    { World w; w.m[0].Script(w.now); w.Run(12000); w.m[1].press = true; w.Run(20); w.live = false; w.Run(2000); assert(w.m[1].ends == 1 && w.m[1].skips == 1); }
    // The host's world starts a movie before the partner is there; the partner joins during it: one run, numbered.
    { World w; w.live = false; w.m[0].Script(w.now); w.Run(5000); assert(w.m[0].playing); w.live = true; w.Run(1000); assert(w.m[0].policy.Run()); w.Run(90000);
      assert(w.m[0].ends == 1 && w.m[1].ends == 1); }
}

void Catalog() {
    assert(mc::TableCount >= 2 && !std::strcmp(mc::Tables[0].level, "TECH_COMMS") && mc::Count == 1);
    const auto& r = mc::Rows[0];
    assert(r.leaf == kMovie.leaf && r.parent == kMovie.parent && r.head == 0x86EB95B2u && r.once && std::strstr(r.file, "cutscene_15"));
    for (unsigned t = 0; t < mc::TableCount; ++t) for (unsigned i = 0; i < mc::Tables[t].count; ++i) {
        const auto& m = mc::Tables[t].rows[i]; assert(m.leaf && m.parent && m.head && (m.once || m.head == m.leaf)); }
}
}  // namespace

int main() {
    Wire(); Cases(); Catalog();
    std::printf("movie_sync: ok\n");
    return 0;
}
