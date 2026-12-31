#pragma once
#include <algorithm>
#include <cstdint>

// The link's round trip and the two clocks' offset and drift, from a 1 Hz
// probe/echo (Session, MsgType::Probe/ProbeEcho in net/session.h).
//
// The prober stamps each probe with its own monotonic microsecond clock; the
// peer answers at once (in the Present that drains it) with that stamp and its
// own clock. One echo gives:
//   round trip  = now - origin                      (our clock only)
//   offset      = echo - origin - round trip / 2    (peer clock minus ours,
//                 exact for a symmetric path, +-half the asymmetry otherwise)
// The least delayed echo of the recent ones is the best of both (NTP's clock
// filter): a lost or frame-delayed echo only ever adds delay. Its round trip is
// what the windows widen by (frame_window::PublishRtt / NetRttMs), and the
// slope of its offset is the crystals' drift (10-100 ppm between PCs).
// The echo also carries the peer's GetTickCount, the clock every aimp.log line
// (t=) and every wire timestamp uses: the tick offset maps the peer's log onto
// ours, and minus a receiver's clock anchor (source - local) it is the one-way
// delay that receiver assumed away (GetTickCount resolution: ~16 ms).
// Unreliable on purpose: retransmissions would only inflate the samples.
namespace aimp::link_probe {

constexpr uint32_t kIntervalMs = 1000;       // one probe per second per peer
constexpr uint32_t kMaxRttUs = 10000000;     // older echoes are not samples (10 s)
constexpr uint64_t kDriftMinSpanUs = 60000000ull;   // a drift estimate needs a minute of offsets

struct Estimator {
    static constexpr unsigned Window = 8;    // min filter over the last 8 echoes (8 s at 1 Hz)
    uint32_t rttUs[Window]{};
    int64_t offsetUs[Window]{};
    int32_t tickOffset[Window]{};            // peer GetTickCount minus ours, ms
    bool tickStamped[Window]{};              // the echo carried the peer's GetTickCount
    uint64_t atUs[Window]{};
    unsigned count = 0, head = 0;
    uint32_t sent = 0, echoes = 0, refused = 0, sequence = 0, lastEcho = 0;
    uint32_t lastRttUs = 0, maxRttUs = 0;    // newest sample; largest since the last report
    double srttUs = 0, jitterUs = 0;         // smoothed round trip and mean deviation (RFC 6298 gains)
    // The first window's best offset is the drift reference.
    bool referenced = false;
    int64_t referenceOffsetUs = 0;
    uint64_t referenceAtUs = 0;

    void Reset() { *this = Estimator{}; }
    // The next probe's sequence number (never 0).
    uint32_t Next() { if (!++sequence) ++sequence; ++sent; return sequence; }

    // An echo of our probe `seq`, stamped origin (ours) and echo (the peer's),
    // read at now (ours); echoTick/readTick: the peer's GetTickCount when it
    // echoed and ours when we read it. False for anything not a fresh sample.
    bool Echo(uint32_t seq, uint64_t originUs, uint64_t echoUs, uint64_t nowUs, uint32_t echoTick = 0, uint32_t readTick = 0) {
        if (!seq || seq == lastEcho || int32_t(seq - sequence) > 0 || nowUs < originUs || nowUs - originUs > kMaxRttUs) {
            ++refused;
            return false;
        }
        lastEcho = seq;
        const uint32_t rtt = uint32_t(nowUs - originUs);
        const int64_t offset = int64_t(echoUs - originUs) - int64_t(rtt / 2);
        rttUs[head] = rtt; offsetUs[head] = offset; atUs[head] = nowUs;
        tickStamped[head] = echoTick != 0;
        tickOffset[head] = echoTick ? int32_t(echoTick - (readTick - (rtt / 1000) / 2)) : 0;
        head = (head + 1) % Window;
        if (count < Window) ++count;
        ++echoes; lastRttUs = rtt; maxRttUs = (std::max)(maxRttUs, rtt);
        if (echoes == 1) { srttUs = rtt; jitterUs = rtt / 2.0; }
        else {
            const double deviation = srttUs > rtt ? srttUs - rtt : rtt - srttUs;
            jitterUs = 0.75 * jitterUs + 0.25 * deviation;
            srttUs = 0.875 * srttUs + 0.125 * rtt;
        }
        if (!referenced && count == Window) {
            const unsigned best = Best();
            referenced = true; referenceOffsetUs = offsetUs[best]; referenceAtUs = atUs[best];
        }
        return true;
    }
    unsigned Best() const {
        unsigned best = 0;
        for (unsigned i = 1; i < count; ++i) if (rttUs[i] < rttUs[best]) best = i;
        return best;
    }
    bool Valid() const { return count != 0; }
    // The least round trip of the window, in ms (rounded up); 0 before any echo.
    uint32_t MinRttMs() const { return count ? (rttUs[Best()] + 999) / 1000 : 0; }
    uint32_t SmoothedRttMs() const { return uint32_t(srttUs / 1000.0 + 0.5); }
    uint32_t JitterMs() const { return uint32_t(jitterUs / 1000.0 + 0.5); }
    // Peer clock minus ours, from the least delayed echo of the window.
    int64_t OffsetUs() const { return count ? offsetUs[Best()] : 0; }
    // Peer GetTickCount minus ours (ms), from the same echo; 0 if unstamped.
    int32_t TickOffsetMs() const { return count ? tickOffset[Best()] : 0; }
    bool TickOffsetValid() const { return count && tickStamped[Best()]; }
    // How far that offset moved since the first full window, and over how long.
    bool Drift(int64_t& movedUs, uint64_t& spanUs) const {
        if (!referenced || !count) return false;
        const unsigned best = Best();
        movedUs = offsetUs[best] - referenceOffsetUs;
        spanUs = atUs[best] > referenceAtUs ? atUs[best] - referenceAtUs : 0;
        return true;
    }
    // Peer clock rate minus ours in ppm, once a minute of offsets is in.
    bool DriftPpm(double& ppm) const {
        int64_t moved = 0; uint64_t span = 0;
        if (!Drift(moved, span) || span < kDriftMinSpanUs) return false;
        ppm = double(moved) * 1e6 / double(span);
        return true;
    }
};

} // namespace aimp::link_probe
