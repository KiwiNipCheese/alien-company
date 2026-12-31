// The twin testbed's Steam-like link profile (net/link_profile.h), pure:
// [twin] link_* parsing, the skewed/offset mod clock, and every effect of the
// datagram shaper -- latency, jitter (in order), reordering, loss, the rate
// cap's pacer and NoDelay drops, outages and runtime changes -- on exact
// microsecond timelines. tools/test_udp_link.cpp runs the same profile through
// two real links; nothing here runs the game.
#include "net/link_profile.h"

#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

using namespace aimp::link_profile;

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            std::printf("CHECK failed at line %d: %s\n", __LINE__, #expr);          \
            std::fflush(stdout);                                                    \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

namespace {

using V = Shaper::Verdict;

void TestParse()
{
    Profile p;
    CHECK(!p.Any() && !p.Shaping() && !p.Clock() && p.noDelayDropMs == kDefaultNoDelayDropMs);
    bool known = true;
    CHECK(ParseKey("link_latency_ms", "60", p, &known) && known && p.latencyMs == 60);
    CHECK(ParseKey("LINK_Jitter_MS", "15", p) && p.jitterMs == 15);      // ini keys are case-insensitive
    CHECK(ParseKey("loss_pct", "1", p) && p.lossPpm == 10000);            // the mailbox form has no prefix
    CHECK(ParseKey("link_loss_pct", "0.5", p) && p.lossPpm == 5000);
    CHECK(ParseKey("link_loss_ppm", "1234", p) && p.lossPpm == 1234);
    CHECK(ParseKey("link_reorder_pct", "0.1", p) && p.reorderPpm == 1000);
    CHECK(ParseKey("link_reorder_ppm", "250", p) && p.reorderPpm == 250);
    CHECK(ParseKey("link_rate_kbps", "2048", p) && p.rateKbps == 2048 && p.RateBytesPerSecond() == 262144);
    CHECK(ParseKey("link_nodelay_drop_ms", "150", p) && p.noDelayDropMs == 150);
    CHECK(ParseKey("link_max_reliable_queue", "524288", p) && p.maxReliableQueue == kSteamSendBufferBytes);
    CHECK(ParseKey("link_unreliable_max", "1200", p) && p.unreliableMax == kSteamUnreliableMax);
    CHECK(ParseKey("link_seed", "7", p) && p.seed == 7);
    CHECK(ParseKey("link_clock_skew_ppm", "-100", p) && p.clockSkewPpm == -100);
    CHECK(ParseKey("link_clock_offset_ms", "10800000", p) && p.clockOffsetMs == 10800000);
    CHECK(ParseKey("link_clock_wrap_s", "90", p) && p.clockWrapS == 90);
    CHECK(p.Any() && p.Shaping() && p.Clock());
    // Clamps: never a negative delay, never a cap that wedges a checkpoint chunk.
    CHECK(ParseKey("link_latency_ms", "-5", p) && p.latencyMs == 0);
    CHECK(ParseKey("link_loss_pct", "250", p) && p.lossPpm == 1000000);
    CHECK(ParseKey("link_max_reliable_queue", "1000", p) && p.maxReliableQueue == kMinReliableQueue);
    CHECK(ParseKey("link_max_reliable_queue", "0", p) && p.maxReliableQueue == 0);
    CHECK(ParseKey("link_unreliable_max", "5000", p) && p.unreliableMax == 1400);
    CHECK(ParseKey("link_clock_skew_ppm", "999999999", p) && p.clockSkewPpm == 100000);
    // A link key with a bad value is known but not applied; other keys are not link keys.
    const Profile before = p;
    for (const char* bad : {"", "abc", "12x", "1.5.1"})
    {
        CHECK(!ParseKey("link_latency_ms", bad, p, &known) && known);
        CHECK(!ParseKey("link_loss_pct", bad, p, &known) && known);
    }
    CHECK(!ParseKey("link_loss_ppm", "0.5", p, &known) && known);      // integers only
    CHECK(p == before);
    CHECK(!ParseKey("link_bogus", "1", p, &known) && !known);
    CHECK(!ParseKey("frame_cap", "8", p, &known) && !known);
    CHECK(!ParseKey(nullptr, "1", p, &known) && !known && p == before);
    // The clock knobs act at attach only; the mailbox refuses them.
    CHECK(ClockKey("link_clock_skew_ppm") && ClockKey("clock_offset_ms") && ClockKey("LINK_CLOCK_WRAP_S"));
    CHECK(!ClockKey("link_latency_ms") && !ClockKey("clock") && !ClockKey(nullptr));
    CHECK(std::string_view(Unprefixed("link_rate_kbps")) == "rate_kbps" && std::string_view(Unprefixed("link_")) == "link_");
}

void TestClock()
{
    const uint64_t anchor = 5ull * 86400000ull + 12345;   // five days of uptime
    // No skew, no offset: exactly GetTickCount (the low 32 bits).
    for (uint64_t t : {anchor, anchor + 1, anchor + 3600000})
        CHECK(SkewedTick(t, anchor, 0, 0) == uint32_t(t));
    // +100 ppm: 100 ms fast after 1000 s, 360 ms after an hour; -50 ppm: 180 ms slow after an hour.
    CHECK(SkewedTick(anchor, anchor, 100, 0) == uint32_t(anchor));
    CHECK(SkewedTick(anchor + 1000000, anchor, 100, 0) == uint32_t(anchor + 1000000 + 100));
    CHECK(SkewedTick(anchor + 3600000, anchor, 100, 0) == uint32_t(anchor + 3600000 + 360));
    CHECK(SkewedTick(anchor + 3600000, anchor, -50, 0) == uint32_t(anchor + 3600000 - 180));
    // Another PC's uptime: a constant offset, either sign.
    CHECK(SkewedTick(anchor + 10, anchor, 0, 10800000) == uint32_t(anchor + 10 + 10800000));
    CHECK(SkewedTick(anchor + 10, anchor, 0, -int64_t(anchor)) == 10u);
    // Monotonic under skew (never steps back), with the expected rate.
    uint32_t last = SkewedTick(anchor, anchor, 250, 777);
    for (uint64_t t = anchor + 1; t < anchor + 200000; t += 37)
    {
        const uint32_t now = SkewedTick(t, anchor, 250, 777);
        CHECK(int32_t(now - last) >= 0);
        last = now;
    }
    // The wrap knob: the 32-bit tick passes 0 exactly wrap_s after attach.
    const int64_t wrap = WrapOffset(anchor, 90000);
    CHECK(wrap >= 0 && wrap < (1ll << 32));
    CHECK(SkewedTick(anchor + 89999, anchor, 0, wrap) == 0xFFFFFFFFu);
    CHECK(SkewedTick(anchor + 90000, anchor, 0, wrap) == 0u);
    CHECK(SkewedTick(anchor + 90001, anchor, 0, wrap) == 1u);
    CHECK(WrapOffset(0xFFFFFFFFull - 999, 1000) == 0);   // already wrapping then: no offset needed
    Profile p;
    p.clockOffsetMs = 42;
    CHECK(ClockOffset(p, anchor) == 42);
    p.clockWrapS = 90;
    CHECK(ClockOffset(p, anchor) == wrap);              // the wrap knob wins
}

Profile Shape(uint32_t latency, uint32_t jitter, uint32_t lossPpm, uint32_t rateKbps, uint32_t reorderPpm = 0)
{
    Profile p;
    p.latencyMs = latency;
    p.jitterMs = jitter;
    p.lossPpm = lossPpm;
    p.rateKbps = rateKbps;
    p.reorderPpm = reorderPpm;
    p.seed = 1;
    return p;
}

void TestLatency()
{
    Shaper s;
    s.Configure(Shape(60, 0, 0, 0));
    CHECK(s.Active(0));
    for (uint64_t t = 1000000; t < 1100000; t += 1000)
    {
        const auto d = s.Admit(t, 300, false);
        CHECK(d.verdict == V::Hold && d.departUs == t && d.releaseUs == t + 60000 && !d.reordered);
    }
    CHECK(s.stats().held == 100 && s.stats().sent == 0 && s.stats().maxDelayMs == 60);
    // Off: nothing to do, everything goes now.
    Shaper off;
    off.Configure(Profile{});
    CHECK(!off.Active(0));
    const auto d = off.Admit(5000, 100, true);
    CHECK(d.verdict == V::Send && d.releaseUs == 5000);
}

void TestJitterKeepsOrder()
{
    Shaper s;
    s.Configure(Shape(60, 15, 0, 0));
    uint64_t previous = 0;
    uint32_t minDelay = UINT32_MAX, maxDelay = 0, changes = 0, lastDelay = 0;
    for (uint64_t t = 0; t < 20000000; t += 1000)   // 20 s, one datagram per ms
    {
        const auto d = s.Admit(t, 200, true);
        CHECK(d.verdict == V::Hold && d.releaseUs >= previous);   // one path: never reordered
        const uint32_t delay = uint32_t((d.releaseUs - t) / 1000);
        CHECK(delay >= 60 && delay <= 75);
        minDelay = (std::min)(minDelay, delay);
        maxDelay = (std::max)(maxDelay, delay);
        changes += delay != lastDelay;
        lastDelay = delay;
        previous = d.releaseUs;
    }
    // It really jitters: the whole 0..15 ms range shows up, redrawn per 20 ms slot.
    CHECK(minDelay <= 61 && maxDelay >= 74 && changes > 300);
    CHECK(s.stats().reordered == 0);
}

void TestReorder()
{
    Shaper s;
    s.Configure(Shape(40, 10, 0, 0, 50000));   // 5 %
    std::vector<uint64_t> release;
    for (uint64_t t = 0; t < 10000000; t += 1000) release.push_back(s.Admit(t, 200, true).releaseUs);
    unsigned overtaken = 0;
    for (size_t i = 0; i + 1 < release.size(); ++i) overtaken += release[i + 1] < release[i];
    const uint64_t reordered = s.stats().reordered;
    CHECK(reordered >= 400 && reordered <= 600);              // 5 % of 10000
    CHECK(overtaken >= reordered / 2 && overtaken <= reordered);
}

void TestLoss()
{
    Shaper s;
    s.Configure(Shape(0, 0, 10000, 0));   // 1 %
    unsigned lost = 0;
    for (uint64_t i = 0; i < 100000; ++i)
    {
        const auto d = s.Admit(i * 100, 100, (i & 1) != 0);
        CHECK(d.verdict == V::Send || d.verdict == V::DropLoss);
        lost += d.verdict == V::DropLoss;
    }
    CHECK(lost >= 800 && lost <= 1200 && s.stats().lossDropped == lost);
    // Deterministic per seed, different across seeds.
    Shaper a, b, c;
    Profile p = Shape(0, 0, 100000, 0);
    a.Configure(p);
    b.Configure(p);
    p.seed = 2;
    c.Configure(p);
    unsigned same = 0, differ = 0;
    for (uint64_t i = 0; i < 2000; ++i)
    {
        const auto x = a.Admit(i, 10, true).verdict, y = b.Admit(i, 10, true).verdict, z = c.Admit(i, 10, true).verdict;
        same += x == y;
        differ += x != z;
    }
    CHECK(same == 2000 && differ > 100);
}

void TestRateCap()
{
    // 2048 kbit/s = 262144 B/s: a 1000-byte datagram takes 3815 us on the wire.
    Shaper s;
    s.Configure(Shape(0, 0, 0, 2048));
    uint64_t lastDepart = 0;
    for (uint64_t i = 0; i < 1000; ++i)
    {
        const uint64_t now = i * 1000;   // offered: 1 MB/s, four times the cap
        const auto d = s.Admit(now, 1000, false);
        CHECK(d.verdict == V::Hold);
        if (i) CHECK(d.departUs - lastDepart == 3815);   // ceil(1000 B / 262144 B/s)
        CHECK(d.releaseUs == d.departUs);   // no latency configured: arrives when serialized
        lastDepart = d.departUs;
    }
    // 1000 x 1000 B at 262144 B/s = 3.815 s: reliable traffic queues, never drops.
    CHECK(lastDepart >= 3814000 && lastDepart <= 3816500);
    CHECK(s.stats().pacedBytes == 1000000 && s.stats().noDelayDropped == 0);
    CHECK(s.BacklogMs(999000) >= 2800 && s.stats().maxBacklogMs >= 2800);
    CHECK(s.BacklogMs(lastDepart) == 0);
}

void TestNoDelayDrops()
{
    // The same overload with unreliable (NoDelay) datagrams: at most 200 ms of
    // queue, the rest dropped, and what goes through matches the cap.
    Shaper s;
    s.Configure(Shape(30, 0, 0, 2048));
    unsigned through = 0;
    uint64_t maxWait = 0;
    for (uint64_t i = 0; i < 2000; ++i)
    {
        const uint64_t now = i * 1000;
        const auto d = s.Admit(now, 1000, true);
        if (d.verdict == V::DropNoDelay) continue;
        CHECK(d.verdict == V::Hold);
        ++through;
        maxWait = (std::max)(maxWait, d.departUs - now);
        CHECK(d.releaseUs == d.departUs + 30000);
    }
    CHECK(maxWait <= 200000 + 3816);                                 // never queued past the drop bound
    CHECK(s.stats().noDelayDropped == 2000 - through);
    // 2 s at 262144 B/s plus up to 200 ms of queue: ~524..577 datagrams of 1000 B.
    CHECK(through >= 520 && through <= 580);
    // A reliable datagram still queues behind the full 200 ms (it is never dropped).
    const auto r = s.Admit(2000000, 1000, false);
    CHECK(r.verdict == V::Hold && r.departUs - 2000000 >= 190000);
    // Bound 0: a NoDelay datagram goes only onto an idle pacer.
    Profile p = Shape(0, 0, 0, 2048);
    p.noDelayDropMs = 0;
    Shaper z;
    z.Configure(p);
    CHECK(z.Admit(0, 1000, true).verdict == V::Hold && z.Admit(0, 1000, true).verdict == V::DropNoDelay);
}

void TestOutage()
{
    Shaper s;
    s.Configure(Shape(20, 0, 0, 0));
    s.Outage(1000000, 1500);
    CHECK(s.OutageRemainingMs(1000000) == 1500 && s.OutageRemainingMs(2499000) == 1);
    for (uint64_t t = 1000000; t < 2500000; t += 10000) CHECK(s.Admit(t, 100, false).verdict == V::DropOutage);
    CHECK(s.OutageRemainingMs(2500000) == 0);
    const auto after = s.Admit(2500000, 100, false);
    CHECK(after.verdict == V::Hold && after.releaseUs == 2520000);
    CHECK(s.stats().outageDropped == 150);
    // An outage alone activates an otherwise unshaped link, and ends.
    Shaper q;
    q.Configure(Profile{});
    q.Outage(0, 100);
    CHECK(q.Active(50000) && q.Admit(50000, 10, true).verdict == V::DropOutage);
    CHECK(!q.Active(100000) && q.Admit(100000, 10, true).verdict == V::Send);
}

void TestRuntimeChangeKeepsOrder()
{
    // A route change: +80 ms one way from now on, and back. Order is never broken.
    Shaper s;
    Profile p = Shape(40, 0, 0, 0);
    s.Configure(p);
    const auto a = s.Admit(0, 100, true);
    p.latencyMs = 120;
    s.Configure(p);
    const auto b = s.Admit(1000, 100, true);
    CHECK(a.releaseUs == 40000 && b.releaseUs == 121000);
    p.latencyMs = 10;
    s.Configure(p);
    const auto c = s.Admit(2000, 100, true);   // would arrive at 12 ms: waits behind b
    CHECK(c.releaseUs == 121000);
    const auto d = s.Admit(200000, 100, true);
    CHECK(d.releaseUs == 210000);
}

} // namespace

int main()
{
    struct { const char* name; void (*run)(); } tests[] = {
        {"parse", TestParse},
        {"clock", TestClock},
        {"latency", TestLatency},
        {"jitter_keeps_order", TestJitterKeepsOrder},
        {"reorder", TestReorder},
        {"loss", TestLoss},
        {"rate_cap", TestRateCap},
        {"nodelay_drops", TestNoDelayDrops},
        {"outage", TestOutage},
        {"runtime_change_keeps_order", TestRuntimeChangeKeepsOrder},
    };
    for (const auto& t : tests)
    {
        t.run();
        std::printf("  %-28s ok\n", t.name);
    }
    std::printf("link_profile: all tests passed\n");
    return 0;
}
