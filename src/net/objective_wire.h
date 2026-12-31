#pragma once
#include "game/objective_state.h"
#include <cstdint>
#include <cstring>

// OBJ1: the host's objective and mission state ([net] objective_mirror, game/objective_mirror.cpp),
// host -> client, reliable. A whole-state snapshot, not a delta: sent on every change and every 2 s
// (and at once to a new peer), so a late joiner or rejoiner converges from any message and a lost or
// reordered one is harmless. The client applies the newest revision of the current stream through the
// retail objective setters (game/objective_state.h), so its HUD reacts natively.
//
//   0  "OBJ1" | 4 version 1 | 5 flags (bit0 mission valid) | 6 sub count | 7 reserved 0
//   8  stream u64 | 16 revision u32 | 20 level key u32 (FNV-1a of the active level id) | 24 host ms u32
//   28 mission f32 bits | 32 primary: idLen u8, id, infoLen u8, info, completed u8, shown u8
//   then per present sub (strictly increasing index < 10): index u8, idLen u8, id, infoLen u8, info,
//   marker 3 x f32, level u32, kind u32, completed u8, shown u8, hasMarker u8
namespace aimp::objective_wire {
namespace os = objective_state;
constexpr uint32_t Magic = 0x314A424F;   // "OBJ1"
constexpr uint8_t Version = 1;
constexpr unsigned HeaderBytes = 32;
constexpr unsigned MaxBytes = HeaderBytes + (1 + 127 + 1 + 255 + 2) + os::kSubCount * (1 + 1 + 127 + 1 + 127 + 12 + 8 + 3);

struct Snapshot {
    uint64_t stream = 0;      // the host's stream (random, nonzero; a restarted host starts a new one)
    uint32_t revision = 0;    // 1, 2, ... per stream: bumped on every change of the host's state
    uint32_t levelKey = 0;    // the host's active level; the client applies only within the same level
    uint32_t hostMs = 0;      // the host's GetTickCount when it read the state (diagnostic)
    os::State state;
};

inline uint32_t LevelKey(const char* level) {
    uint32_t h = 2166136261u;
    for (const char* c = level ? level : ""; *c; ++c) { h ^= uint8_t(*c); h *= 16777619u; }
    return h ? h : 1u;
}

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

namespace detail {
struct Writer {
    uint8_t* out; unsigned cap, at = 0; bool ok = true;
    void Bytes(const void* p, unsigned n) { if (!ok || at + n > cap) { ok = false; return; } std::memcpy(out + at, p, n); at += n; }
    void U8(uint8_t v) { Bytes(&v, 1); }
    void U32(uint32_t v) { uint8_t b[4]; Put(b, v, 4); Bytes(b, 4); }
    void Text(const char* s, unsigned bufferBytes) {
        const unsigned n = os::Len(s, bufferBytes - 1);   // at most one byte less than the native buffer
        U8(uint8_t(n)); Bytes(s, n);
    }
};
struct Reader {
    const uint8_t* in; unsigned size, at = 0; bool ok = true;
    bool Take(void* p, unsigned n) { if (!ok || at + n > size) { ok = false; return false; } std::memcpy(p, in + at, n); at += n; return true; }
    uint8_t U8() { uint8_t v = 0; Take(&v, 1); return v; }
    uint32_t U32() { uint8_t b[4]{}; Take(b, 4); return uint32_t(Get(b, 4)); }
    void Text(char* out, unsigned bufferBytes) {
        const unsigned n = U8();
        if (n >= bufferBytes) { ok = false; return; }
        char tmp[256]{};
        if (!Take(tmp, n)) return;
        for (unsigned i = 0; i < n; ++i) if (!tmp[i]) { ok = false; return; }   // no embedded NUL
        os::SetText(out, bufferBytes, tmp, n);
    }
};
}  // namespace detail

inline bool Valid(const Snapshot& s) { return s.stream && s.revision && s.levelKey; }

inline unsigned Encode(const Snapshot& s, uint8_t* out, unsigned capacity) {
    if (!out || capacity < HeaderBytes || !Valid(s)) return 0;
    const auto& st = s.state;
    const unsigned subs = os::SubsPresent(st);
    std::memset(out, 0, HeaderBytes);
    Put(out, Magic, 4); out[4] = Version; out[5] = st.missionValid ? 1 : 0; out[6] = uint8_t(subs); out[7] = 0;
    Put(out + 8, s.stream, 8); Put(out + 16, s.revision, 4); Put(out + 20, s.levelKey, 4); Put(out + 24, s.hostMs, 4);
    uint32_t bits = 0; std::memcpy(&bits, &st.mission, 4); Put(out + 28, st.missionValid ? bits : 0, 4);
    detail::Writer w{out, capacity, HeaderBytes};
    w.Text(st.primary.id, os::kIdBytes); w.Text(st.primary.info, os::kPrimaryInfoBytes);
    w.U8(st.primary.completed); w.U8(st.primary.shown);
    for (unsigned i = 0; i < os::kSubCount; ++i) {
        const auto& sub = st.subs[i];
        if (os::Empty(sub)) continue;
        w.U8(uint8_t(i)); w.Text(sub.id, os::kIdBytes); w.Text(sub.info, os::kSubInfoBytes);
        w.Bytes(sub.marker, 12); w.U32(sub.level); w.U32(sub.kind);
        w.U8(sub.completed); w.U8(sub.shown); w.U8(sub.hasMarker);
    }
    return w.ok ? w.at : 0;
}

inline bool Decode(const uint8_t* in, unsigned size, Snapshot& out) {
    out = {};
    if (!in || size < HeaderBytes || size > MaxBytes || Get(in, 4) != Magic || in[4] != Version || (in[5] & ~1u) || in[7]) return false;
    const unsigned subs = in[6];
    if (subs > os::kSubCount) return false;
    Snapshot s;
    s.stream = Get(in + 8, 8); s.revision = uint32_t(Get(in + 16, 4)); s.levelKey = uint32_t(Get(in + 20, 4)); s.hostMs = uint32_t(Get(in + 24, 4));
    s.state.missionValid = (in[5] & 1) != 0;
    const uint32_t bits = uint32_t(Get(in + 28, 4));
    if (!s.state.missionValid && bits) return false;
    std::memcpy(&s.state.mission, &bits, 4);
    if (s.state.missionValid && !(s.state.mission == s.state.mission)) return false;   // NaN
    detail::Reader r{in, size, HeaderBytes};
    r.Text(s.state.primary.id, os::kIdBytes); r.Text(s.state.primary.info, os::kPrimaryInfoBytes);
    s.state.primary.completed = r.U8(); s.state.primary.shown = r.U8();
    int last = -1;
    for (unsigned k = 0; k < subs && r.ok; ++k) {
        const unsigned i = r.U8();
        if (!r.ok || i >= os::kSubCount || int(i) <= last) return false;
        last = int(i);
        auto& sub = s.state.subs[i];
        r.Text(sub.id, os::kIdBytes); r.Text(sub.info, os::kSubInfoBytes);
        r.Take(sub.marker, 12); sub.level = r.U32(); sub.kind = r.U32();
        sub.completed = r.U8(); sub.shown = r.U8(); sub.hasMarker = r.U8();
        if (r.ok && os::Empty(sub)) return false;   // a listed sub has an id
    }
    if (!r.ok || r.at != size || !Valid(s)) return false;
    out = s; return true;
}

// Client: one host stream at a time; within it, only a newer revision replaces the held snapshot.
// The same revision again is the host's heartbeat (Same), an older one a reordered leftover (Stale).
struct Receiver {
    uint64_t stream = 0; uint32_t revision = 0; bool started = false;
    enum class Verdict { Accept, Same, Stale, NewStream };
    Verdict Admit(const Snapshot& s) {
        if (!started || s.stream != stream) {
            const auto v = started ? Verdict::NewStream : Verdict::Accept;
            stream = s.stream; revision = s.revision; started = true; return v;
        }
        if (s.revision == revision) return Verdict::Same;
        if (int32_t(s.revision - revision) < 0) return Verdict::Stale;
        revision = s.revision; return Verdict::Accept;
    }
};
}  // namespace aimp::objective_wire
