#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// ---------------------------------------------------------------------------
// Twin testbed only: a "Steam-like" link profile for the UDP twin link
// ([net] transport = udp, net/udp_link.h), so two copies of the game on one PC
// see what two PCs over Steam see. The twins otherwise share loopback (~0 ms,
// no loss, no rate limit) and one clock.
//
// Every knob is in [twin] of that instance's aimp.ini and is read only by the
// twin runtime (core/twin.cpp, AIMP_TWIN set): a shipped install never reads
// them. Each applies to what THIS instance sends, so a symmetric path needs the
// knob on both sides (tools/twin.py --set twin.link_latency_ms=60 sets both).
// 0 / absent = off; with every knob off the link is byte-for-byte unchanged.
//
//   link_latency_ms         one-way delay of every datagram this instance sends
//                           (round trip = host + client values)
//   link_jitter_ms          + 0..N ms, redrawn every kJitterSlotMs of send time;
//                           order is kept (one network path queues, it does not
//                           reorder)
//   link_reorder_pct        this share of datagrams leaves the queue order: it is
//                           held 1..jitter+20 ms longer, so later ones overtake it
//   link_loss_pct           every datagram (data, acks, pings) is lost with this
//                           probability, 0..100, decimals allowed (or
//                           link_loss_ppm / link_reorder_ppm, integers). Reliable
//                           messages are retransmitted by the link's RTO, so they
//                           arrive late and everything behind them waits (Steam's
//                           head-of-line blocking)
//   link_rate_kbps          send-rate cap, k = 1024: 2048 = 256 KiB/s, the
//                           SteamNetworkingSockets default send rate. Datagrams
//                           queue behind a pacer in send order
//   link_nodelay_drop_ms    an unreliable (NoDelay) datagram that would wait longer
//                           than this behind the pacer is dropped (default 200)
//   link_max_reliable_queue reliable bytes queued per peer before a send fails
//                           ("too many bytes queued"; Steam's send buffer: 524288)
//   link_reliable_window    reliable datagrams on the way at once (0: the link's own 256). Steam's old
//                           channel keeps about 8: the same image took 27 to 30 round trips in 36
//                           live transfers, whatever the distance
//   link_unreliable_max     unreliable payload limit (Steam: 1200; link: 1400)
//   link_swallow_over       unreliable datagrams larger than this many bytes vanish
//                           without a word (a way that drops large packets), unlike
//                           link_unreliable_max, which refuses the send
//   link_swallow_pct        ... this share of them (default 100)
//   link_seed               random seed for loss/jitter/reordering (0: per port)
//   link_clock_skew_ppm     the mod's GetTickCount on this instance runs this many
//                           ppm fast (negative: slow): two crystals
//   link_clock_offset_ms    ... and is this far from the machine's tick count:
//                           two uptimes (any value; the 32-bit tick wraps)
//   link_clock_wrap_s       ... or: offset chosen so the 32-bit tick wraps this
//                           many seconds after the game started
//
// The clock knobs are installed at DLL attach (core/twin.cpp redirects the
// mod's own GetTickCount import); GetTickCount64 (status.json tickMs, which the
// harness compares with its own clock) and the game's own clocks are untouched.
// ---------------------------------------------------------------------------
namespace aimp::link_profile {

constexpr uint32_t kSteamUnreliableMax = 1200;     // ISteamNetworking: unreliable "can't be bigger than 1200 bytes"
constexpr uint32_t kSteamSendBufferBytes = 524288; // SteamNetworkingSockets SendBufferSize default
constexpr uint32_t kDefaultNoDelayDropMs = 200;
constexpr uint32_t kJitterSlotMs = 20;
constexpr uint32_t kMinReliableQueue = 131072;     // two checkpoint chunks (65,712 B) always fit

struct Profile
{
    uint32_t latencyMs = 0;
    uint32_t jitterMs = 0;
    uint32_t reorderPpm = 0;          // parts per million of datagrams
    uint32_t lossPpm = 0;             // parts per million (1 % = 10000)
    uint32_t rateKbps = 0;            // 1024 bit/s units; 0 = unlimited
    uint32_t noDelayDropMs = kDefaultNoDelayDropMs;
    uint32_t maxReliableQueue = 0;    // bytes; 0 = the link's own default
    uint32_t unreliableMax = 0;       // bytes; 0 = the link's own limit
    uint32_t reliableWindow = 0;      // datagrams; 0 = the link's own window
    uint32_t swallowOver = 0;         // bytes; 0 = off
    uint32_t swallowPpm = 1000000;
    uint32_t seed = 0;
    int32_t  clockSkewPpm = 0;
    int64_t  clockOffsetMs = 0;
    uint32_t clockWrapS = 0;

