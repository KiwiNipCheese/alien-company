// Two PCs never share a clock; the twin testbed always does (one GetTickCount,
// loopback transit ~0 ms). This drives the real receivers' source-clock
// mappings with a peer whose clock runs at a slightly different rate (crystal
// drift, tens of ppm between consumer PCs) and with a path whose base latency
// rises mid-session (a direct P2P route falling back to a Steam relay, or an
// SDR re-route).
//
// Code under test:
//   player_wire::Receiver::Accept -- host side: the client's movement State and,
//     through the same clock, client door/pickup/hiding admission windows.
//   npc_timeline::Clock + Buffer  -- client side: the presentation timeline of
//     every host NPC (100 ms playback delay, npc_replica_native.cpp).
// Both anchor on the least delayed arrival and, re-anchor
// later when a whole 2 s window of arrivals was later than the anchor (the
// player clock in bounded steps, the NPC clock slewed). Before that, the rows
// below degraded after 9-71 min of drift and for good after a route change; they are now hard failures.
#include "net/player_wire.h"
#include "net/npc_timeline.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace aimp;
namespace pw = player_wire;

namespace {

int g_failures = 0;
#define EXPECT(expr, what)                                                                   \
    do {                                                                                     \
        if (expr) std::printf("ok    %s\n", what);                                           \
        else { std::printf("FAIL  %s  (line %d: %s)\n", what, __LINE__, #expr); ++g_failures; } \
    } while (0)

struct Rng {
    uint32_t s = 12345;
    uint32_t Next(uint32_t n) { s = s * 1664525u + 1013904223u; return n ? (s >> 8) % n : 0; }
};

struct Path {
    double ppm = 0;            // peer (source) clock rate minus local, parts per million
    double baseMs = 30;        // one-way base transit before the change
    double changeAtS = -1;     // true time of a route change; <0: none
    double changeMs = 0;       // added base transit after the change
    uint32_t jitterMs = 20;    // uniform 0..jitter added per packet
    double Base(double tMs) const { return baseMs + (changeAtS >= 0 && tMs >= changeAtS * 1000 ? changeMs : 0); }
};

constexpr uint32_t kPeerBase = 0x7FF00000u, kLocalBase = 0x10000000u;   // unrelated uptimes
uint32_t PeerClock(const Path& p, double tMs) { return kPeerBase + uint32_t(std::llround(tMs * (1.0 + p.ppm * 1e-6))); }
uint32_t LocalClock(double tMs) { return kLocalBase + uint32_t(std::llround(tMs)); }
uint32_t Frame(double tMs) { return uint32_t(std::ceil(tMs / 16.0) * 16.0); }   // 60 fps receiver drains once per frame

struct Result { double firstDegradedS = -1, firstBrokenS = -1; unsigned degradedBuckets = 0, buckets = 0; };

// Host receiving the client's 20 Hz movement State. Degraded: >5% of a 10 s
// bucket refused; broken: >50% refused (the remote player freezes).
Result PlayerRun(const Path& path, double durationS)
{
    pw::Receiver r; r.Begin(8, {72, 7});
    pw::Packet ack; ack.kind = pw::Kind::Ack; ack.source = {31, 2}; ack.target = {72, 7};
    r.Acknowledge(8, ack);
    Rng rng; Result out;
    unsigned bucketSent = 0, bucketRefused = 0; double bucketStart = 0;
    for (uint32_t k = 1; k * 50.0 <= durationS * 1000; ++k) {
        const double t = k * 50.0, age = 8, arrive = Frame(t + age + path.Base(t) + rng.Next(path.jitterMs + 1));
        pw::Packet p; p.kind = k == 1 ? pw::Kind::Baseline : pw::Kind::State; p.source = {31, 2}; p.target = {72, 7};
        p.input.generation = 2; p.input.sequence = k; p.input.capturedMs = PeerClock(path, t); p.input.enabled = 1;
        p.input.aim.valid = 1; p.input.aim.direction[2] = 1; p.input.aim.distance = 100; p.rootValid = true;
        p.ageMs = uint16_t(age);
        const bool ok = r.Accept(8, p, LocalClock(arrive), 16);
        ++bucketSent; bucketRefused += ok ? 0 : 1;
        if (t - bucketStart >= 10000) {
            const double refused = double(bucketRefused) / bucketSent;
            ++out.buckets; out.degradedBuckets += refused > 0.05 ? 1 : 0;
            if (refused > 0.05 && out.firstDegradedS < 0) out.firstDegradedS = t / 1000;
            if (refused > 0.5 && out.firstBrokenS < 0) out.firstBrokenS = t / 1000;
            bucketStart = t; bucketSent = bucketRefused = 0;
        }
    }
    return out;
}

// Client presenting a host NPC walking at 2 m/s, host samples at 20 Hz,
// client frames at 60 Hz, 100 ms playback delay. Degraded: >20% of a 10 s
// bucket not interpolated (extrapolating/holding: visible stutter); broken:
// >50% invalid (the replica is no longer driven). Also checks that the
// presentation clock never runs backwards (the slew is monotonic).
Result NpcRun(const Path& path, double durationS, bool* monotonic = nullptr)
{
    npc_timeline::Clock clock;
    npc_timeline::Buffer buffer; Rng rng; Result out;
    const npc_position::Epoch epoch{1, 2, 3, 4};
    struct Arrival { double at; npc_position::State s; };
    Arrival pending[64]; unsigned head = 0, count = 0;   // samples in flight (jitter < spacing: FIFO)
    unsigned frames = 0, notInterpolated = 0, invalid = 0; double bucketStart = 0;
    uint32_t seq = 0, lastTarget = 0; double nextSample = 0; bool targeted = false;
    if (monotonic) *monotonic = true;
    for (double t = 0; t <= durationS * 1000; t += 16.0) {
        while (nextSample <= t) {
            npc_position::State s; s.epoch = epoch; s.incarnation = 5; s.path.count = 2; s.path.ids = {0x4AF05BFE, 6};
            s.sequence = ++seq; s.sampleTimeMs = PeerClock(path, nextSample); s.health = 100;
            s.root[0] = s.physics[0] = float(std::fmod(nextSample * 0.002, 50.0));
            pending[(head + count++) % 64] = {nextSample + path.Base(nextSample) + rng.Next(path.jitterMs + 1), s};
            nextSample += 50;
        }
        while (count && pending[head].at <= t) {
            const auto& a = pending[head];
            if (clock.Observe(epoch, a.s.sampleTimeMs, LocalClock(t))) buffer.Push(a.s);
            head = (head + 1) % 64; --count;
        }
        if (!clock.ready) continue;
        const auto target = clock.At(LocalClock(t), 100);
        if (targeted && int32_t(target - lastTarget) < 0 && monotonic) *monotonic = false;
        lastTarget = target; targeted = true;
        const auto sample = buffer.At(target);
        ++frames; notInterpolated += sample.valid && sample.interpolated ? 0 : 1; invalid += sample.valid ? 0 : 1;
        if (t - bucketStart >= 10000) {
            ++out.buckets; out.degradedBuckets += double(notInterpolated) / frames > 0.2 ? 1 : 0;
            if (double(notInterpolated) / frames > 0.2 && out.firstDegradedS < 0) out.firstDegradedS = t / 1000;
            if (double(invalid) / frames > 0.5 && out.firstBrokenS < 0) out.firstBrokenS = t / 1000;
            bucketStart = t; frames = notInterpolated = invalid = 0;
        }
    }
    return out;
}

void Print(const char* what, const Result& r)
{
    char a[32], b[32];
    if (r.firstDegradedS < 0) std::snprintf(a, sizeof(a), "never"); else std::snprintf(a, sizeof(a), "%.0f min", r.firstDegradedS / 60);
    if (r.firstBrokenS < 0) std::snprintf(b, sizeof(b), "never"); else std::snprintf(b, sizeof(b), "%.0f min", r.firstBrokenS / 60);
    std::printf("      %-50s degraded from %-8s broken from %-8s (%u of %u 10-s buckets degraded)\n",
                what, a, b, r.degradedBuckets, r.buckets);
}

} // namespace

int main()
{
    constexpr double kHours = 2.0, kDuration = kHours * 3600;
    std::printf("Movement State on the host (client clock slower than host = host faster), %g h:\n", kHours);
    for (double ppm : {-25.0, -50.0, -100.0, -200.0}) {
        Path p; p.ppm = ppm;
        char label[96]; std::snprintf(label, sizeof(label), "client clock %+g ppm", ppm);
        const auto r = PlayerRun(p, kDuration); Print(label, r);
        std::snprintf(label, sizeof(label), "client movement admitted for 2 h at %+g ppm", ppm);
        EXPECT(r.firstDegradedS < 0, label);
    }
    { Path p; p.ppm = +100; const auto r = PlayerRun(p, kDuration); Print("client clock +100 ppm", r);
      EXPECT(r.firstDegradedS < 0, "client movement admitted for 2 h at +100 ppm"); }
    for (double change : {80.0, 250.0}) {
        Path p; p.changeAtS = 300; p.changeMs = change;
        char label[96]; std::snprintf(label, sizeof(label), "+%g ms base latency at 5 min (relay)", change);
        const auto r = PlayerRun(p, 1200); Print(label, r);
        std::snprintf(label, sizeof(label), "client movement recovers within 20 s of a +%g ms route change", change);
        EXPECT(r.degradedBuckets <= 2 && r.firstBrokenS < 0, label);
    }

    std::printf("Host NPC timeline on the client (host clock slower than client), %g h:\n", kHours);
    for (double ppm : {-25.0, -50.0, -100.0, -200.0}) {
        Path p; p.ppm = ppm; bool monotonic = false;
        char label[96]; std::snprintf(label, sizeof(label), "host clock %+g ppm", ppm);
        const auto r = NpcRun(p, kDuration, &monotonic); Print(label, r);
        std::snprintf(label, sizeof(label), "host NPCs interpolated for 2 h at %+g ppm, playback never backwards", ppm);
        EXPECT(r.firstDegradedS < 0 && monotonic, label);
    }
    { Path p; p.ppm = +100; const auto r = NpcRun(p, kDuration); Print("host clock +100 ppm", r);
      EXPECT(r.firstDegradedS < 0, "host NPCs interpolated for 2 h at +100 ppm"); }
    for (double change : {80.0, 150.0, 400.0}) {
        Path p; p.changeAtS = 300; p.changeMs = change; bool monotonic = false;
        char label[96]; std::snprintf(label, sizeof(label), "+%g ms base latency at 5 min", change);
        const auto r = NpcRun(p, 1200, &monotonic); Print(label, r);
        std::snprintf(label, sizeof(label), "NPC interpolation recovers within 20 s of a +%g ms route change, never backwards", change);
        EXPECT(r.degradedBuckets <= 2 && monotonic, label);
    }
    for (uint32_t jitter : {40u, 80u}) {
        Path p; p.jitterMs = jitter;
        char label[96]; std::snprintf(label, sizeof(label), "no drift, jitter 0-%u ms", jitter);
        const auto r = NpcRun(p, 600); Print(label, r);
        std::snprintf(label, sizeof(label), "jitter 0-%u ms alone never degrades the NPC timeline", jitter);
        EXPECT(r.firstDegradedS < 0, label);
    }
    { Path p; p.ppm = -100; p.changeAtS = 1800; p.changeMs = 80;
      const auto r = NpcRun(p, 3600); Print("-100 ppm and +80 ms at 30 min", r);
      EXPECT(r.degradedBuckets <= 2, "drift and a route change together: at most one 20 s dip"); }

    std::printf("%s: %d failure(s)\n", g_failures ? "FAILED" : "PASSED", g_failures);
    return g_failures ? 1 : 0;
}
