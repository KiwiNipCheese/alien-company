#include "net/npc_weapon_wire.h"
#include <cassert>
#include <cstdio>
#include <vector>

// NPC weapon relay wire and policy (net/npc_weapon_wire.h).
namespace {
namespace nw = aimp::npc_weapon;
namespace ne = aimp::native_event;

void Record(uint8_t* r, const ne::Pair& weapon, const ne::Pair& hit, uint8_t kind)
{
    std::memset(r, 0, nw::kRecordBytes);
    const uint32_t tag = nw::kHitdTag;
    std::memcpy(r, &tag, 4);
    ne::WritePair(r + nw::kRecWeapon, weapon);
    ne::WritePair(r + nw::kRecHit, hit);
    r[nw::kRecHitKind] = kind;
    r[0x4E] = 40;   // damage
}
nw::Packet Base(nw::Kind kind)
{
    nw::Packet p;
    p.kind = kind; p.load = {1, 11, 22, 3}; p.source = {101, 31}; p.target = {202, 41}; p.sentMs = 77;
    return p;
}
} // namespace

int main()
{
    const ne::Pair hughes{0xB360341C, 0xF9E9A9FB}, pistol{0x6C31580C, 0x0A8B376E};
    const ne::Pair hostPlayer{0xB222F72F, 0x11111111}, hostCopy{0xB360341C, 0xA1A00002};
    const ne::Pair clientPlayer{0xB222F72F, 0x11111111}, clientCopy{0xB360341C, 0xA1A00007};
    const ne::Pair joe{0xB360341C, 0x4727195B};
    const ne::Players host{hostPlayer, hostCopy}, client{clientPlayer, clientCopy};

    // A three-pellet shot: the copy of the client, a Joe, and a miss.
    nw::Packet p = Base(nw::Kind::Shot);
    p.shot.shooter = hughes; p.shot.weapon = pistol; p.shot.hostTick = 123456; p.shot.age = 17; p.shot.count = 3;
    Record(p.shot.records, pistol, hostCopy, 1);
    Record(p.shot.records + nw::kRecordBytes, pistol, joe, 2);
    Record(p.shot.records + 2 * nw::kRecordBytes, pistol, ne::Pair{}, 0);
    nw::TagRoles(p.shot, host);
    assert(p.shot.roles[0] == ne::Role::ClientPlayer && p.shot.roles[1] == ne::Role::Shared && p.shot.roles[2] == ne::Role::Shared);
    std::vector<uint8_t> bytes(nw::MaxBytes);
    const unsigned n = nw::Encode(p, bytes.data(), unsigned(bytes.size()));
    assert(n == nw::Header + nw::ShotHead + 3 + 3 * nw::kRecordBytes);
    nw::Packet d;
    assert(nw::Decode(bytes.data(), n, d));
    assert(d.kind == nw::Kind::Shot && d.load == p.load && d.source == p.source && d.target == p.target && d.sentMs == 77);
    assert(d.shot.shooter == hughes && d.shot.weapon == pistol && d.shot.hostTick == 123456 && d.shot.age == 17 && d.shot.count == 3);
    assert(!std::memcmp(d.shot.records, p.shot.records, 3 * nw::kRecordBytes) && d.shot.roles[0] == ne::Role::ClientPlayer);
    // Truncated, padded, a wrong tag, too many records: refused.
    assert(!nw::Decode(bytes.data(), n - 1, d) && !nw::Decode(bytes.data(), n + 1, d));
    {
        auto bad = bytes; bad[nw::Header + nw::ShotHead + 3] ^= 1;   // first record's 'HITD'
        assert(!nw::Decode(bad.data(), n, d));
        nw::Packet many = p; many.shot.count = nw::kMaxRecords + 1;
        assert(!nw::Encode(many, bytes.data(), unsigned(bytes.size())));
        nw::Packet none = p; none.shot.count = 0;
        assert(!nw::Encode(none, bytes.data(), unsigned(bytes.size())));
        nw::Packet badRole = p; badRole.shot.roles[1] = ne::Role(3);
        assert(!nw::Encode(badRole, bytes.data(), unsigned(bytes.size())));
    }
    // The full 17-pellet shotgun blast fits.
    {
        nw::Packet big = p; big.shot.count = nw::kMaxRecords;
        for (unsigned i = 0; i < nw::kMaxRecords; ++i) Record(big.shot.records + i * nw::kRecordBytes, pistol, joe, 1);
        const unsigned m = nw::Encode(big, bytes.data(), unsigned(bytes.size()));
        assert(m == nw::MaxBytes && nw::Decode(bytes.data(), m, d) && d.shot.count == nw::kMaxRecords);
    }

    // Client remap: the weapon pair is the replica's; the client copy role becomes the client's own
    // player; a shared pair stays; a host-player hit with no copy here becomes a miss at the point.
    nw::Shot s = p.shot;
    const ne::Pair replicaWeapon{0x6C31580C, 0x0BBBBBBB};
    assert(nw::Remap(s, replicaWeapon, client) == 0);
    assert(ne::ReadPair(s.records + nw::kRecWeapon) == replicaWeapon && ne::ReadPair(s.records + 2 * nw::kRecordBytes + nw::kRecWeapon) == replicaWeapon);
    assert(ne::ReadPair(s.records + nw::kRecHit) == clientPlayer && s.records[nw::kRecHitKind] == 1);
    assert(ne::ReadPair(s.records + nw::kRecordBytes + nw::kRecHit) == joe);
    assert(!ne::ReadPair(s.records + 2 * nw::kRecordBytes + nw::kRecHit).Valid());
    nw::Shot hostHit = p.shot;
    hostHit.roles[0] = ne::Role::HostPlayer;
    assert(nw::Remap(hostHit, replicaWeapon, ne::Players{clientPlayer, {}}) == 1);
    assert(!ne::ReadPair(hostHit.records + nw::kRecHit).Valid() && hostHit.records[nw::kRecHitKind] == 0 && hostHit.records[0x4E] == 40);
    nw::Shot hostHit2 = p.shot;
    hostHit2.roles[0] = ne::Role::HostPlayer;
    assert(nw::Remap(hostHit2, replicaWeapon, client) == 0 && ne::ReadPair(hostHit2.records + nw::kRecHit) == clientCopy);

    // Drawn states.
    nw::Packet st = Base(nw::Kind::States);
    st.states = 2;
    st.state[0] = {hughes, 1, 1};
    st.state[1] = {joe, 0, 0};
    const unsigned k = nw::Encode(st, bytes.data(), unsigned(bytes.size()));
    assert(k == nw::Header + 2 * nw::StateBytes && nw::Decode(bytes.data(), k, d));
    assert(d.kind == nw::Kind::States && d.states == 2 && d.state[0].shooter == hughes && d.state[0].slot == 1 && d.state[0].drawn == 1);
    st.state[1].drawn = 2;
    assert(!nw::Encode(st, bytes.data(), unsigned(bytes.size())));
    st.state[1].drawn = 0; st.state[1].slot = 11;
    assert(!nw::Encode(st, bytes.data(), unsigned(bytes.size())));
    nw::Packet emptyStates = Base(nw::Kind::States);
    assert(!nw::Encode(emptyStates, bytes.data(), unsigned(bytes.size())));
    // Another magic (the native event channel's NEV1) is not a weapon packet.
    bytes[0] = 'N'; bytes[1] = 'E'; bytes[2] = 'V'; bytes[3] = '1';
    assert(!nw::Decode(bytes.data(), k, d));

    // Release on the replica's presentation clock, capped hold, stale drop.
    using nw::Release;
    assert(nw::Due(1000, 1000, 10, 5000, true, 4900, 3000) == Release::Wait);    // the replica still shows an older sample
    assert(nw::Due(1100, 1000, 10, 5000, true, 5000, 3000) == Release::Now);     // its clock reached the shot
    assert(nw::Due(1100, 1000, 10, 5000, true, 5100, 3000) == Release::Now);
    assert(nw::Due(1500, 1000, 10, 5000, true, 4000, 3000) == Release::Now);     // held kMaxHoldMs: play anyway
    assert(nw::Due(1000, 1000, 10, 5000, false, 0, 3000) == Release::Now);       // no replica clock
    assert(nw::Due(4000, 1000, 10, 5000, true, 5000, 3000) == Release::Stale);   // too old to present
    assert(nw::Due(1000, 1000, 3001, 5000, false, 0, 3000) == Release::Stale);   // waited on the host
    assert(nw::Due(1000, 1000, 0, 0xFFFFFFF0u, true, 0x10u, 3000) == Release::Now);   // tick wrap

    std::puts("npc weapon wire: shot/states codec, roles, client remap, presentation release PASS");
    return 0;
}