    bool operator==(const Profile&) const = default;
    bool Shaping() const { return latencyMs || jitterMs || reorderPpm || lossPpm || rateKbps || swallowOver; }
    bool Clock() const { return clockSkewPpm || clockOffsetMs || clockWrapS; }
    bool Any() const { return Shaping() || Clock() || maxReliableQueue || unreliableMax || reliableWindow; }
    uint32_t RateBytesPerSecond() const { return uint32_t((std::min)(uint64_t(rateKbps) * 128u, uint64_t(0xFFFFFFFFu))); }
};

namespace detail {
inline bool Equal(const char* a, const char* b)
{
    for (; *a && *b; ++a, ++b)
    {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = char(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = char(y - 'A' + 'a');
        if (x != y) return false;
    }
    return *a == *b;
}
// Whole-string number; false for empty, trailing junk or out of range.
inline bool Integer(const char* text, int64_t lo, int64_t hi, int64_t& out)
{
    if (!text || !*text) return false;
    char* end = nullptr;
    const long long v = std::strtoll(text, &end, 10);
    if (end == text || *end) return false;
    out = (std::max)(lo, (std::min)(hi, int64_t(v)));
    return true;
}
// Percent (decimals allowed) as parts per million.
inline bool Percent(const char* text, uint32_t& ppm)
{
    if (!text || !*text) return false;
    char* end = nullptr;
    const double v = std::strtod(text, &end);
    if (end == text || *end || !(v == v)) return false;
    ppm = uint32_t((std::max)(0.0, (std::min)(100.0, v)) * 10000.0 + 0.5);
    return true;
}
} // namespace detail

// "link_latency_ms" -> "latency_ms"; other text unchanged.
inline const char* Unprefixed(const char* key)
{
    if (key && std::strlen(key) > 5 && (key[0] == 'l' || key[0] == 'L') && (key[1] == 'i' || key[1] == 'I') &&
        (key[2] == 'n' || key[2] == 'N') && (key[3] == 'k' || key[3] == 'K') && key[4] == '_')
        return key + 5;
    return key;
}

// The clock knobs act once, at DLL attach; a running link cannot change them.
inline bool ClockKey(const char* key)
{
    const char* k = Unprefixed(key);
    return k && (detail::Equal(k, "clock_skew_ppm") || detail::Equal(k, "clock_offset_ms") || detail::Equal(k, "clock_wrap_s"));
}

// One [twin] key. True when it is a link key (with or without the "link_"
// prefix, for the twin-link: mailbox command) and its value parsed; values are
// clamped to sane ranges. *known reports a link key whose value was invalid.
inline bool ParseKey(const char* key, const char* value, Profile& p, bool* known = nullptr)
{
    if (known) *known = false;
    if (!key) return false;
    const char* k = Unprefixed(key);
    int64_t n = 0;
    uint32_t ppm = 0;
    auto is = [&](const char* name) { return detail::Equal(k, name); };
    auto set = [&](bool ok) { if (known) *known = true; return ok; };
    if (is("latency_ms"))   { if (!detail::Integer(value, 0, 5000, n)) return set(false); p.latencyMs = uint32_t(n); return set(true); }
    if (is("jitter_ms"))    { if (!detail::Integer(value, 0, 5000, n)) return set(false); p.jitterMs = uint32_t(n); return set(true); }
    if (is("reorder_pct"))  { if (!detail::Percent(value, ppm)) return set(false); p.reorderPpm = ppm; return set(true); }
    if (is("loss_pct"))     { if (!detail::Percent(value, ppm)) return set(false); p.lossPpm = ppm; return set(true); }
    // Integer forms (the twin mailbox allows no '.'): parts per million.
    if (is("reorder_ppm"))  { if (!detail::Integer(value, 0, 1000000, n)) return set(false); p.reorderPpm = uint32_t(n); return set(true); }
    if (is("loss_ppm"))     { if (!detail::Integer(value, 0, 1000000, n)) return set(false); p.lossPpm = uint32_t(n); return set(true); }
    if (is("rate_kbps"))    { if (!detail::Integer(value, 0, 10000000, n)) return set(false); p.rateKbps = uint32_t(n); return set(true); }
    if (is("nodelay_drop_ms")) { if (!detail::Integer(value, 0, 60000, n)) return set(false); p.noDelayDropMs = uint32_t(n); return set(true); }
    if (is("max_reliable_queue"))
    {
        if (!detail::Integer(value, 0, 64ll << 20, n)) return set(false);
        p.maxReliableQueue = n ? (std::max)(uint32_t(n), kMinReliableQueue) : 0;
        return set(true);
    }
    if (is("unreliable_max"))
    {
        if (!detail::Integer(value, 0, 1400, n)) return set(false);
        p.unreliableMax = n ? (std::max)(uint32_t(n), 64u) : 0;
        return set(true);
    }
    if (is("reliable_window")) { if (!detail::Integer(value, 0, 256, n)) return set(false); p.reliableWindow = uint32_t(n); return set(true); }
    if (is("swallow_over")) { if (!detail::Integer(value, 0, 1400, n)) return set(false); p.swallowOver = uint32_t(n); return set(true); }
    if (is("swallow_pct"))  { if (!detail::Percent(value, ppm)) return set(false); p.swallowPpm = ppm; return set(true); }
    if (is("seed"))         { if (!detail::Integer(value, 0, 0xFFFFFFFFll, n)) return set(false); p.seed = uint32_t(n); return set(true); }
    if (is("clock_skew_ppm")) { if (!detail::Integer(value, -100000, 100000, n)) return set(false); p.clockSkewPpm = int32_t(n); return set(true); }
    if (is("clock_offset_ms")) { if (!detail::Integer(value, -(1ll << 40), 1ll << 40, n)) return set(false); p.clockOffsetMs = n; return set(true); }
    if (is("clock_wrap_s")) { if (!detail::Integer(value, 0, 4294967, n)) return set(false); p.clockWrapS = uint32_t(n); return set(true); }
    return false;
}

// The mod's GetTickCount on a skewed instance: the machine's 64-bit tick count
// `real`, running (1 + ppm / 1e6) as fast from `anchor` on, plus offsetMs,
// truncated to 32 bits exactly as GetTickCount wraps.
inline uint32_t SkewedTick(uint64_t real, uint64_t anchor, int32_t ppm, int64_t offsetMs)
{
    const int64_t elapsed = real >= anchor ? int64_t(real - anchor) : -int64_t(anchor - real);
    const int64_t drift = elapsed * ppm / 1000000;
    return uint32_t(uint64_t(int64_t(real) + drift + offsetMs));
}

// The offset (0 .. 2^32-1) that makes the 32-bit tick wrap to 0 exactly
// wrapInMs after the anchor, where the machine tick count was realAtAnchor.
inline int64_t WrapOffset(uint64_t realAtAnchor, uint64_t wrapInMs)
{
    const uint64_t low = (realAtAnchor + wrapInMs) & 0xFFFFFFFFull;
    return int64_t((0x100000000ull - low) & 0xFFFFFFFFull);
}

// The offset a profile asks for (the wrap knob wins).
inline int64_t ClockOffset(const Profile& p, uint64_t realAtAnchor)
{
    return p.clockWrapS ? WrapOffset(realAtAnchor, uint64_t(p.clockWrapS) * 1000) : p.clockOffsetMs;
}

// ---------------------------------------------------------------------------
// The datagram path of a shaped link: pacer (rate cap, NoDelay drops), outage,
// loss, delay (latency + jitter, FIFO) and rare reordering. Pure: microsecond
// timestamps in, a verdict and a release time out. The link (udp_link.cpp)
// holds the datagram until its release time and sends it then.
// ---------------------------------------------------------------------------
class Shaper
{
public:
    enum class Verdict : uint8_t { Send, Hold, DropLoss, DropOutage, DropNoDelay };
    struct Decision
    {
        Verdict  verdict = Verdict::Send;
        uint64_t departUs = 0;    // when the datagram has left the sender (after the pacer)
        uint64_t releaseUs = 0;   // when it reaches the network's far end
        bool     reordered = false;
    };
    struct Stats
    {
        uint64_t admitted = 0, sent = 0, held = 0, reordered = 0;
        uint64_t lossDropped = 0, outageDropped = 0, noDelayDropped = 0;
        uint64_t pacedBytes = 0;
        uint32_t maxBacklogMs = 0, maxDelayMs = 0;
    };

