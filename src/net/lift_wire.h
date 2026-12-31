#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// LFT1: host-owned lift rides (game/lift_rides.h, [net] lift_relay), reliable and ordered.
//   Request  client -> host: the friend used a lift button (its own HUD start, suppressed locally).
//   Answer   host -> client: the host's verdict on one request (applied natively, or why not).
//   Ride     host -> client: the host's lift rode from one car to the other (its in-car panel moved
//            "the player" by ApplyRelativeTransform); riders = who the host saw in the departing car.
// Lifts and floors are lift_catalog.h indices, identical on both machines (the same generated file).
namespace aimp::lift_wire {
constexpr uint32_t Magic = 0x3154464C;   // "LFT1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 64;
enum class Kind : uint8_t { Request = 1, Answer = 2, Ride = 3 };
enum class Button : uint8_t { Panel = 0, CallFront = 1, CallBack = 2 };
enum class Verdict : uint8_t {
    None = 0, Applied = 1, Disabled = 2, LevelLoad = 3, NoCopy = 4, NotInCar = 5, OutOfReach = 6,
    Busy = 7, Unresolved = 8, Unusable = 9, Count = 10
};
constexpr uint8_t RiderHost = 1, RiderClient = 2;
constexpr float MaxRideM = 400.f;   // HAB_CORPORATEPENT's small lift: 104 m; full_player_remote_policy.h kRelocationMaxM

inline const char* VerdictName(Verdict v) {
    switch (v) {
    case Verdict::Applied: return "applied";
    case Verdict::Disabled: return "relay_off";
    case Verdict::LevelLoad: return "level_load_lift";
    case Verdict::NoCopy: return "copy_not_bound";
    case Verdict::NotInCar: return "copy_not_in_car";
    case Verdict::OutOfReach: return "copy_out_of_reach";
    case Verdict::Busy: return "lift_busy";
    case Verdict::Unresolved: return "icon_unresolved";
    case Verdict::Unusable: return "icon_not_usable";
    default: return "none";
    }
}

struct Message {
    Kind kind = Kind::Request;
    uint8_t lift = 0, from = 0, to = 0;   // Request: from = the car whose button was used
    Button button = Button::Panel;        // Request/Answer
    uint8_t riders = 0;                   // Ride: RiderHost | RiderClient
    Verdict verdict = Verdict::None;      // Answer
    uint64_t stream = 0;                  // sender's stream (random, nonzero)
    uint32_t sequence = 0;                // 1, 2, ... per stream
    uint32_t generation = 0;              // sender's CharacterSpawnGeneration (diagnostic)
    uint32_t id = 0;                      // Request id; Answer echoes it; Ride: the host's ride serial
    uint32_t ms = 0;                      // sender's GetTickCount (diagnostic)
    float delta[3]{};                     // Ride: the translation of the ride (lift_catalog delta, signed by direction)
    float copyRoot[3]{};                  // Ride: where the host saw its copy of the client at the departure
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }
inline void PutF(uint8_t* p, float f) { uint32_t u; std::memcpy(&u, &f, 4); Put(p, u, 4); }
inline float GetF(const uint8_t* p) { const uint32_t u = uint32_t(Get(p, 4)); float f; std::memcpy(&f, &u, 4); return f; }
inline bool Finite3(const float* v, float limit) {
    for (unsigned i = 0; i < 3; ++i) if (!std::isfinite(v[i]) || std::fabs(v[i]) > limit) return false;
    return true;
}

// liftCount: the catalog size the receiver knows.
inline bool Valid(const Message& m, unsigned liftCount) {
    if (!m.stream || !m.sequence || m.lift >= liftCount || m.from > 1) return false;
    switch (m.kind) {
    case Kind::Request: return m.id && uint8_t(m.button) <= 2;
    case Kind::Answer: return m.id && uint8_t(m.button) <= 2 && m.verdict != Verdict::None && m.verdict < Verdict::Count;
    case Kind::Ride: {
        if (m.to != 1 - m.from || m.riders > 3 || !m.id || !Finite3(m.delta, MaxRideM) || !Finite3(m.copyRoot, 100000.f)) return false;
        const float d = std::sqrt(m.delta[0] * m.delta[0] + m.delta[1] * m.delta[1] + m.delta[2] * m.delta[2]);
        return d >= 1.f && d <= MaxRideM;
    }
    }
    return false;
}
inline unsigned Encode(const Message& m, uint8_t* out, unsigned capacity, unsigned liftCount) {
    if (!out || capacity < Bytes || !Valid(m, liftCount)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = Version; out[5] = uint8_t(m.kind); out[6] = m.lift; out[7] = m.from; out[8] = m.to;
    out[9] = uint8_t(m.button); out[10] = m.riders; out[11] = uint8_t(m.verdict);
    Put(out + 12, m.stream, 8); Put(out + 20, m.sequence, 4); Put(out + 24, m.generation, 4); Put(out + 28, m.id, 4); Put(out + 32, m.ms, 4);
    for (unsigned i = 0; i < 3; ++i) { PutF(out + 36 + 4 * i, m.delta[i]); PutF(out + 48 + 4 * i, m.copyRoot[i]); }
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Message& out, unsigned liftCount) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != Version || Get(in + 60, 4)) return false;
    Message m; m.kind = Kind(in[5]); m.lift = in[6]; m.from = in[7]; m.to = in[8]; m.button = Button(in[9]); m.riders = in[10];
    m.verdict = Verdict(in[11]); m.stream = Get(in + 12, 8); m.sequence = uint32_t(Get(in + 20, 4));
    m.generation = uint32_t(Get(in + 24, 4)); m.id = uint32_t(Get(in + 28, 4)); m.ms = uint32_t(Get(in + 32, 4));
    for (unsigned i = 0; i < 3; ++i) { m.delta[i] = GetF(in + 36 + 4 * i); m.copyRoot[i] = GetF(in + 48 + 4 * i); }
    if (m.kind != Kind::Request && m.kind != Kind::Answer && m.kind != Kind::Ride) return false;
    if (!Valid(m, liftCount)) return false;
    out = m; return true;
}

// One peer stream at a time, strictly increasing sequence (as trigger_wire::Receiver).
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; bool started = false;
    enum class Verdict { Accept, Duplicate, NewStream };
    Verdict Admit(const Message& m, uint32_t& gap) {
        gap = 0;
        Verdict verdict = Verdict::Accept;
        if (!started || m.stream != stream) { verdict = started ? Verdict::NewStream : Verdict::Accept; stream = m.stream; high = 0; started = true; }
        if (high && int32_t(m.sequence - high) <= 0) return Verdict::Duplicate;
        if (m.sequence > high + 1 && high) gap = m.sequence - high - 1;
        high = m.sequence;
        return verdict;
    }
};
}  // namespace aimp::lift_wire
