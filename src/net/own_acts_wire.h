#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// OAC1: what a player's own game did with something that left its hand, told to the other game so that the copy does the same and not something
// like it (game/own_acts.h). The friend's own screen decides what the friend does. One size for all kinds, reliable, both ways.
//   Throw  the item left the hand: which, from where (3x4, the engine's own start matrix) and how fast; the burn time left of a flare.
//   Blast  that item went off, at this place.
//   Rest   that item draws the NPCs from this place (a noisemaker, a flare: NPC_SuspiciousItem).
//   Shot   a gun was heard here: weapon slot, loudness.
namespace aimp::own_acts_wire {
constexpr uint32_t Magic = 0x3143414F;   // "OAC1"
constexpr unsigned Bytes = 100;
constexpr uint32_t MaxAgeMs = 3000;      // from the act to the send: a link that was gone
enum class Kind : uint8_t { Throw = 1, Blast = 2, Rest = 3, Shot = 4 };
enum class Way : uint8_t { Throw = 0, Place = 1, Drop = 2 };   // 3D4830, 3D4A00, 3C7EF0

struct Act {
    Kind kind = Kind::Throw;
    uint64_t stream = 0;        // the sending process (random, nonzero)
    uint32_t sequence = 0;      // 1, 2, ... per stream, all kinds
    uint32_t serial = 0;        // which throw of that process; 0 for a shot
    uint32_t item = 0;          // Throw: the item's key (definition +14). Blast: the ammunition. Shot: the weapon slot
    uint8_t way = 0;            // Throw: Way
    bool again = false;         // Shot: less than kBurstMs after the last one: fire that goes on
    uint16_t ageMs = 0;
    float place[12]{};          // Throw: the matrix. The others: x, y, z in the first three, the rest zero
    float velocity[3]{};        // Throw
    float amount = 0;           // Throw: burn time left (s). Shot: loudness
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }
inline void PutReal(uint8_t* p, float f) { uint32_t v = 0; std::memcpy(&v, &f, 4); Put(p, v, 4); }
inline float Real(const uint8_t* p) { const auto v = uint32_t(Get(p, 4)); float f = 0; std::memcpy(&f, &v, 4); return f; }
inline bool Within(const float* v, unsigned n, float most) { for (unsigned i = 0; i < n; ++i) if (!std::isfinite(v[i]) || std::fabs(v[i]) > most) return false; return true; }

inline bool Valid(const Act& a) {
    if (!a.stream || !a.sequence || a.ageMs > MaxAgeMs || !Within(a.place, 12, 100000.f) || !Within(a.velocity, 3, 500.f) || !std::isfinite(a.amount)) return false;
    if (a.kind == Kind::Throw) {
        for (unsigned r = 0; r < 3; ++r) if (!Within(a.place + 4 * r, 3, 8.f)) return false;      // the turning part, scale included
        return a.serial && a.item && a.way <= uint8_t(Way::Drop) && !a.again && a.amount >= 0 && a.amount <= 3600.f;
    }
    if (a.way || !Within(a.place + 3, 9, 0.f) || !Within(a.velocity, 3, 0.f)) return false;
    if (a.kind == Kind::Blast || a.kind == Kind::Rest) return a.serial && !a.again && a.amount == 0;
    return a.kind == Kind::Shot && !a.serial && a.item <= 10 && a.amount > 0 && a.amount <= 4.f;
}
inline unsigned Encode(const Act& a, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(a)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = 1; out[5] = uint8_t(a.kind); out[6] = a.way; out[7] = a.again;
    Put(out + 8, a.stream, 8); Put(out + 16, a.sequence, 4); Put(out + 20, a.serial, 4); Put(out + 24, a.item, 4); Put(out + 28, a.ageMs, 2);
    for (unsigned i = 0; i < 12; ++i) PutReal(out + 32 + 4 * i, a.place[i]);
    for (unsigned i = 0; i < 3; ++i) PutReal(out + 80 + 4 * i, a.velocity[i]);
    PutReal(out + 92, a.amount);
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Act& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != 1 || in[7] > 1 || Get(in + 30, 2) || Get(in + 96, 4)) return false;
    Act a; a.kind = Kind(in[5]); a.way = in[6]; a.again = in[7] != 0;
    a.stream = Get(in + 8, 8); a.sequence = uint32_t(Get(in + 16, 4)); a.serial = uint32_t(Get(in + 20, 4)); a.item = uint32_t(Get(in + 24, 4));
    a.ageMs = uint16_t(Get(in + 28, 2));
    for (unsigned i = 0; i < 12; ++i) a.place[i] = Real(in + 32 + 4 * i);
    for (unsigned i = 0; i < 3; ++i) a.velocity[i] = Real(in + 80 + 4 * i);
    a.amount = Real(in + 92);
    if (!Valid(a)) return false;
    out = a; return true;
}
// One process at a time; every act once.
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0;
    bool Admit(const Act& a) {
        if (a.stream != stream) { stream = a.stream; high = 0; }
        if (high && int32_t(a.sequence - high) <= 0) return false;
        high = a.sequence; return true;
    }
};
}  // namespace aimp::own_acts_wire
