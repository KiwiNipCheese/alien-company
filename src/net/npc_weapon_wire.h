#pragma once
// NPC weapon event relay wire and policy (game/npc_weapon_relay.cpp). Host -> client on the
// native event channel's reliable ordered path (net/native_event_channel.cpp),
// so a shot stays ordered with the B25/B26 hits it caused:
//   Shot   one 0x100014 post of a host-simulated NPC's weapon (retail 384850:
//          530640(mgr, item+14, item+14, 0x100014, n*0x60, HITD records, 0.0)),
//          with the host tick of the capture (the NPC pose stream's clock) and
//          a role per record for its hit pair (+30/+34): player pairs differ
//          between the machines, everything else is shared.
//   States the drawn/holstered state of every armed NPC simulated on the host
//          (weapon controller body+1100: slot +150C, drawn +1510).
// Pure (no Windows, no process access); unit-tested by tools/test_npc_weapon_wire.cpp.
#include "net/native_event_policy.h"
#include "net/pickup_wire.h"

namespace aimp::npc_weapon {
namespace ne = native_event;
using LoadKey = pickup_wire::LoadKey;
using Epoch = pickup_wire::Epoch;
using pickup_wire::Get;
using pickup_wire::Put;

constexpr uint32_t Magic = 0x3153574E;   // "NWS1"
constexpr uint8_t Version = 1;
constexpr uint32_t kRecordBytes = 0x60, kMaxRecords = 17;   // HITD, the pellet limit (B26 kMaxPellets)
constexpr uint32_t kHitdTag = 0x44544948;                   // 'HITD' at record +00
constexpr uint32_t kFiredEvent = 0x100014;                  // AIMED_WEAPON "fired" (handler 14A240)
constexpr unsigned Header = 64, ShotHead = 24, StateBytes = 12, MaxStates = 18;
constexpr unsigned MaxBytes = Header + ShotHead + kMaxRecords + kMaxRecords * kRecordBytes;
// HITD record offsets the relay touches.
constexpr unsigned kRecWeapon = 0x28, kRecHit = 0x30, kRecHitKind = 0x50;
enum class Kind : uint8_t { Shot = 1, States = 2 };

struct Shot {
    ne::Pair shooter, weapon;
    uint32_t hostTick = 0;     // host GetTickCount at capture (NPC sample clock)
    uint16_t age = 0;          // capture -> send on the host, ms
    uint8_t count = 0;         // records
    ne::Role roles[kMaxRecords] = {};
    uint8_t records[kMaxRecords * kRecordBytes] = {};
};
struct State { ne::Pair shooter; uint8_t slot = 0xFF, drawn = 0; };

// header: magic u32 | version u8 | kind u8 | count u8 | 0 u8 | load host u64 | hostNonce u64 | clientNonce u64 |
//         load sequence u32 | source session u64 | source generation u32 | target session u64 | target generation u32 |
//         sentMs u32
// Shot:   shooter pair 8 | weapon pair 8 | hostTick u32 | age u16 | records u8 | 0 u8 | roles[count] | records[count*0x60]
// States: count x {pair 8 | slot u8 | drawn u8 | 0 u16}
struct Packet {
    Kind kind = Kind::Shot;
    LoadKey load;
    Epoch source, target;
    uint32_t sentMs = 0;
    Shot shot;
    uint8_t states = 0;
    State state[MaxStates];
};

inline bool ValidShot(const Shot& s)
{
    if (!s.shooter.Valid() || !s.weapon.Valid() || !s.count || s.count > kMaxRecords) return false;
    for (unsigned i = 0; i < s.count; ++i) {
        if (uint8_t(s.roles[i]) >= ne::kRoleCount) return false;
        uint32_t tag = 0;
        std::memcpy(&tag, s.records + i * kRecordBytes, 4);
        if (tag != kHitdTag) return false;
    }
    return true;
}

inline bool Valid(const Packet& p)
{
    if (!p.load.Valid() || !p.source.Valid() || !p.target.Valid()) return false;
    if (p.kind == Kind::Shot) return ValidShot(p.shot);
    if (p.kind != Kind::States || !p.states || p.states > MaxStates) return false;
    for (unsigned i = 0; i < p.states; ++i)
        if (!p.state[i].shooter.Valid() || p.state[i].drawn > 1 || p.state[i].slot > 10) return false;
    return true;
}

inline unsigned Size(const Packet& p)
{
    return p.kind == Kind::Shot ? Header + ShotHead + p.shot.count + p.shot.count * kRecordBytes : Header + p.states * StateBytes;
}

inline unsigned Encode(const Packet& p, uint8_t* out, unsigned capacity)
{
    if (!out || !Valid(p)) return 0;
    const unsigned n = Size(p);
    if (capacity < n) return 0;
    std::memset(out, 0, n);
    Put(out, Magic, 4); out[4] = Version; out[5] = uint8_t(p.kind);
    out[6] = p.kind == Kind::Shot ? 1 : p.states;
    Put(out + 8, p.load.host, 8); Put(out + 16, p.load.hostNonce, 8); Put(out + 24, p.load.clientNonce, 8);
    Put(out + 32, p.load.sequence, 4);
    Put(out + 36, p.source.session, 8); Put(out + 44, p.source.generation, 4);
    Put(out + 48, p.target.session, 8); Put(out + 56, p.target.generation, 4);
    Put(out + 60, p.sentMs, 4);
    uint8_t* b = out + Header;
    if (p.kind == Kind::Shot) {
        const Shot& s = p.shot;
        ne::WritePair(b, s.shooter); ne::WritePair(b + 8, s.weapon);
        Put(b + 16, s.hostTick, 4); Put(b + 20, s.age, 2); b[22] = s.count;
        for (unsigned i = 0; i < s.count; ++i) b[ShotHead + i] = uint8_t(s.roles[i]);
        std::memcpy(b + ShotHead + s.count, s.records, s.count * kRecordBytes);
    } else {
        for (unsigned i = 0; i < p.states; ++i, b += StateBytes) {
            ne::WritePair(b, p.state[i].shooter); b[8] = p.state[i].slot; b[9] = p.state[i].drawn;
        }
    }
    return n;
}

inline bool Decode(const uint8_t* b, unsigned n, Packet& p)
{
    p = Packet{};
    if (!b || n < Header || n > MaxBytes || Get(b, 4) != Magic || b[4] != Version || b[7]) return false;
    p.kind = Kind(b[5]);
    p.load = {Get(b + 8, 8), Get(b + 16, 8), Get(b + 24, 8), uint32_t(Get(b + 32, 4))};
    p.source = {Get(b + 36, 8), uint32_t(Get(b + 44, 4))};
    p.target = {Get(b + 48, 8), uint32_t(Get(b + 56, 4))};
    p.sentMs = uint32_t(Get(b + 60, 4));
    const uint8_t* body = b + Header;
    const unsigned rest = n - Header;
    if (p.kind == Kind::Shot) {
        if (b[6] != 1 || rest < ShotHead) return false;
        Shot& s = p.shot;
        s.shooter = ne::ReadPair(body); s.weapon = ne::ReadPair(body + 8);
        s.hostTick = uint32_t(Get(body + 16, 4)); s.age = uint16_t(Get(body + 20, 2)); s.count = body[22];
        if (body[23] || s.count > kMaxRecords || rest != ShotHead + s.count + s.count * kRecordBytes) return false;
        for (unsigned i = 0; i < s.count; ++i) s.roles[i] = ne::Role(body[ShotHead + i]);
        std::memcpy(s.records, body + ShotHead + s.count, s.count * kRecordBytes);
    } else if (p.kind == Kind::States) {
        p.states = b[6];
        if (p.states > MaxStates || rest != p.states * StateBytes) return false;
        for (unsigned i = 0; i < p.states; ++i) {
            const uint8_t* e = body + i * StateBytes;
            if (e[10] || e[11]) return false;
            p.state[i].shooter = ne::ReadPair(e); p.state[i].slot = e[8]; p.state[i].drawn = e[9];
        }
    } else return false;
    return Valid(p);
}

// Host: roles of a captured shot's hit pairs (record +30/+34).
inline void TagRoles(Shot& s, const ne::Players& host)
{
    for (unsigned i = 0; i < s.count && i < kMaxRecords; ++i)
        s.roles[i] = ne::RoleOnHost(ne::ReadPair(s.records + i * kRecordBytes + kRecHit), host);
}

// Client: rewrite every record for this machine: the shooter's weapon entity
// is the client's replica weapon pair; a player hit pair maps to this
// machine's body for that role. A hit this machine cannot name (no copy yet)
// stays an impact at the record's point: pair zeroed, hit kind 0 (a miss).
// Returns how many hit pairs were unmapped.
inline unsigned Remap(Shot& s, const ne::Pair& weapon, const ne::Players& client)
{
    unsigned unmapped = 0;
    for (unsigned i = 0; i < s.count && i < kMaxRecords; ++i) {
        uint8_t* r = s.records + i * kRecordBytes;
        ne::WritePair(r + kRecWeapon, weapon);
        const ne::Pair wire = ne::ReadPair(r + kRecHit);
        if (!wire.Valid()) continue;
        ne::Pair mapped;
        if (!ne::PairOnClient(s.roles[i], wire, client, mapped)) {
            ne::WritePair(r + kRecHit, ne::Pair{});
            r[kRecHitKind] = 0;
            ++unmapped;
            continue;
        }
        ne::WritePair(r + kRecHit, mapped);
    }
    return unmapped;
}

// Client release: the shot plays when the replica's presentation clock (host
// sample ticks, npc_replica_native.h presentationTimeMs) reaches the shot's
// host tick, so the flash lines up with the streamed recoil; at most
// kMaxHoldMs after receipt (no clock, a stalled replica), and never once older
// than maxAgeMs (session_timeouts::kOrderedEventMaxAgeMs).
constexpr uint32_t kMaxHoldMs = 500;
enum class Release : uint8_t { Wait, Now, Stale };
inline Release Due(uint32_t now, uint32_t receivedAt, uint16_t age, uint32_t hostTick, bool clock, uint32_t presentationTick,
                   uint32_t maxAgeMs)
{
    const uint32_t held = now - receivedAt;
    if (held + age > maxAgeMs) return Release::Stale;
    if (held >= kMaxHoldMs) return Release::Now;
    if (clock && int32_t(presentationTick - hostTick) >= 0) return Release::Now;
    return clock ? Release::Wait : Release::Now;
}

} // namespace aimp::npc_weapon
