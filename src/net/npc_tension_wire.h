#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// NTS1: who the host's NPCs are hunting, for the client's music (npc_tension.cpp).
//
// Retail 2BCEA0 (the music manager's tension update, from 2BEB10) runs on both
// machines and computes the threat RTPC/state inputs from the LOCAL player only:
// - the nearest non-Alien NPC whose selected target (0A3D0 on body+34A8, called
//   at 2BCF82) is the local player (38BAF0(0)): its kind and its +1320+38
//   (the emitter's distance to the listener);
// - the director's awareness of the local player, 2E0460(world+5C, player): the
//   highest record awareness (2D5270(2,7)) among agents whose director entry
//   targets it (+30);
// - the nearest Alien (kind 1): with its +11A4 (the sound component's copy of
//   body+2DA, hidden) clear, state 1 and the Alien's awareness of WHATEVER it
//   selected: 0128E0(alien+34A8) -> the selected record (2BD3DD), 2D5270(record,2,7)
//   (2BD3FA). A held Alien replica on the client has no live selection.
// A held replica on the client runs neither its target selection nor its tree,
// so no input ever names the friend. The host sends, per NPC it simulates, the
// role of its own selection and director entry (host player / the client's
// copy / another NPC / none), the entry's state (+58) and peak (+5C), and for an
// Alien its awareness of its selected record and of its record of the copy; the
// client answers the music's reads and the awareness monitors' director-entry
// reads with them (the copy is the client's own player there, the host's player
// its copy of the host).
//
// Identity is the script pair (Character+54/+58), as in NVC1. Snapshot state,
// not events: the newest sequence of the current stream wins, and an answer is
// used only while the last snapshot is fresh (StaleMs).
namespace aimp::npc_tension_wire {
constexpr uint32_t Magic = 0x3153544E;    // "NTS1"
constexpr uint8_t Version = 2;            // 2: entry +12 director peak, +16/+20 Alien awareness
constexpr unsigned HeaderBytes = 32, EntryBytes = 24, MaxEntries = 18;
constexpr unsigned MaxBytes = HeaderBytes + EntryBytes * MaxEntries;
constexpr uint32_t SendMs = 200;          // host snapshot period
constexpr uint32_t StaleMs = 2000;        // the client stops answering from a snapshot this old
constexpr float MaxAwareness = 1000.0f;   // 2D5270: record value / attribute threshold
constexpr uint8_t NoValue = 0xFF;         // alertness / director state unknown
constexpr uint8_t MaxAlert = 3, MaxDirectorState = 6;   // 320090 levels; 30DE60 states 0..6

// Whom a host NPC's selection (or its director entry) names, seen from the host.
enum class Role : uint8_t { None = 0, HostPlayer = 1, ClientPlayer = 2, Npc = 3, Count = 4 };

struct Entry {
    uint32_t leaf = 0, parent = 0;      // Character+54/+58
    Role selected = Role::None;         // 0A3D0(body+34A8)
    uint8_t alert = NoValue;            // [body+34CC]+8
    uint8_t directorState = NoValue;    // director entry +58
    Role directorTarget = Role::None;   // director entry +30
    uint8_t directorPeak = NoValue;     // director entry +5C (30DE60 raises it to the highest state)
    float awareSelected = 0;            // Alien: 2D5270(2,7) of its selected record (0128E0), 0 without one
    float awareCopy = 0;                // Alien: 2D5270(2,7) of its record of the copy (2D57F0 list), 0 without one
};
struct State {
    uint64_t stream = 0;                // the host's relay stream (random, nonzero)
    uint32_t sequence = 0;              // 1, 2, ... per stream
    uint32_t sourceMs = 0;              // host GetTickCount() at capture
    float awarenessCopy = 0;            // host 2E0460(director, copy)
    uint8_t count = 0;
    Entry entries[MaxEntries];
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }
inline unsigned Size(unsigned count) { return HeaderBytes + EntryBytes * count; }
inline bool AwarenessValid(float v) { return std::isfinite(v) && v >= 0 && v <= MaxAwareness; }
inline void PutFloat(uint8_t* p, float v) { uint32_t bits = 0; std::memcpy(&bits, &v, 4); Put(p, bits, 4); }
inline float GetFloat(const uint8_t* p) { const uint32_t bits = uint32_t(Get(p, 4)); float v = 0; std::memcpy(&v, &bits, 4); return v; }

inline bool Valid(const Entry& e) {
    return e.leaf && e.parent && uint8_t(e.selected) < uint8_t(Role::Count) && uint8_t(e.directorTarget) < uint8_t(Role::Count) &&
           (e.alert <= MaxAlert || e.alert == NoValue) && (e.directorState <= MaxDirectorState || e.directorState == NoValue) &&
           (e.directorPeak <= MaxDirectorState || e.directorPeak == NoValue) && AwarenessValid(e.awareSelected) && AwarenessValid(e.awareCopy);
}
inline bool Valid(const State& s) {
    if (!s.stream || !s.sequence || s.count > MaxEntries || !AwarenessValid(s.awarenessCopy)) return false;
    for (unsigned i = 0; i < s.count; ++i) {
        if (!Valid(s.entries[i])) return false;
        for (unsigned j = 0; j < i; ++j)
            if (s.entries[j].leaf == s.entries[i].leaf && s.entries[j].parent == s.entries[i].parent) return false;
    }
    return true;
}
inline unsigned Encode(const State& s, uint8_t* out, unsigned capacity) {
    if (!out || !Valid(s) || capacity < Size(s.count)) return 0;
    const unsigned n = Size(s.count);
    std::memset(out, 0, n);
    Put(out, Magic, 4); out[4] = Version; out[5] = s.count;
    Put(out + 8, s.stream, 8); Put(out + 16, s.sequence, 4); Put(out + 20, s.sourceMs, 4);
    PutFloat(out + 24, s.awarenessCopy);
    for (unsigned i = 0; i < s.count; ++i) {
        const auto& e = s.entries[i]; uint8_t* p = out + HeaderBytes + EntryBytes * i;
        Put(p, e.leaf, 4); Put(p + 4, e.parent, 4);
        p[8] = uint8_t(e.selected); p[9] = e.alert; p[10] = e.directorState; p[11] = uint8_t(e.directorTarget);
        p[12] = e.directorPeak;     // +13..15 reserved (zero)
        PutFloat(p + 16, e.awareSelected); PutFloat(p + 20, e.awareCopy);
    }
    return n;
}
inline bool Decode(const uint8_t* in, unsigned size, State& out) {
    out = {};
    if (!in || size < HeaderBytes || Get(in, 4) != Magic || in[4] != Version || in[5] > MaxEntries || size != Size(in[5]) ||
        in[6] || in[7] || Get(in + 28, 4)) return false;
    State s; s.count = in[5];
    s.stream = Get(in + 8, 8); s.sequence = uint32_t(Get(in + 16, 4)); s.sourceMs = uint32_t(Get(in + 20, 4));
    s.awarenessCopy = GetFloat(in + 24);
    for (unsigned i = 0; i < s.count; ++i) {
        auto& e = s.entries[i]; const uint8_t* p = in + HeaderBytes + EntryBytes * i;
        if (p[13] || p[14] || p[15]) return false;
        e.leaf = uint32_t(Get(p, 4)); e.parent = uint32_t(Get(p + 4, 4));
        e.selected = Role(p[8]); e.alert = p[9]; e.directorState = p[10]; e.directorTarget = Role(p[11]);
        e.directorPeak = p[12]; e.awareSelected = GetFloat(p + 16); e.awareCopy = GetFloat(p + 20);
    }
    if (!Valid(s)) return false;
    out = s; return true;
}

// Client receiver: one host stream at a time (a relaunched host starts a new
// one); an older or repeated sequence of the current stream is ignored.
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; bool started = false;
    bool Admit(const State& s) {
        if (!started || s.stream != stream) { stream = s.stream; high = s.sequence; started = true; return true; }
        if (int32_t(s.sequence - high) <= 0) return false;
        high = s.sequence; return true;
    }
};
inline bool Fresh(bool have, uint32_t arrivedMs, uint32_t nowMs) { return have && uint32_t(nowMs - arrivedMs) < StaleMs; }

