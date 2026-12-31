// The session's link probe estimator (src/net/link_probe.h): round trip, the
// least delayed echo of a sliding window, the peer clock's offset and its
// drift, against two simulated PCs whose clocks differ by an offset and a ppm
// rate, with frame waits on both ends (a probe is answered at the peer's
// Present and read at ours).
#include "net/link_probe.h"
#include "net/frame_window.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace aimp;
namespace {
struct Rng {
    uint32_t s = 4321;
    uint32_t Next(uint32_t n) { s = s * 1664525u + 1013904223u; return n ? (s >> 8) % n : 0; }
};
// Our clock: microseconds since our start. The peer's: offset + (1 + ppm) x ours.
struct Pcs {
    double ppm = 0; int64_t offsetUs = 5000000000ll; uint32_t oneWayUs = 20000, frameUs = 0, jitterUs = 0;
    Rng rng;
    uint64_t Peer(uint64_t ourUs) const { return uint64_t(int64_t(std::llround(double(ourUs) * (1 + ppm * 1e-6))) + offsetUs); }
    // One probe sent at our time t: returns the echo stamp and our read time.
    void Exchange(uint64_t t, uint64_t& echoUs, uint64_t& readUs) {
        const uint64_t arrive = t + oneWayUs + rng.Next(jitterUs + 1);
        const uint64_t answered = arrive + rng.Next(frameUs + 1);           // the peer's Present drains it
        echoUs = Peer(answered);
        const uint64_t back = answered + oneWayUs + rng.Next(jitterUs + 1);
        readUs = back + rng.Next(frameUs + 1);                              // our Present drains the echo
    }
};
}
int main() {
    link_probe::Estimator e;
    assert(!e.Valid() && !e.MinRttMs() && !e.OffsetUs());
    // Sequence numbers are never 0, count sends, and only a sent one is answerable.
    assert(e.Next() == 1 && e.Next() == 2 && e.sent == 2);
    assert(!e.Echo(3, 0, 0, 1000) && e.refused == 1);                       // never sent
    assert(!e.Echo(0, 0, 0, 1000) && e.refused == 2);
    // A symmetric 40 ms path: the round trip, and the peer's offset exactly.
    assert(e.Echo(1, 1000000, 9000000 + 20000, 1040000) && e.MinRttMs() == 40 && e.OffsetUs() == 9000000 - 1000000);
    assert(!e.Echo(1, 1000000, 9000000 + 20000, 1040000) && e.refused == 3); // a duplicate is no sample
    assert(!e.Echo(2, 2000000, 0, 1999999) && !e.Echo(2, 2000000, 0, 2000000 + 10000001ull) && e.refused == 5);
    assert(e.Echo(2, 2000000, 10000000 + 30000, 2060000) && e.MinRttMs() == 40 && e.lastRttUs == 60000 && e.maxRttUs == 60000);
    assert(e.SmoothedRttMs() >= 40 && e.SmoothedRttMs() <= 60);
    // The peer's GetTickCount (every aimp.log line's t=) against ours at the
    // echo's midpoint: the offset that maps its log onto ours. Unstamped: 0.
    {
        link_probe::Estimator t; const auto s = t.Next();
        assert(t.Echo(s, 1000000, 9000000, 1040000, 50020, 10040) && t.TickOffsetMs() == 40000 && t.TickOffsetValid());
        const auto u = t.Next(); assert(t.Echo(u, 2000000, 0, 2100000) && t.TickOffsetMs() == 40000); // the least delayed echo decides
        link_probe::Estimator v; const auto w = v.Next(); assert(v.Echo(w, 0, 0, 10) && !v.TickOffsetMs() && !v.TickOffsetValid());
        // One clock (the twins): a zero offset is still a measurement.
        link_probe::Estimator z; const auto q = z.Next(); assert(z.Echo(q, 0, 0, 20000, 5010, 5020) && !z.TickOffsetMs() && z.TickOffsetValid());
        // Wraps like every tick: a peer up 49 days, ours freshly booted.
        link_probe::Estimator x; const auto y = x.Next(); assert(x.Echo(y, 0, 0, 30000, 0xFFFFFF00u, 115) && x.TickOffsetMs() == int32_t(0xFFFFFF00u - 100u));
    }
    // A reordered older echo still counts as a sample.
    { link_probe::Estimator o; o.Next(); o.Next(); assert(o.Echo(2, 2000, 0, 3000) && o.Echo(1, 1000, 0, 3500) && o.count == 2); }
    // Min filter over the last 8: a spike never raises it, an old minimum ages out.
    {
        link_probe::Estimator m; uint64_t t = 0;
        for (unsigned i = 0; i < 8; ++i) { const auto s = m.Next(); t += 1000000; assert(m.Echo(s, t, 0, t + (i == 3 ? 35000 : 80000))); }
        assert(m.MinRttMs() == 35);
        for (unsigned i = 0; i < 3; ++i) { const auto s = m.Next(); t += 1000000; m.Echo(s, t, 0, t + 900000); }
        assert(m.MinRttMs() == 35 && (m.maxRttUs + 999) / 1000 == 900);
        { const auto s = m.Next(); t += 1000000; m.Echo(s, t, 0, t + 90000); }
        assert(m.MinRttMs() == 80);                                           // the 35 ms echo left the window
    }
    // Two PCs at +50 ppm (and -100 ppm), a 2 x 20 ms path with up to a 16 ms
    // frame wait on each end (60 fps): the least round trip of the window is the
    // path's 40 ms plus small waits, the offset is within a frame, and the drift
    // is measured within a few ppm after 30 minutes of 1 Hz probes.
    for (double ppm : {+50.0, -100.0}) {
        Pcs pcs; pcs.ppm = ppm; pcs.frameUs = 16000; pcs.jitterUs = 2000;
        link_probe::Estimator d; double estimate = 0;
        for (uint64_t t = 1000000; t <= 1800ull * 1000000; t += 1000000) {
            const auto s = d.Next(); uint64_t echo = 0, read = 0; pcs.Exchange(t, echo, read);
            assert(d.Echo(s, t, echo, read));
            if (t == 30ull * 1000000) assert(!d.DriftPpm(estimate));       // needs a minute of offsets
        }
        assert(d.DriftPpm(estimate));
        const int64_t trueOffset = int64_t(pcs.Peer(1800ull * 1000000)) - int64_t(1800ull * 1000000);
        std::printf("  peer clock %+.0f ppm: least rtt %u ms (smoothed %u, jitter %u), offset error %.1f ms, drift %+.1f ppm\n",
                    ppm, d.MinRttMs(), d.SmoothedRttMs(), d.JitterMs(), (d.OffsetUs() - trueOffset) / 1000.0, estimate);
        assert(d.MinRttMs() >= 40 && d.MinRttMs() <= 40 + 4 + 32 + 1);
        assert(std::llabs(d.OffsetUs() - trueOffset) <= 16000 + 2000 + 1000);
        assert(std::fabs(estimate - ppm) <= 15);
        assert(d.echoes == 1800 && d.sent == 1800 && !d.refused);
    }
    // What the windows see: the twins' loopback measures about one frame of
    // each instance, which NetRttMs subtracts; a 200 ms relay stays ~200.
    {
        Pcs twins; twins.oneWayUs = 100; twins.frameUs = 33000; link_probe::Estimator w;
        for (uint64_t t = 1000000; t <= 20ull * 1000000; t += 1000000) {
            const auto s = w.Next(); uint64_t echo = 0, read = 0; twins.Exchange(t, echo, read); w.Echo(s, t, echo, read);
        }
        frame_window::RecordLocalFrame(1000); frame_window::RecordLocalFrame(1033);
        frame_window::PublishPeer(33, 20); frame_window::PublishRtt(w.MinRttMs());
        std::printf("  twins (loopback, 30 fps): least rtt %u ms, network %u ms, reliable window %u ms\n",
                    w.MinRttMs(), frame_window::NetRttMs(), frame_window::ReliableWindowMs(250));
        assert(frame_window::NetRttMs() <= 10 && frame_window::ReliableWindowMs(250) == 250);
        Pcs relay; relay.oneWayUs = 100000; relay.frameUs = 16000; link_probe::Estimator r;
        for (uint64_t t = 1000000; t <= 20ull * 1000000; t += 1000000) {
            const auto s = r.Next(); uint64_t echo = 0, read = 0; relay.Exchange(t, echo, read); r.Echo(s, t, echo, read);
        }
        frame_window::PublishRtt(r.MinRttMs());
        std::printf("  200 ms relay: least rtt %u ms, network %u ms, reliable window %u ms\n",
                    r.MinRttMs(), frame_window::NetRttMs(), frame_window::ReliableWindowMs(250));
        assert(r.MinRttMs() >= 200 && r.MinRttMs() <= 233 && frame_window::NetRttMs() >= 134 && frame_window::ReliableWindowMs(250) >= 400);
        frame_window::PublishRtt(0); frame_window::PublishPeer(0, 0);
    }
    std::puts("link probe: round trip, refusals, min filter, offset, drift and the windows' network round trip PASS");
}
