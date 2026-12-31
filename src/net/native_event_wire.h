#pragma once
// Wire format of the native event relay channel (net/native_event_channel.cpp). Host -> client: batches of captured retail F2
// apply messages (Events). Client -> host: a receipt (Ack). Reliable, ordered
// session transport; bound to the admitted load and both player epochs like
// the other gameplay channels. Pure; unit-tested by tools/test_native_event_wire.cpp.
#include "net/native_event_policy.h"
#include "net/pickup_wire.h"

namespace aimp::native_event_wire {
using LoadKey = pickup_wire::LoadKey;
using Epoch = pickup_wire::Epoch;
using pickup_wire::Get;
using pickup_wire::Put;
namespace ne = native_event;

constexpr uint32_t Magic = 0x3156454E;   // "NEV1"
constexpr uint8_t Version = 1;
constexpr unsigned Header = 76, RecordHeader = 8, MaxEvents = 12;
constexpr unsigned MaxBytes = Header + MaxEvents * (RecordHeader + ne::kMaxPayload);
enum class Kind : uint8_t { Events = 1, Ack = 2, ScriptHits = 3, BlastHits = 4, FriendHits = 5 };   // FriendHits: what the client's own shots and blows struck, and its swings (FriendHit); empty: "I tell mine"; applied: TellsBlows or 0
//   // ScriptHits: client -> host (native_event_policy.h ScriptHit); BlastHits: the same way (BlastHit)

constexpr uint32_t TellsBlows = 1;       // [net] friend_blows of the client

// One relayed message: retail apply id, the role of each script pair it
// carries (target, source, extra; Shared unless the pair is a player), the
// host-side age (capture -> send) and the payload exactly as the host engine
// relayed it. Pairs with a player role are rewritten by the receiver.
struct Event {
    uint8_t id = 0;
    ne::Role roles[3] = {};
    uint16_t age = 0, size = 0;
    uint8_t payload[ne::kMaxPayload] = {};
};

// header: magic u32 | version u8 | kind u8 | count u8 | 0 u8 | load host u64 | hostNonce u64 | clientNonce u64 |
//         load sequence u32 | source session u64 | source generation u32 | target session u64 |
//         target generation u32 | sentMs u32 | first u32 | applied u32 | skipped u32
// record: id u8 | target role u8 | source role u8 | extra role u8 | age u16 | size u16 | payload
struct Packet {
    Kind kind = Kind::Events;
    LoadKey load;
    Epoch source, target;
    uint32_t sentMs = 0;
    uint32_t first = 0;            // Events: sequence of events[0] (>= 1); Ack: highest sequence received in order
    uint32_t applied = 0, skipped = 0;   // Ack: the client's totals
    uint8_t count = 0;
    Event events[MaxEvents];
};

inline bool ValidShape(const Event& e)
{
    const ne::Policy* p = ne::Find(e.id);
    if (!p || p->rule != ne::Rule::Relay || !e.size || e.size > ne::kMaxPayload ||
        ne::PayloadBytes(e.id, e.payload, e.size) != int(e.size)) return false;
    const int8_t offsets[3] = {p->target, p->source, p->extra};
    for (unsigned i = 0; i < 3; ++i) {
        if (uint8_t(e.roles[i]) >= ne::kRoleCount) return false;
        if (offsets[i] < 0 && e.roles[i] != ne::Role::Shared) return false;
        if (offsets[i] >= 0 && unsigned(offsets[i]) + 8 > e.size) return false;
    }
    return true;
}
inline bool ValidEvent(const Event& e)
{
    // The client's own player travels as a target only for a shot or blast that is shown on it, by somebody who is no player (DecideOnHost).
    return ValidShape(e) && (e.roles[0] != ne::Role::ClientPlayer || (ne::HitShown(e.id) && e.roles[1] == ne::Role::Shared));
}
inline bool ValidScriptHit(const Event& e)
{
    return ValidShape(e) && ne::HitShown(e.id) && e.roles[0] == ne::Role::ClientPlayer && e.roles[1] == ne::Role::ClientPlayer &&
           e.roles[2] == ne::Role::Shared && ne::HitAmount(e.id, e.payload, e.size);
}

inline bool ValidBlastHit(const Event& e)
{
    return ValidShape(e) && e.roles[0] == ne::Role::Shared && e.roles[1] == ne::Role::ClientPlayer && e.roles[2] == ne::Role::Shared &&
           ne::BlastShape(e.id, e.payload, e.size) && ne::ReadPair(e.payload + 8).Valid();
}

inline bool ValidFriendHit(const Event& e)
{
    return ValidShape(e) && e.roles[0] == ne::Role::Shared && e.roles[1] == ne::Role::ClientPlayer && e.roles[2] == ne::Role::Shared &&
           ne::FriendHitShape(e.id, e.payload, e.size) && ne::ReadPair(e.payload + 8).Valid();
}

inline bool Valid(const Packet& p)
{
    if (!p.load.Valid() || !p.source.Valid() || !p.target.Valid()) return false;
    if (p.kind == Kind::Ack) return p.count == 0;
    if (p.kind == Kind::ScriptHits || p.kind == Kind::BlastHits) {
        if (!p.count || p.count > MaxEvents || p.first || p.applied || p.skipped) return false;
        for (unsigned i = 0; i < p.count; ++i) if (!(p.kind == Kind::ScriptHits ? ValidScriptHit(p.events[i]) : ValidBlastHit(p.events[i]))) return false;
        return true;
    }
    if (p.kind == Kind::FriendHits) {
        if (p.count > MaxEvents || p.first || p.applied > TellsBlows || p.skipped) return false;
        for (unsigned i = 0; i < p.count; ++i) if (!ValidFriendHit(p.events[i])) return false;
        return true;
    }
    if (p.kind != Kind::Events || !p.count || p.count > MaxEvents || !p.first || p.applied || p.skipped ||
        p.first > UINT32_MAX - p.count) return false;
    for (unsigned i = 0; i < p.count; ++i) if (!ValidEvent(p.events[i])) return false;
    return true;
}

inline unsigned Size(const Packet& p)
{
    unsigned n = Header;
    if (p.kind != Kind::Ack)
        for (unsigned i = 0; i < p.count && i < MaxEvents; ++i) n += RecordHeader + p.events[i].size;
    return n;
}

inline unsigned Encode(const Packet& p, uint8_t* out, unsigned capacity)
{
    if (!out || !Valid(p)) return 0;
    const unsigned n = Size(p);
    if (capacity < n) return 0;
    std::memset(out, 0, n);
    Put(out, Magic, 4); out[4] = Version; out[5] = uint8_t(p.kind); out[6] = p.count;
    Put(out + 8, p.load.host, 8); Put(out + 16, p.load.hostNonce, 8); Put(out + 24, p.load.clientNonce, 8);
    Put(out + 32, p.load.sequence, 4);
    Put(out + 36, p.source.session, 8); Put(out + 44, p.source.generation, 4);
    Put(out + 48, p.target.session, 8); Put(out + 56, p.target.generation, 4);
    Put(out + 60, p.sentMs, 4); Put(out + 64, p.first, 4); Put(out + 68, p.applied, 4); Put(out + 72, p.skipped, 4);
    unsigned at = Header;
    for (unsigned i = 0; i < p.count; ++i) {
        const Event& e = p.events[i];
        out[at] = e.id;
        for (unsigned r = 0; r < 3; ++r) out[at + 1 + r] = uint8_t(e.roles[r]);
        Put(out + at + 4, e.age, 2); Put(out + at + 6, e.size, 2);
        std::memcpy(out + at + RecordHeader, e.payload, e.size);
        at += RecordHeader + e.size;
    }
    return n;
}

inline bool Decode(const uint8_t* b, unsigned n, Packet& p)
{
    p = Packet{};
    if (!b || n < Header || n > MaxBytes || Get(b, 4) != Magic || b[4] != Version || b[7]) return false;
    p.kind = Kind(b[5]);
    p.count = b[6];
    p.load = {Get(b + 8, 8), Get(b + 16, 8), Get(b + 24, 8), uint32_t(Get(b + 32, 4))};
    p.source = {Get(b + 36, 8), uint32_t(Get(b + 44, 4))};
    p.target = {Get(b + 48, 8), uint32_t(Get(b + 56, 4))};
    p.sentMs = uint32_t(Get(b + 60, 4)); p.first = uint32_t(Get(b + 64, 4));
    p.applied = uint32_t(Get(b + 68, 4)); p.skipped = uint32_t(Get(b + 72, 4));
    if (p.count > MaxEvents) return false;
    unsigned at = Header;
    for (unsigned i = 0; i < p.count; ++i) {
        if (n - at < RecordHeader) return false;
        Event& e = p.events[i];
        e.id = b[at];
        for (unsigned r = 0; r < 3; ++r) e.roles[r] = ne::Role(b[at + 1 + r]);
        e.age = uint16_t(Get(b + at + 4, 2)); e.size = uint16_t(Get(b + at + 6, 2));
        if (e.size > ne::kMaxPayload || n - at - RecordHeader < e.size) return false;
        std::memcpy(e.payload, b + at + RecordHeader, e.size);
        at += RecordHeader + e.size;
    }
    return at == n && Valid(p);
}

} // namespace aimp::native_event_wire
