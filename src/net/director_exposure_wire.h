#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// DXP1: the client's own exposure to the host's Alien (game/director_exposure.cpp).
// Retail fills the Alien's RETREAT gauge (menace manager 2FBEB0) only while the
// Alien is within 8 m of its target and framed by the LOCAL camera with clear
// rays: 2CEC70 (frustum) and 2CF080/2CEFA0 (three async rays from the camera).
// The client runs those same leaves against its own camera on its replica of the
// Alien and sends the result; the host tops the gauge up through 2F4720 for the
// copy (alien_perception.cpp MenaceUpdate).
//
// Version-gated by the message itself: a host that does not know DXP1 drops it as
// "not ours" (session.cpp), and a host that has no live DXP1 stream keeps the
// aim-cone approximation. The Alien is named by its script pair (Character+54/+58),
// which both machines agree on; never by a pointer or a per-process id.
namespace aimp::director_exposure_wire {
constexpr uint32_t Magic = 0x31505844;   // "DXP1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 40;
constexpr uint32_t MaxAgeMs = 1000;      // probe -> send on the client
enum Flag : uint8_t { InRange = 1, OnScreen = 2, RaysClear = 4, Seen = 8, AllFlags = 15 };

struct Report {
    uint64_t stream = 0;        // the sending process's stream (random, nonzero)
    uint32_t sequence = 0;      // 1, 2, ... per stream
    uint32_t pair[2]{};         // the Alien's script pair
    uint8_t flags = 0;          // Flag bits, OR-ed over the probe frames since the last send
    float k = 1.f;              // native 2CEC00 k = d^2/64 to the client's player (smallest since the last send)
    uint16_t ageMs = 0;         // newest probe frame -> send
    uint16_t seenFrames = 0;    // probe frames since the last send that took retail's "seen" branch
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

inline bool Valid(const Report& r) {
    if (!r.stream || !r.sequence || !r.pair[0] || !r.pair[1] || (r.flags & ~AllFlags)) return false;
    if (!std::isfinite(r.k) || r.k < 0.f || r.k > 1.f || r.ageMs > MaxAgeMs) return false;
    // Retail order: seen needs the range test and clear rays; on screen needs range.
    if ((r.flags & Seen) && !((r.flags & InRange) && (r.flags & RaysClear))) return false;
    if ((r.flags & (OnScreen | RaysClear)) && !(r.flags & InRange)) return false;
    if (!(r.flags & Seen) && r.seenFrames) return false;
    return true;
}
inline unsigned Encode(const Report& r, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(r)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = Version; out[5] = r.flags;
    Put(out + 8, r.stream, 8); Put(out + 16, r.sequence, 4);
    Put(out + 20, r.pair[0], 4); Put(out + 24, r.pair[1], 4);
    uint32_t f = 0; std::memcpy(&f, &r.k, 4); Put(out + 28, f, 4);
    Put(out + 32, r.ageMs, 2); Put(out + 34, r.seenFrames, 2);
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Report& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != Version || in[6] || in[7] || Get(in + 36, 4)) return false;
    Report r; r.flags = in[5];
    r.stream = Get(in + 8, 8); r.sequence = uint32_t(Get(in + 16, 4));
    r.pair[0] = uint32_t(Get(in + 20, 4)); r.pair[1] = uint32_t(Get(in + 24, 4));
    const uint32_t f = uint32_t(Get(in + 28, 4)); std::memcpy(&r.k, &f, 4);
    r.ageMs = uint16_t(Get(in + 32, 2)); r.seenFrames = uint16_t(Get(in + 34, 2));
    if (!Valid(r)) return false;
    out = r; return true;
}

// Host receiver: one stream at a time (a relaunched client starts a new one),
// strictly increasing sequence (unreliable sends may arrive out of order: an
// older report is dropped, never applied), and a token bucket (10/s sustained).
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; uint32_t tokens = 0, lastMs = 0; bool started = false;
    static constexpr uint32_t Burst = 12, RefillMs = 50;   // 20/s sustained, 12 at once
    enum class Verdict { Accept, Stale, RateLimited };
    Verdict Admit(const Report& r, uint32_t nowMs) {
        if (!started || r.stream != stream) { stream = r.stream; high = 0; tokens = Burst; lastMs = nowMs; started = true; }
        if (high && int32_t(r.sequence - high) <= 0) return Verdict::Stale;
        const uint32_t refill = (nowMs - lastMs) / RefillMs;
        if (refill) { tokens = tokens + refill > Burst ? Burst : tokens + refill; lastMs += refill * RefillMs; }
        high = r.sequence;
        if (!tokens) return Verdict::RateLimited;
        --tokens; return Verdict::Accept;
    }
};

// Client sender cadence: a report on every change of the Seen/InRange state, every
// SendMs while in range (the host's freshness window is built on it), and a
// heartbeat every HeartbeatMs otherwise so the host knows the stream is live.
constexpr uint32_t SendMs = 100, HeartbeatMs = 1000;
inline bool Due(bool changed, bool inRange, uint32_t sinceLastSendMs) {
    return changed || sinceLastSendMs >= (inRange ? SendMs : HeartbeatMs);
}
// Host: a stream is live while reports keep arriving (heartbeats included);
// a report drives the gauge while fresh: its probe frame no older than the
// window (the peer lease plus one send interval).
constexpr uint32_t LiveMs = 3000, FreshFloorMs = 250;
inline bool Live(uint32_t nowMs, uint32_t receivedMs) { return nowMs - receivedMs <= LiveMs; }
inline bool Fresh(uint32_t nowMs, uint32_t receivedMs, uint16_t ageMs, uint32_t leaseMs) {
    return uint64_t(nowMs - receivedMs) + ageMs <= uint64_t(leaseMs) + SendMs;
}
}  // namespace aimp::director_exposure_wire