    // Keeps the pacer, queue order and random stream; a new profile applies to
    // the next datagram (a route change at runtime keeps the order).
    void Configure(const Profile& p, uint64_t fallbackSeed = 0)
    {
        profile_ = p;
        if (!seeded_)
        {
            uint64_t s = p.seed ? p.seed : fallbackSeed;
            s = (s ^ 0x9E3779B97F4A7C15ull) * 0xBF58476D1CE4E5B9ull;
            rng_ = s ? s : 0x2545F4914F6CDD1Dull;
            seeded_ = true;
        }
    }
    const Profile& profile() const { return profile_; }
    const Stats& stats() const { return stats_; }

    bool Active(uint64_t nowUs) const { return profile_.Shaping() || outageUntilUs_ > nowUs; }

    // Every datagram after now is lost until ms have passed (0 ends it).
    void Outage(uint64_t nowUs, uint32_t ms) { outageUntilUs_ = ms ? nowUs + uint64_t(ms) * 1000 : 0; }
    uint32_t OutageRemainingMs(uint64_t nowUs) const
    {
        return outageUntilUs_ > nowUs ? uint32_t((outageUntilUs_ - nowUs + 999) / 1000) : 0;
    }
    // How long a datagram admitted now would wait for the pacer.
    uint32_t BacklogMs(uint64_t nowUs) const
    {
        return pacerFreeUs_ > nowUs ? uint32_t((pacerFreeUs_ - nowUs + 999) / 1000) : 0;
    }

