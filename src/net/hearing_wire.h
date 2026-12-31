#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// HRN1: a stimulus that only the client's own engine produces for its player,
// relayed to the host (npc_hearing.cpp). The motion tracker's noise is made by
// two player-array[0]-only producers (AI frame 3D4F30 -> 282D90 for
// player[0]+3AD0, and the Play_Motion_Tracker_Blip callback 4467D0), so the
// host's engine never makes it for the client's copy. Everything else a player
// emits (footsteps, crouch silence, gunshots and their impacts) the host makes
// natively for the copy.
//
// The host republishes the event through the engine's own derived-event path
// (468B0 + 574D0) with the copy's script pair at the copy's own root and the
// host clock: no client position, no client time.
namespace aimp::hearing_wire {
constexpr uint32_t Magic = 0x314E5248;   // "HRN1"
constexpr unsigned Bytes = 40;
enum class Producer : uint8_t { TrackerBlip = 0, NoiseTracking = 1, Count = 2 };
constexpr uint32_t MaxAgeMs = 1000;       // capture -> send on the client
constexpr float MaxStrength = 4.0f;

struct Stimulus {
    uint64_t stream = 0;        // the sending process's relay stream (random, nonzero)
    uint32_t sequence = 0;      // 1, 2, ... per stream
    Producer producer = Producer::TrackerBlip;
    uint8_t type = 0;           // queue type (event +C); both producers publish 0 (movement)
    uint8_t flags[7]{};         // event +34..+3A
    float strength = 0;         // event +30
    uint16_t ageMs = 0;         // capture -> send
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

inline bool Valid(const Stimulus& s) {
    if (!s.stream || !s.sequence || uint8_t(s.producer) >= uint8_t(Producer::Count) || s.type != 0) return false;
    if (!std::isfinite(s.strength) || s.strength <= 0.f || s.strength > MaxStrength || s.ageMs > MaxAgeMs) return false;
    for (auto f : s.flags) if (f > 1) return false;
    return true;
}
inline unsigned Encode(const Stimulus& s, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(s)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = 1; out[5] = uint8_t(s.producer); out[6] = s.type;
    Put(out + 8, s.stream, 8); Put(out + 16, s.sequence, 4);
    uint32_t f = 0; std::memcpy(&f, &s.strength, 4); Put(out + 20, f, 4);
    std::memcpy(out + 24, s.flags, 7); Put(out + 32, s.ageMs, 2);
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Stimulus& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != 1 || in[7] || in[31] || Get(in + 34, 6)) return false;
    Stimulus s; s.producer = Producer(in[5]); s.type = in[6];
    s.stream = Get(in + 8, 8); s.sequence = uint32_t(Get(in + 16, 4));
    const uint32_t f = uint32_t(Get(in + 20, 4)); std::memcpy(&s.strength, &f, 4);
    std::memcpy(s.flags, in + 24, 7); s.ageMs = uint16_t(Get(in + 32, 2));
    if (!Valid(s)) return false;
    out = s; return true;
}

// Host receiver: one stream at a time (a new stream from the same peer
// replaces the old one, as a relaunched client would), strictly increasing
// sequence, and a token bucket (the tracker blips a few times a second).
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; uint32_t tokens = 0, lastMs = 0; bool started = false;
    static constexpr uint32_t Burst = 8, RefillMs = 100;   // 10/s sustained, 8 at once
    enum class Verdict { Accept, Duplicate, RateLimited };
    Verdict Admit(const Stimulus& s, uint32_t nowMs) {
        if (!started || s.stream != stream) { stream = s.stream; high = 0; tokens = Burst; lastMs = nowMs; started = true; }
        if (high && int32_t(s.sequence - high) <= 0) return Verdict::Duplicate;
        const uint32_t refill = (nowMs - lastMs) / RefillMs;
        if (refill) { tokens = tokens + refill > Burst ? Burst : tokens + refill; lastMs += refill * RefillMs; }
        high = s.sequence;   // a rate-limited event is never retried
        if (!tokens) return Verdict::RateLimited;
        --tokens; return Verdict::Accept;
    }
};
}  // namespace aimp::hearing_wire