// What the client's 0A3D0 answers at the music's read (2BCF82) for a held
// replica: the host's selection, mapped to this process's bodies. Native = no
// answer (no fresh snapshot, or the replica's pair is not in it).
// NativeNpc (director target reads only): keep the replica's own value unless
// it names a player (the host's entry names another NPC, whose body here is not
// in the snapshot).
enum class Answer : uint8_t { Native = 0, Nobody = 1, LocalPlayer = 2, HostCopy = 3, NativeNpc = 4 };
inline Answer RoleAnswer(Role r) {
    switch (r) {
    case Role::ClientPlayer: return Answer::LocalPlayer;   // the host's copy of the friend is the friend here
    case Role::HostPlayer: return Answer::HostCopy;        // the host's player is the client's copy of it
    default: return Answer::Nobody;                        // another NPC or none: never the local player
    }
}
inline Answer SelectAnswer(bool fresh, const Entry* e) {
    if (!fresh || !e) return Answer::Native;
    return RoleAnswer(e->selected);
}
inline const Entry* Find(const State& s, uint32_t leaf, uint32_t parent) {
    for (unsigned i = 0; i < s.count; ++i) if (s.entries[i].leaf == leaf && s.entries[i].parent == parent) return &s.entries[i];
    return nullptr;
}