    // One outgoing datagram of `bytes`; noDelay: an unreliable datagram, which
    // is dropped rather than queued behind more than noDelayDropMs.
    Decision Admit(uint64_t nowUs, size_t bytes, bool noDelay)
    {
        Decision d;
        ++stats_.admitted;
        uint64_t depart = nowUs;
        if (const uint64_t rate = profile_.RateBytesPerSecond())
        {
            const uint64_t start = (std::max)(nowUs, pacerFreeUs_);
            const uint64_t waitUs = start - nowUs;
            if (noDelay && waitUs > uint64_t(profile_.noDelayDropMs) * 1000)
            {
                ++stats_.noDelayDropped;
                d.verdict = Verdict::DropNoDelay;
                d.departUs = nowUs;
                return d;
            }
            stats_.maxBacklogMs = (std::max)(stats_.maxBacklogMs, uint32_t(waitUs / 1000));
            depart = start + (uint64_t(bytes) * 1000000 + rate - 1) / rate;
            pacerFreeUs_ = depart;
            stats_.pacedBytes += bytes;
        }
        d.departUs = depart;
        if (outageUntilUs_ > nowUs)
        {
            ++stats_.outageDropped;
            d.verdict = Verdict::DropOutage;
            return d;
        }
        if ((profile_.lossPpm && Next() % 1000000u < profile_.lossPpm) ||
            (noDelay && profile_.swallowOver && bytes > profile_.swallowOver && Next() % 1000000u < profile_.swallowPpm))
        {
            ++stats_.lossDropped;
            d.verdict = Verdict::DropLoss;
            return d;
        }
        uint64_t release = depart + uint64_t(profile_.latencyMs) * 1000;
        if (profile_.jitterMs)
        {
            const uint64_t slot = nowUs / (uint64_t(kJitterSlotMs) * 1000);
            if (!jitterValid_ || slot != jitterSlot_)
            {
                jitterSlot_ = slot;
                jitterValid_ = true;
                jitterUs_ = Next() % (uint64_t(profile_.jitterMs) * 1000 + 1);
            }
            release += jitterUs_;
        }
        if (profile_.reorderPpm && Next() % 1000000u < profile_.reorderPpm)
        {
            // Outside the queue order: held longer, so what is sent next overtakes it.
            release = (std::max)(release, lastReleaseUs_) + 1000 + Next() % ((uint64_t(profile_.jitterMs) + 20) * 1000);
            d.reordered = true;
            ++stats_.reordered;
        }
        else
        {
            release = (std::max)(release, lastReleaseUs_);
            lastReleaseUs_ = release;
        }
        d.releaseUs = release;
        stats_.maxDelayMs = (std::max)(stats_.maxDelayMs, uint32_t((release - nowUs) / 1000));
        if (release <= nowUs) { ++stats_.sent; d.verdict = Verdict::Send; }
        else                  { ++stats_.held; d.verdict = Verdict::Hold; }
        return d;
    }

private:
    uint32_t Next()
    {
        rng_ ^= rng_ >> 12;
        rng_ ^= rng_ << 25;
        rng_ ^= rng_ >> 27;
        return uint32_t((rng_ * 2685821657736338717ull) >> 32);
    }

    Profile  profile_;
    uint64_t rng_ = 0;
    bool     seeded_ = false;
    uint64_t pacerFreeUs_ = 0, lastReleaseUs_ = 0, outageUntilUs_ = 0;
    uint64_t jitterSlot_ = 0, jitterUs_ = 0;
    bool     jitterValid_ = false;
    Stats    stats_;
};

} // namespace aimp::link_profile
