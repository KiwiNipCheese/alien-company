#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "game/recording_catalog.h"

// A recording one player plays (a terminal page, a hand-held recorder, a Nostromo log) is heard by the other too ([net] share_recordings;
// game/shared_recordings.cpp). Pure: no native call.
//   REC1  Begin  the event of the recording and where it plays; End  the same serial: it is over there, or was cut off.
// Both reliable, both ways alike: each machine tells what its own player plays. A partner without REC1, or with the option off, drops it.
namespace aimp::recordings {
constexpr uint32_t Magic = 0x31434552u;      // "REC1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 28;
constexpr float kNearM = 2.f;                // the partner's recording is never further from the listener than this, on the side its terminal is
constexpr uint32_t kTailMs = 400;            // it began here one way of the link later; End was as late, so this only covers the jitter
constexpr uint32_t kSureMs = 300;             // a second recording while one talks: the engine drops it at once (one sounds at a time); told only when it stays
constexpr uint32_t kLongestMs = 6 * 60 * 1000;

constexpr uint32_t Hash(const char* text, uint32_t h = 0x811C9DC5u) {      // the sound engine's name -> id (82C320)
    for (; *text; ++text) { const char c = *text >= 'A' && *text <= 'Z' ? char(*text - 'A' + 'a') : *text; h = (h * 0x01000193u) ^ uint8_t(c); }
    return h;
}
constexpr unsigned Count = sizeof(kNames) / sizeof(kNames[0]);
struct Ids { uint32_t level[Count]{}, archive[Count]{}; };
constexpr Ids MakeIds() { Ids t; for (unsigned i = 0; i < Count; ++i) { t.level[i] = Hash(kNames[i]); t.archive[i] = Hash("_menu", t.level[i]); } return t; }
inline constexpr Ids kIds = MakeIds();
inline int Find(uint32_t event) { for (unsigned i = 0; event && i < Count; ++i) if (kIds.level[i] == event) return int(i); return -1; }
inline bool Archive(uint32_t event) { for (unsigned i = 0; event && i < Count; ++i) if (kIds.archive[i] == event) return true; return false; }

enum class Kind : uint8_t { Begin = 1, End = 2 };
struct Message { Kind kind = Kind::Begin; uint8_t rank = 0; uint32_t serial = 0, event = 0; float at[3]{}; };
inline bool Valid(const Message& m) {
    if ((m.kind != Kind::Begin && m.kind != Kind::End) || !m.serial || m.rank > 6 || Find(m.event) < 0) return false;
    for (const float v : m.at) if (!std::isfinite(v) || std::fabs(v) > 1.0e5f) return false;
    return true;
}
inline unsigned Encode(const Message& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(m)) return 0;
    const uint32_t w[4] = {Magic, uint32_t(Version) | uint32_t(m.kind) << 8 | uint32_t(m.rank) << 16, m.serial, m.event};
    std::memcpy(out, w, 16); std::memcpy(out + 16, m.at, 12); return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Message& out) {
    uint32_t w[4]; if (!in || size != Bytes) return false;
    std::memcpy(w, in, 16); if (w[0] != Magic || (w[1] & 0xFF) != Version || w[1] >> 24) return false;
    Message m; m.kind = Kind(uint8_t(w[1] >> 8)); m.rank = uint8_t(w[1] >> 16); m.serial = w[2]; m.event = w[3]; std::memcpy(m.at, in + 16, 12);
    if (!Valid(m)) return false;
    out = m; return true;
}

// Where the partner's recording is put: at its terminal when the listener stands there, else kNearM from the listener on that side. So it is
// understood anywhere in the level, and still says where the partner is reading.
inline void Place(const float (&listener)[3], const float (&source)[3], float (&out)[3]) {
    const float x = source[0] - listener[0], y = source[1] - listener[1], z = source[2] - listener[2], d = std::sqrt(x * x + y * y + z * z);
    const bool known = source[0] != 0 || source[1] != 0 || source[2] != 0; const float k = !known ? 0.f : d > kNearM ? kNearM / d : 1.f;
    out[0] = listener[0] + x * k; out[1] = listener[1] + y * k; out[2] = listener[2] + z * k;
}

// The partner's recording here, without the sound: what to do with a message and with each tick.
struct Partner {
    bool on = false, ending = false; uint32_t serial = 0, event = 0, at = 0, endAt = 0;
    enum class Do : uint8_t { Nothing, Play, StopThenPlay, KeepOwn };
    // `own`: this player listens to a recording itself, from a level or from the archive. `held`: a film, or no place to put it.
    Do Take(const Message& m, bool own, bool held, uint32_t now) {
        if (m.kind == Kind::End) { if (on && serial == m.serial && !ending) { ending = true; endAt = now + kTailMs; } return Do::Nothing; }
        if (own || held) return Do::KeepOwn;
        const Do what = on ? Do::StopThenPlay : Do::Play;
        on = true; ending = false; serial = m.serial; event = m.event; at = now; return what;
    }
    // Why it stops now; null: it goes on.
    const char* Stop(bool own, bool held, uint32_t now) const {
        if (!on) return nullptr;
        if (own) return "own";
        if (held) return "film";
        if (ending && int32_t(now - endAt) >= 0) return "ended_there";
        return now - at > kLongestMs ? "too_long" : nullptr;
    }
    void Over() { *this = {}; }
};
}  // namespace aimp::recordings
