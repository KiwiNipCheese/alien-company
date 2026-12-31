#pragma once
#include <cstdint>
#include <cstring>

// NVC1: what a host-run creature says, relayed to the client's passive replica
// of it (npc_voice.cpp). Neither runs on a held replica: its behaviour tree and
// squad dialogue never execute, so without the relay the client hears no Alien
// vocal and no Working Joe / human bark.
//
// - Vocal: the Alien's sound component "play vocal type" 384230
//   (thiscall(body+11A0, type) RET 4; kind 1 only). Types are the enum at
//   123D298 (0 flame, 6 ordnance, 7 searching, 8 searching fail, 9 stalking,
//   0xA starts searching, 0xB suspects target, 0xC/0xD suspicious item ...).
// - Bark: the squad dialogue notify 2DF220 (thiscall(manager, speaker, event,
//   unused) RET C, event < 0x26) after its own gates passed. The monitor message
//   it posts (530640, type 6, 0x14 bytes) is {speaker pair, event, several in
//   squad, speaker's selected target's profile kind}; the client rebuilds the
//   same message for its replica and posts it to its own monitors.
//
// - Notice (wire version 2): the director's "first Joe to notice the player"
//   (30E700, npc_notice.h) begun (value 0) or ended (value 1) for the client's
//   copy on the host. The client starts/ends the same head look (the Joe's
//   look IK body+1358, slot 4) on its replica of that Joe, at its own camera.
//   A build that knows only version 1 refuses the frame (in[4] != 1), so the
//   kind never reaches an older client's apply path.
//
// The speaker is named by its script pair (Character+54/+58), the identity both
// machines share; nothing per process crosses the wire. sourceMs is the host's
// GetTickCount() at capture, the clock of the NPC samples (npc_position
// State.sampleTimeMs), so the client can play the line when its presentation
// clock reaches it.
namespace aimp::npc_voice_wire {
constexpr uint32_t Magic = 0x3143564E;    // "NVC1"
constexpr unsigned Bytes = 44;
constexpr uint8_t Version = 1, NoticeVersion = 2;
enum class Kind : uint8_t { Vocal = 0, Bark = 1, Notice = 2, Count = 3 };
enum class NoticePhase : uint8_t { Begin = 0, End = 1 };
// Who the speaker's selected target was on the host.
enum class Target : uint8_t { None = 0, HostPlayer = 1, ClientPlayer = 2, Npc = 3, Count = 4 };
constexpr uint32_t MaxAgeMs = 1000;        // capture -> send on the host
constexpr uint8_t MaxVocal = 0x1F, MaxBark = 0x25;

struct Event {
    uint64_t stream = 0;        // the host's relay stream (random, nonzero)
    uint32_t sequence = 0;      // 1, 2, ... per stream
    Kind kind = Kind::Vocal;
    uint8_t value = 0;          // vocal type or bark event
    bool several = false;       // bark: "several in squad" (manager[0]+20 > 1)
    Target target = Target::None;
    int32_t targetKind = -1;    // bark: profile kind of the selected target, -1 none
    uint32_t leaf = 0, parent = 0;
    uint32_t sourceMs = 0;      // host GetTickCount() at capture
    uint16_t ageMs = 0;         // capture -> send
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

inline bool Valid(const Event& e) {
    if (!e.stream || !e.sequence || !e.leaf || !e.parent || uint8_t(e.kind) >= uint8_t(Kind::Count) ||
        uint8_t(e.target) >= uint8_t(Target::Count) || e.ageMs > MaxAgeMs) return false;
    if (e.kind == Kind::Vocal) return e.value <= MaxVocal && !e.several && e.target == Target::None && e.targetKind == -1;
    // A notice is always of the client's own player (profile kind 0).
    if (e.kind == Kind::Notice) return e.value <= uint8_t(NoticePhase::End) && !e.several && e.target == Target::ClientPlayer && e.targetKind == 0;
    return e.value <= MaxBark && e.targetKind >= -1 && e.targetKind < 32 && ((e.targetKind == -1) == (e.target == Target::None));
}
inline unsigned Encode(const Event& e, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(e)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = e.kind == Kind::Notice ? NoticeVersion : Version; out[5] = uint8_t(e.kind); out[6] = e.value; out[7] = e.several ? 1 : 0;
    Put(out + 8, e.stream, 8); Put(out + 16, e.sequence, 4);
    Put(out + 20, e.leaf, 4); Put(out + 24, e.parent, 4);
    Put(out + 28, uint32_t(e.targetKind), 4); out[32] = uint8_t(e.target);
    Put(out + 34, e.ageMs, 2); Put(out + 36, e.sourceMs, 4);
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Event& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || (in[4] != Version && in[4] != NoticeVersion) || in[7] > 1 || in[33] || Get(in + 40, 4)) return false;
    // Version 2 carries notices only; a notice in a version-1 frame is malformed.
    if ((in[4] == NoticeVersion) != (in[5] == uint8_t(Kind::Notice))) return false;
    Event e; e.kind = Kind(in[5]); e.value = in[6]; e.several = in[7] != 0;
    e.stream = Get(in + 8, 8); e.sequence = uint32_t(Get(in + 16, 4));
    e.leaf = uint32_t(Get(in + 20, 4)); e.parent = uint32_t(Get(in + 24, 4));
    e.targetKind = int32_t(uint32_t(Get(in + 28, 4))); e.target = Target(in[32]);
    e.ageMs = uint16_t(Get(in + 34, 2)); e.sourceMs = uint32_t(Get(in + 36, 4));
    if (!Valid(e)) return false;
    out = e; return true;
}

// Client receiver: one host stream at a time (a relaunched host starts a new
// one), strictly increasing sequence, and a token bucket (a squad argument is a
// few lines a second; an Alien a few vocals a minute).
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; uint32_t tokens = 0, lastMs = 0; bool started = false;
    static constexpr uint32_t Burst = 16, RefillMs = 50;   // 20/s sustained, 16 at once
    enum class Verdict { Accept, Duplicate, RateLimited };
    Verdict Admit(const Event& e, uint32_t nowMs) {
        if (!started || e.stream != stream) { stream = e.stream; high = 0; tokens = Burst; lastMs = nowMs; started = true; }
        if (high && int32_t(e.sequence - high) <= 0) return Verdict::Duplicate;
        const uint32_t refill = (nowMs - lastMs) / RefillMs;
        if (refill) { tokens = tokens + refill > Burst ? Burst : tokens + refill; lastMs += refill * RefillMs; }
        high = e.sequence;
        if (!tokens) return Verdict::RateLimited;
        --tokens; return Verdict::Accept;
    }
};

// When the client plays a line: once its presentation clock (host ticks, the
// replica's playback delay already subtracted) reaches the host's capture time,
// at most HoldMs after arrival (a late timeline never silences it), and never a
// line older than DropMs on arrival (the moment is gone).
constexpr uint32_t HoldMs = 400, DropMs = 1500;
inline bool Due(uint32_t sourceMs, bool clockReady, uint32_t presentationMs, uint32_t arrivedMs, uint32_t nowMs) {
    if (uint32_t(nowMs - arrivedMs) >= HoldMs || !clockReady) return true;
    return int32_t(presentationMs - sourceMs) >= 0;
}
}  // namespace aimp::npc_voice_wire