// The Alien branch of 2BCEA0 on the client (state 1: the nearest Alien not hidden):
// the music's awareness is the host Alien's awareness of the client's player.
// - it selected the copy (the friend): its selected record's awareness, exactly
//   what retail plays for the player an Alien hunts;
// - it selected the host's player: its awareness of its record of the copy (it
//   hunts the other player; the friend hears how aware it is of them);
// - it selected another NPC: retail's value (its selected record's awareness);
// - nothing selected: no record (retail: awareness 0).
struct AlienAnswer { bool answer = false, record = false; float value = 0; };
inline AlienAnswer AlienAwarenessAnswer(bool fresh, const Entry* e) {
    AlienAnswer a;
    if (!fresh || !e) return a;
    a.answer = true;
    switch (e->selected) {
    case Role::ClientPlayer: a.record = true; a.value = e->awareSelected; break;
    case Role::HostPlayer: a.record = true; a.value = e->awareCopy; break;
    case Role::Npc: a.record = true; a.value = e->awareSelected; break;
    default: break;
    }
    return a;
}

// The awareness monitors' director-entry reads for a held replica
// (2D46B0 +30 target, 2D47B0 +58 state, 2D4730 +5C peak; NPC_Highest_Awareness_Monitor
// 09BC60, NPC_Squad_GetAwarenessState 09CCE0, NPC_Squad_GetAwarenessWatermark 09D250).
// A value the host did not report (NoValue) keeps the native one.
inline bool MonitorState(bool fresh, const Entry* e, uint32_t& out) {
    if (!fresh || !e || e->directorState == NoValue) return false;
    out = e->directorState; return true;
}
inline bool MonitorPeak(bool fresh, const Entry* e, uint32_t& out) {
    if (!fresh || !e || e->directorPeak == NoValue) return false;
    out = e->directorPeak; return true;
}
inline Answer MonitorTarget(bool fresh, const Entry* e) {
    if (!fresh || !e) return Answer::Native;
    return e->directorTarget == Role::Npc ? Answer::NativeNpc : RoleAnswer(e->directorTarget);
}
// The monitors re-evaluate only on the director's message 6 (31AFE0 posts it when
// its +78 latch is set, by 30DE60 on a state change). A replica's entry never
// changes on the client, so the client latches it itself whenever what the
// monitors would read changes: this signature over the snapshot's director view
// (0 = no fresh snapshot: the monitors read native values again).
inline uint32_t MonitorSignature(bool fresh, const State& s) {
    if (!fresh) return 0;
    uint32_t h = 0x811C9DC5u;
    const auto mix = [&](uint32_t v) { for (int i = 0; i < 4; ++i) { h ^= uint8_t(v >> (8 * i)); h *= 0x01000193u; } };
    for (unsigned i = 0; i < s.count; ++i) {
        const auto& e = s.entries[i];
        mix(e.leaf); mix(e.parent); mix(uint32_t(e.directorState) | uint32_t(e.directorPeak) << 8 | uint32_t(e.directorTarget) << 16);
    }
    return h ? h : 1;
}
}  // namespace aimp::npc_tension_wire
