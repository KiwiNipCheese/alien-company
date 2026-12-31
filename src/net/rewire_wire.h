#pragma once
#include <cstdint>
#include <cstring>

// RWR1: host-owned Rewire toggles (game/rewire_relay.h, [net] rewire_relay), reliable and ordered.
//   Request  client -> host: the friend's Rewire UI toggled a system (events 3/4 on its +280 handler);
//            refused on the friend's machine, the host decides.
//   Answer   host -> client: the host's verdict on one request.
//   Toggle   host -> client: a toggle the host's own handler just applied (the host's UI, or a friend's
//            request); the client applies it through the same native handler.
// Systems and locations travel as the engine's own 8-byte entity key {leaf id, parent hash} (the key the
// UI posts its events to, 5236A0 resolves it), identical on both machines in the same level.
namespace aimp::rewire_wire {
constexpr uint32_t Magic = 0x31525752;   // "RWR1"
constexpr uint8_t Version = 1;
constexpr unsigned Bytes = 64;
enum class Kind : uint8_t { Request = 1, Answer = 2, Toggle = 3 };
enum class Verdict : uint8_t {
    None = 0, Applied = 1, AlreadyThere = 2, Unresolved = 3, NotItsLocation = 4, OverBudget = 5, Busy = 6, Disabled = 7, Count = 8
};
inline const char* VerdictName(Verdict v) {
    switch (v) {
    case Verdict::Applied: return "applied";
    case Verdict::AlreadyThere: return "already_there";
    case Verdict::Unresolved: return "system_unresolved";
    case Verdict::NotItsLocation: return "location_not_the_systems";
    case Verdict::OverBudget: return "over_power_budget";
    case Verdict::Busy: return "busy";
    case Verdict::Disabled: return "relay_off";
    default: return "none";
    }
}

struct Key {
    uint32_t leaf = 0, parent = 0;
    bool Valid() const { return leaf != 0; }
    bool Empty() const { return !leaf && !parent; }
    bool operator==(const Key& o) const { return leaf == o.leaf && parent == o.parent; }
};

struct Message {
    Kind kind = Kind::Request;
    uint8_t on = 0;                    // the requested / applied state (1 = system on: UI event 3, 0 = off: event 4)
    Verdict verdict = Verdict::None;   // Answer only
    uint64_t stream = 0;               // sender's stream (random, nonzero)
    uint32_t sequence = 0;             // 1, 2, ... per stream
    uint32_t generation = 0;           // sender's CharacterSpawnGeneration (diagnostic)
    uint32_t id = 0;                   // Request id (Answer echoes it); Toggle: the host's toggle serial
    uint32_t ms = 0;                   // sender's GetTickCount (diagnostic)
    Key system;                        // the RewireSystem
    Key location;                      // its RewireLocation (empty: the UI's location event was not seen)
    int32_t cost = -1;                 // the system's running_cost as the sender read it (diagnostic; -1 unknown)
    int32_t budget = -1;               // Answer: the host's free power when it decided. Request: what the friend's own open box had left (-1 unknown)
};

inline void Put(uint8_t* p, uint64_t v, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint64_t Get(const uint8_t* p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i); return v; }

inline bool Valid(const Message& m) {
    if (!m.stream || !m.sequence || !m.id || m.on > 1 || !m.system.Valid()) return false;
    if (!m.location.Valid() && !m.location.Empty()) return false;
    if (m.cost < -1 || m.cost > 1000 || m.budget < -1 || m.budget > 100000) return false;
    switch (m.kind) {
    case Kind::Request: case Kind::Toggle: return m.verdict == Verdict::None;
    case Kind::Answer: return m.verdict != Verdict::None && m.verdict < Verdict::Count;
    }
    return false;
}
inline unsigned Encode(const Message& m, uint8_t* out, unsigned capacity) {
    if (!out || capacity < Bytes || !Valid(m)) return 0;
    std::memset(out, 0, Bytes);
    Put(out, Magic, 4); out[4] = Version; out[5] = uint8_t(m.kind); out[6] = m.on; out[7] = uint8_t(m.verdict);
    Put(out + 8, m.stream, 8); Put(out + 16, m.sequence, 4); Put(out + 20, m.generation, 4); Put(out + 24, m.id, 4); Put(out + 28, m.ms, 4);
    Put(out + 32, m.system.leaf, 4); Put(out + 36, m.system.parent, 4); Put(out + 40, m.location.leaf, 4); Put(out + 44, m.location.parent, 4);
    Put(out + 48, uint32_t(m.cost), 4); Put(out + 52, uint32_t(m.budget), 4);
    return Bytes;   // 56..63 reserved, zero
}
inline bool Decode(const uint8_t* in, unsigned size, Message& out) {
    out = {};
    if (!in || size != Bytes || Get(in, 4) != Magic || in[4] != Version || Get(in + 56, 8)) return false;
    Message m; m.kind = Kind(in[5]); m.on = in[6]; m.verdict = Verdict(in[7]);
    m.stream = Get(in + 8, 8); m.sequence = uint32_t(Get(in + 16, 4)); m.generation = uint32_t(Get(in + 20, 4));
    m.id = uint32_t(Get(in + 24, 4)); m.ms = uint32_t(Get(in + 28, 4));
    m.system = {uint32_t(Get(in + 32, 4)), uint32_t(Get(in + 36, 4))}; m.location = {uint32_t(Get(in + 40, 4)), uint32_t(Get(in + 44, 4))};
    m.cost = int32_t(uint32_t(Get(in + 48, 4))); m.budget = int32_t(uint32_t(Get(in + 52, 4)));
    if (m.kind != Kind::Request && m.kind != Kind::Answer && m.kind != Kind::Toggle) return false;
    if (!Valid(m)) return false;
    out = m; return true;
}

// One peer stream at a time, strictly increasing sequence (as lift_wire::Receiver).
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

// The host's decision on one friend request (all inputs read natively on the host).
//   resolved     the system key resolved to a live RewireSystem
//   locationOk   no location was sent, or it resolved to a RewireLocation that holds this system
//   current      the system's state byte now; requested: the state asked for
//   cost         its running_cost; reservoir: the host's Rewire power reservoir (the UI's
//                callback_get_power_in_resevoir value; -1 = the host's Rewire UI was never loaded)
//   ledger       the power the friend's applied toggles freed (+) or drew (-) since the load
// Power is one party pool on the host: turning a system on needs cost <= reservoir + ledger.
// An unknown reservoir does not refuse (the friend's own UI already enforced its budget).
//   asked        what the friend's open box itself has left. It goes before the other two: the box works it out of its systems' states every frame (436640: capacity less what
//                is on), which are the same on both machines, while the host's own number is that of the box its player had open last, minutes ago and maybe elsewhere. With those
//                two alone a friend was refused power the host had just freed, or the box had to spare.
struct DecideIn {
    bool resolved = false, locationOk = false, current = false, requested = false;
    int32_t cost = 0, reservoir = -1, ledger = 0, asked = -1;
};
inline int32_t FreePower(const DecideIn& in) { return in.asked >= 0 ? in.asked : in.reservoir < 0 ? -1 : in.reservoir + in.ledger; }
inline Verdict Decide(const DecideIn& in) {
    if (!in.resolved) return Verdict::Unresolved;
    if (!in.locationOk) return Verdict::NotItsLocation;
    if (in.current == in.requested) return Verdict::AlreadyThere;
    if (in.requested && (in.asked >= 0 || in.reservoir >= 0) && in.cost > FreePower(in)) return Verdict::OverBudget;
    return Verdict::Applied;
}
// The ledger after an applied friend toggle: off frees the system's cost, on draws it.
inline int32_t LedgerAfter(int32_t ledger, bool on, int32_t cost) { return cost < 0 ? ledger : on ? ledger - cost : ledger + cost; }

// Pairing a UI toggle's two events. The Rewire UI posts the system's event and then the location's (which carries
// the system key), but CATHODE's trigger queue does not keep that order: two identical post pairs on a connected
// TECH_COMMS dump dispatched location-first, then system-first (tools/snapshot/native_paths_check.py rewire).
// A location event that finds no captured toggle of its system waits here (windowMs) for the system's event.
struct SeenLocation {
    Key location;
    uintptr_t state = 0;   // the RewireLocation's state (its system list at +1C..+28), for the caller's holds()
    uint8_t ev = 0;        // UI event 3 (on) / 4 (off)
    uint32_t at = 0;       // GetTickCount when seen
};
template <unsigned N> struct LocationsSeen {
    SeenLocation rows[N]{};
    unsigned count = 0;
    bool Add(const SeenLocation& s) { if (count >= N) return false; rows[count++] = s; return true; }
    // The newest row of event `ev` seen within windowMs for which holds(row) is true; removed from the list.
    template <class Holds> bool Take(uint8_t ev, uint32_t now, uint32_t windowMs, Holds holds, SeenLocation& out) {
        for (unsigned i = count; i-- > 0;) {
            const auto& r = rows[i];
            if (r.ev != ev || now - r.at >= windowMs || !holds(r)) continue;
            out = r;
            for (unsigned k = i + 1; k < count; ++k) rows[k - 1] = rows[k];
            --count;
            return true;
        }
        return false;
    }
    // Drops rows older than windowMs (their system's event never came); returns how many.
    unsigned Expire(uint32_t now, uint32_t windowMs) {
        unsigned keep = 0, dropped = 0;
        for (unsigned i = 0; i < count; ++i) { if (now - rows[i].at >= windowMs) ++dropped; else rows[keep++] = rows[i]; }
        count = keep;
        return dropped;
    }
    void Clear() { count = 0; }
};

// "4AF05BFE.2A690B1C.729B5F5C.A34CE758" (the twin lever's dotted full path) -> ids. false on a malformed path.
inline bool ParsePath(const char* text, size_t length, uint32_t* ids, unsigned capacity, unsigned& count) {
    count = 0; if (!text || !length) return false;
    uint32_t value = 0; unsigned digits = 0;
    for (size_t i = 0; i <= length; ++i) {
        const char c = i < length ? text[i] : '.';
        if (c == '.' || c == '/') {
            if (!digits || !value || count >= capacity) return false;
            ids[count++] = value; value = 0; digits = 0; continue;
        }
        unsigned d;
        if (c >= '0' && c <= '9') d = unsigned(c - '0'); else if (c >= 'a' && c <= 'f') d = unsigned(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = unsigned(c - 'A' + 10); else return false;
        if (++digits > 8) return false;
        value = (value << 4) | d;
    }
    return count >= 2;
}
}  // namespace aimp::rewire_wire
