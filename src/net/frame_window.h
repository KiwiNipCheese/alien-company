#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>

// Freshness windows that a slow frame rate must stretch.
//
// Continuous samples (player movement State, door and pickup requests, hiding
// heartbeats, hiding-kill events) are captured once per native frame and sent
// from that frame's Present (Session::Tick). So a sample is up to one frame old
// when sent, the receiver drains its socket once per its own frame, and the
// next sample arrives one sender frame later. The fixed windows these replace
// (100 ms State send, 250 ms lease) hold at 10+ fps on both ends. At 8 fps a
// capture is ~125 ms old by the next Present: every State failed the 100 ms
// codec bound and the peer's copy froze on its last baseline sample.
//
// Each window keeps its historical value as a floor (a steady 20+ fps on both
// ends yields exactly that) and grows only by measured frame time, the longest
// of the recent frames, so hitches widen it too. A gap longer than kMaxFrameMs
// is a stall, not a frame: it never widens a peer window (stalls keep their own
// session_timeouts.h bounds). Windows on RELIABLE traffic also grow by one
// retransmission of the measured link round trip (Reliable, RoundTrip,
// NetRttMs below), which is +0 on the twins' loopback.
namespace aimp::frame_window {

constexpr uint32_t kMaxFrameMs = 400;   // 2.5 fps; a longer interval is a stall
constexpr uint32_t kTransitMs = 100;    // network transit and jitter, frame-independent
constexpr uint32_t kSourceAgeMaxMs = kMaxFrameMs + kMaxFrameMs / 2;
constexpr uint32_t kLeaseMaxMs = 2 * kMaxFrameMs + kSourceAgeMaxMs + kTransitMs;

// The largest of the last Size frame-length observations. Zero (same tick) and
// anything above limit (a stall) are not frames and are ignored.
struct Recent {
    static constexpr unsigned Size = 16;
    uint16_t values[Size]{};
    uint8_t count = 0, head = 0;
    void Add(uint32_t ms, uint32_t limit = kMaxFrameMs) {
        if (!ms || ms > limit) return;
        values[head] = uint16_t(ms);
        head = uint8_t((head + 1) % Size);
        if (count < Size) ++count;
    }
    uint32_t Max() const {
        uint32_t m = 0;
        for (unsigned i = 0; i < count; ++i) m = (std::max)(m, uint32_t(values[i]));
        return m;
    }
};

// Oldest a sample captured once per frame may be when that frame's Present
// handles it: one frame plus half a frame of jitter, never below floorMs.
constexpr uint32_t SourceAge(uint32_t floorMs, uint32_t frameMs) {
    return (std::max)(floorMs, (std::min)(frameMs, kMaxFrameMs) * 3 / 2);
}

// How long a peer's sample may drive local state: until the next one is due.
// That is the peer's frame (its next capture), the send age of that capture,
// our own frame (the socket is drained once per Present) and transit. Never
// below floorMs (the historical window); at most kLeaseMaxMs. A capture sent
// peerAgeMs after it was taken proves a peer frame at least that long, so the
// first sample of a slow stream (no spacing measured yet) is covered too.
constexpr uint32_t Lease(uint32_t floorMs, uint32_t peerFrameMs, uint32_t peerAgeMs, uint32_t localFrameMs) {
    const uint32_t age = (std::min)(peerAgeMs, kSourceAgeMaxMs);
    const uint32_t frame = (std::min)((std::max)(peerFrameMs, age), kMaxFrameMs);
    return (std::max)(floorMs, frame + age + (std::min)(localFrameMs, kMaxFrameMs) + kTransitMs);
}

// Round trips over a real path (two PCs, a Steam relay at 100-250 ms). The
// windows above judge once-per-frame samples, which an unreliable stream drops
// rather than delays. A RELIABLE message (Steam's and the UDP link's ordered
// channel) that is lost, or queued behind a lost one, arrives one
// retransmission late: the sender learns of the loss about one round trip after
// the original send and the copy crosses the path again. kTransitMs covers up
// to 100 ms of that, which is all the twins' loopback (~0 ms) ever needs, so
// every window below equals its historical value there. rttMs is the network
// round trip without frame waits (NetRttMs); 0 = unknown or loopback.
constexpr uint32_t kRttMaxMs = 1000;          // a longer measured round trip counts as this
constexpr uint32_t kRetransmitSlackMs = 50;   // the receiver's ack delay and the sender's next send slot
// One retransmission: a round trip, half a round trip more for its variance,
// and the slack. 50 ms at 0 ms, 200 ms at 100 ms, 425 ms at 250 ms.
constexpr uint32_t RetransmitMs(uint32_t rttMs) {
    const uint32_t rtt = (std::min)(rttMs, kRttMaxMs);
    return rtt + rtt / 2 + kRetransmitSlackMs;
}
// A reliable request or ordered event judged by a once-per-frame window
// (windowMs, e.g. the requester's movement lease): plus one retransmission
// beyond what kTransitMs inside that window already covers.
constexpr uint32_t Reliable(uint32_t windowMs, uint32_t rttMs) {
    const uint32_t retransmit = RetransmitMs(rttMs);
    return windowMs + (retransmit > kTransitMs ? retransmit - kTransitMs : 0);
}

// A request the peer answers: our capture -> our Present, the peer's
// turnaround (one of its frames), our receipt -> the native phase that uses
// the answer (another of our frames) and transit. floorMs at 20+ fps. With a
// measured rttMs, transit is the round trip itself plus one retransmission of
// either the request or the answer (both are reliable).
constexpr uint32_t RoundTrip(uint32_t floorMs, uint32_t localFrameMs, uint32_t peerFrameMs, uint32_t rttMs = 0) {
    const uint32_t transit = (std::max)(kTransitMs, (std::min)(rttMs, kRttMaxMs) + RetransmitMs(rttMs));
    return (std::max)(floorMs, 2 * (std::min)(localFrameMs, kMaxFrameMs) + (std::min)(peerFrameMs, kMaxFrameMs) + transit);
}

// When a stream that goes out every periodMs is due next. Planned from `now`, each send loses what the clock had run past the last
// one: GetTickCount moves in steps of 15.6 ms and we look once a frame, so 25 ms became 31 to 33 (26 to 32 samples a second live
// instead of 40) and 50 became 62. Planned from the last due time the rate comes out right. Later than that by half a period more (a stall): from now.
// Two sends are never planned closer together than half a period: after a hitch of 40 to 60 ms both fell into one step of the clock, the second for nothing.
constexpr uint32_t NextDue(uint32_t due, uint32_t now, uint32_t periodMs) {
    const int32_t ahead = static_cast<int32_t>(due + periodMs - now);
    const int32_t half = static_cast<int32_t>(periodMs / 2), period = static_cast<int32_t>(periodMs);
    return ahead <= -half || ahead > period ? now + periodMs : ahead < half ? now + periodMs / 2 : due + periodMs;
}

// This process's frame clock. Session::Tick records every Present (one
// thread); any thread may read the published maximum. Our own frames longer
// than kMaxFrameMs count as kMaxFrameMs, so below 2.5 fps our send bounds stay
// at their widest instead of falling back to the 10 fps floor.
struct LocalClock {
    Recent frames;
    uint32_t last = 0;
    std::atomic<uint32_t> frameMs{0};
    std::atomic<uint32_t> counted{0}, longest{0};   // for the log: Session::LogLinkStats takes and clears them
    void Record(uint32_t now) {
        if (last) {
            frames.Add((std::min)(now - last, kMaxFrameMs));
            counted.fetch_add(1, std::memory_order_relaxed);
            if (now - last > longest.load(std::memory_order_relaxed)) longest.store(now - last, std::memory_order_relaxed);
        }
        last = now;
        frameMs.store(frames.Max(), std::memory_order_relaxed);
    }
};
inline LocalClock& Local() { static LocalClock clock; return clock; }
inline void RecordLocalFrame(uint32_t now) { Local().Record(now); }
// Longest recent local frame in ms; 0 until two Presents were seen.
inline uint32_t LocalFrameMs() { return Local().frameMs.load(std::memory_order_relaxed); }

// The peer's frame as the player channel measures its State stream (AIMP links
// exactly one peer): published on every admitted sample, cleared with the
// channel. Other once-per-frame streams from the same peer (host NPC states,
// answers to our requests) use it; any thread may read it.
struct PeerClock {
    std::atomic<uint32_t> frameMs{0}, sendAgeMs{0};
};
inline PeerClock& Peer() { static PeerClock clock; return clock; }
inline void PublishPeer(uint32_t frameMs, uint32_t sendAgeMs) {
    Peer().frameMs.store(frameMs, std::memory_order_relaxed);
    Peer().sendAgeMs.store(sendAgeMs, std::memory_order_relaxed);
}
inline uint32_t PeerFrameMs() {
    return (std::max)(Peer().frameMs.load(std::memory_order_relaxed), (std::min)(Peer().sendAgeMs.load(std::memory_order_relaxed), kMaxFrameMs));
}
// Lease for any once-per-frame sample from the peer; floorMs at 20+ fps on both ends.
inline uint32_t PeerLeaseMs(uint32_t floorMs) {
    return Lease(floorMs, Peer().frameMs.load(std::memory_order_relaxed), Peer().sendAgeMs.load(std::memory_order_relaxed), LocalFrameMs());
}

// The link's measured round trip: Session's 1 Hz probe (net/link_probe.h), the
// least of its recent echoes, published on every echo and cleared with the
// session. Any thread may read it. 0 until measured.
struct LinkClock {
    std::atomic<uint32_t> rttMs{0};
};
inline LinkClock& Link() { static LinkClock clock; return clock; }
inline void PublishRtt(uint32_t rttMs) { Link().rttMs.store(rttMs, std::memory_order_relaxed); }
inline uint32_t RttMs() { return Link().rttMs.load(std::memory_order_relaxed); }
// The network part of that round trip. A probe is answered at the peer's
// Present and read at ours, so the measurement includes up to one frame of each
// instance, which every window already budgets as frame terms: subtract both.
// The twins (loopback) measure about those frames and get 0.
inline uint32_t NetRttMs() {
    const uint32_t rtt = RttMs(), frames = LocalFrameMs() + PeerFrameMs();
    return rtt > frames ? (std::min)(rtt - frames, kRttMaxMs) : 0;
}
// Admission window for a reliable request or ordered event from the peer whose
// once-per-frame window (movement lease) is windowMs.
inline uint32_t ReliableWindowMs(uint32_t windowMs) { return Reliable(windowMs, NetRttMs()); }

} // namespace aimp::frame_window
