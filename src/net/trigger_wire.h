#pragma once
#include <cstdint>
#include <cstring>

// TRG1: a story/world volume event the host's policy passed (game/trigger_policy.h, classes S,
// SP and SE), host -> client, reliable and ordered. The client replays it into its own mission
// script through 530640(manager, volume pair, subject pair, flags, 0, 0, 0.0), the call the
// engine's own networked-trigger receive makes (B12 apply 3DE2A0). The volume pair is the
// authored (leaf, instance hash), identical on both machines.
namespace aimp::trigger_wire {
constexpr uint32_t Magic = 0x31475254;   // "TRG1"
constexpr unsigned Bytes = 40;
enum class Kind : uint8_t { Enter = 1, Exit = 2 };
enum class Role : uint8_t { HostPlayer = 0, ClientPlayer = 1 };

struct Event {
    uint64_t stream = 0;       // the host's relay stream (random, nonzero; a relaunch starts a new one)
    uint32_t sequence = 0;     // 1, 2, ... per stream
    Kind kind = Kind::Enter;
    Role role = Role::HostPlayer;
    uint8_t cls = 0;           // trigger_catalog::Class (S = 3, SP = 4, SE = 6, SS = 8, B = 9)
    uint32_t generation = 0;   // the host's CharacterSpawnGeneration (diagnostic; a change resets the client queue)
    uint32_t leaf = 0, parent = 0;
    uint32_t hostMs = 0;       // the host's GetTickCount at the decision (diagnostic)
    bool late = false;         // fired while the friend loaded: its own script may have fired the same before the admission
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

inline bool Valid(const Event& e) {
    return e.stream && e.sequence && (e.kind == Kind::Enter || e.kind == Kind::Exit) &&
           (e.role == Role::HostPlayer || e.role == Role::ClientPlayer) && (e.cls == 3 || e.cls == 4 || e.cls == 6 || e.cls == 8 || e.cls == 9) && e.leaf && e.parent;
}
inline unsigned Encode(const Event& e, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(e)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = 1; out[5] = uint8_t(e.kind); out[6] = uint8_t(e.role); out[7] = e.cls;
    Put(out + 8, e.stream, 8); Put(out + 16, e.sequence, 4); Put(out + 20, e.generation, 4);
    Put(out + 24, e.leaf, 4); Put(out + 28, e.parent, 4); Put(out + 32, e.hostMs, 4);
    out[36] = e.late ? 1 : 0;
    return Bytes;
}
inline bool Decode(const uint8_t* in, unsigned size, Event& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != 1 || Get(in + 36, 4) > 1) return false;
    Event e; e.kind = Kind(in[5]); e.role = Role(in[6]); e.cls = in[7];
    e.stream = Get(in + 8, 8); e.sequence = uint32_t(Get(in + 16, 4)); e.generation = uint32_t(Get(in + 20, 4));
    e.leaf = uint32_t(Get(in + 24, 4)); e.parent = uint32_t(Get(in + 28, 4)); e.hostMs = uint32_t(Get(in + 32, 4)); e.late = in[36] != 0;
    if (!Valid(e)) return false;
    out = e; return true;
}

// Client receiver: one host stream at a time (a new stream replaces the old one, as a relaunched
// host would), strictly increasing sequence. A gap is counted, never fatal: the transport is
// reliable and ordered, so a gap means the host dropped an event on its side (queue overflow).
struct Receiver {
    uint64_t stream = 0; uint32_t high = 0; bool started = false;
    enum class Verdict { Accept, Duplicate, NewStream };
    Verdict Admit(const Event& e, uint32_t& gap) {
        gap = 0;
        Verdict verdict = Verdict::Accept;
        if (!started || e.stream != stream) { verdict = started ? Verdict::NewStream : Verdict::Accept; stream = e.stream; high = 0; started = true; }
        if (high && int32_t(e.sequence - high) <= 0) return Verdict::Duplicate;
        if (e.sequence > high + 1 && high) gap = e.sequence - high - 1;
        high = e.sequence;
        return verdict;
    }
};
}  // namespace aimp::trigger_wire
