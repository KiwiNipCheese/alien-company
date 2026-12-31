#include "net/native_event_wire.h"

#include <cassert>
#include <cstring>
#include <vector>

using namespace aimp::native_event_wire;
namespace ne = aimp::native_event;

namespace {

Event Hit(uint8_t fill)
{
    Event e;
    e.id = 25; e.size = 60; e.age = 33;
    std::memset(e.payload, fill, 60);
    ne::WritePair(e.payload + 8, ne::Pair{0xB360341C, 0x315B6826});
    e.roles[0] = ne::Role::Shared; e.roles[1] = ne::Role::HostPlayer; e.roles[2] = ne::Role::Shared;
    return e;
}

Event Pellets(uint32_t count)
{
    Event e;
    e.id = 26; e.size = uint16_t(ne::kPelletHead + count * ne::kPelletBytes);
    std::memset(e.payload, 0x5A, e.size);
    std::memcpy(e.payload + ne::kPelletCountOffset, &count, 4);
    return e;
}

Packet Base(Kind kind)
{
    Packet p;
    p.kind = kind;
    p.load = {0x1111, 0x2222, 0x3333, 4};
    p.source = {0x5555, 2};
    p.target = {0x6666, 2};
    p.sentMs = 123456;
    return p;
}

void TestRoundTrip()
{
    Packet p = Base(Kind::Events);
    p.first = 7; p.count = 3;
    p.events[0] = Hit(0x11);
    p.events[1] = Pellets(3);
    p.events[2] = Hit(0x22);
    p.events[2].roles[1] = ne::Role::Shared;
    std::vector<uint8_t> bytes(MaxBytes);
    const unsigned n = Encode(p, bytes.data(), unsigned(bytes.size()));
    assert(n == Header + 3 * RecordHeader + 60 + (0x28 + 48) + 60 && n == Size(p));
    Packet q;
    assert(Decode(bytes.data(), n, q));
    assert(q.kind == Kind::Events && q.load == p.load && q.source == p.source && q.target == p.target);
    assert(q.sentMs == 123456 && q.first == 7 && q.count == 3);
    assert(q.events[0].id == 25 && q.events[0].size == 60 && q.events[0].age == 33 && q.events[0].payload[0] == 0x11);
    assert(q.events[0].roles[1] == ne::Role::HostPlayer && q.events[2].roles[1] == ne::Role::Shared);
    assert(q.events[1].id == 26 && q.events[1].size == 0x28 + 48 && q.events[1].payload[0x30] == 0x5A);
    assert(ne::ReadPair(q.events[0].payload + 8) == (ne::Pair{0xB360341C, 0x315B6826}));

    Packet ack = Base(Kind::Ack);
    ack.first = 9; ack.applied = 5; ack.skipped = 4;
    const unsigned m = Encode(ack, bytes.data(), unsigned(bytes.size()));
    assert(m == Header);
    assert(Decode(bytes.data(), m, q) && q.kind == Kind::Ack && q.first == 9 && q.applied == 5 && q.skipped == 4 && !q.count);

    // The largest packet fits the bound.
    Packet full = Base(Kind::Events);
    full.first = 1; full.count = MaxEvents;
    for (unsigned i = 0; i < MaxEvents; ++i) full.events[i] = Pellets(17);
    assert(Encode(full, bytes.data(), unsigned(bytes.size())) == MaxBytes);
    assert(Decode(bytes.data(), MaxBytes, q) && q.count == MaxEvents);
}

Event Script(int16_t amount)
{
    Event e = Hit(0);
    e.roles[0] = e.roles[1] = ne::Role::ClientPlayer;
    e.payload[0x1C] = 1;
    std::memcpy(e.payload + 0x38, &amount, 2);
    return e;
}

void TestHitsOnTheFriend()
{
    std::vector<uint8_t> bytes(MaxBytes);
    Packet q, p = Base(Kind::Events);
    p.first = 1; p.count = 1; p.events[0] = Pellets(1);
    p.events[0].roles[0] = ne::Role::ClientPlayer;                         // an NPC's bullet that struck the friend: shown there
    unsigned n = Encode(p, bytes.data(), unsigned(bytes.size()));
    assert(n && Decode(bytes.data(), n, q) && q.events[0].roles[0] == ne::Role::ClientPlayer);
    p.events[0].roles[1] = ne::Role::ClientPlayer;                         // but never as an ordinary event of a player's own
    assert(!Encode(p, bytes.data(), unsigned(bytes.size())));
    p.events[0] = Event{}; p.events[0].id = 24; p.events[0].size = 36; p.events[0].roles[0] = ne::Role::ClientPlayer;
    assert(!Encode(p, bytes.data(), unsigned(bytes.size())));              // a blow is not relayed

    Packet s = Base(Kind::ScriptHits);
    s.count = 2; s.events[0] = Script(30); s.events[1] = Script(5);
    n = Encode(s, bytes.data(), unsigned(bytes.size()));
    assert(n == Header + 2 * (RecordHeader + 60) && Decode(bytes.data(), n, q) && q.kind == Kind::ScriptHits && q.count == 2);
    assert(ne::HitAmount(25, q.events[0].payload, 60) == 30);
    Packet bad = s; bad.first = 1;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = s; bad.count = 0;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = s; bad.events[1] = Script(0);
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = s; bad.events[1].roles[1] = ne::Role::Shared;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));

    // The friend's own fire on an NPC: a kind of its own, never mixed with the other.
    Event fire = Script(5000);
    fire.roles[0] = ne::Role::Shared; fire.payload[0x1C] = 0; fire.payload[0x1A] = 1; fire.payload[0x18] = 13; fire.payload[0x19] = 0;
    std::memset(fire.payload + 0x20, 0, 12); ne::WritePair(fire.payload + 8, ne::Pair{5, 6});
    Packet b = Base(Kind::BlastHits);
    b.count = 1; b.events[0] = fire;
    n = Encode(b, bytes.data(), unsigned(bytes.size()));
    assert(n == Header + RecordHeader + 60 && Decode(bytes.data(), n, q) && q.kind == Kind::BlastHits && q.events[0].roles[1] == ne::Role::ClientPlayer);
    bad = b; bad.events[0].payload[0x1C] = 1;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = b; bad.events[0].roles[0] = ne::Role::ClientPlayer;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = b; bad.events[0].roles[1] = ne::Role::HostPlayer;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = b; bad.events[0] = Script(30);
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = s; bad.events[0] = fire;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));

    // What the friend's own shot struck; an empty packet only says that this friend tells its hits.
    Event shot; shot.id = 26; shot.size = 0x28 + 16; shot.roles[1] = ne::Role::ClientPlayer;
    ne::WritePair(shot.payload + 8, ne::Pair{ne::kNpcLeaf, 6}); shot.payload[0x18] = 1; shot.payload[ne::kPelletCountOffset] = 1; shot.payload[0x28 + 0xC] = 100;
    Packet f = Base(Kind::FriendHits);
    n = Encode(f, bytes.data(), unsigned(bytes.size()));
    assert(n == Header && Decode(bytes.data(), n, q) && q.kind == Kind::FriendHits && !q.count);
    f.count = 1; f.events[0] = shot;
    n = Encode(f, bytes.data(), unsigned(bytes.size()));
    assert(n == Header + RecordHeader + 0x28 + 16 && Decode(bytes.data(), n, q) && q.count == 1 && ne::HitAmount(26, q.events[0].payload, q.events[0].size) == 100);
    bad = f; bad.events[0].payload[0x18] = 12;                        // no gun and nothing at arm's length
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    f.applied = TellsBlows;                                           // [net] friend_blows: the baton, a swing's start and its impact, a finishing blow
    f.events[0].payload[0x18] = 29; f.count = 4;
    for (unsigned i = 1; i < 4; ++i) {
        Event& e = f.events[i] = Event{};
        e.id = i == 1 ? 21 : i == 2 ? 24 : 20; e.size = i == 2 ? 36 : 20; e.roles[1] = ne::Role::ClientPlayer;
        ne::WritePair(e.payload + 8, ne::Pair{ne::kNpcLeaf, 6});
        if (i == 3) e.payload[0x10] = uint8_t(ne::kFinishWord);
    }
    n = Encode(f, bytes.data(), unsigned(bytes.size()));
    assert(n && Decode(bytes.data(), n, q) && q.applied == TellsBlows && q.count == 4 && q.events[1].id == 21 && q.events[3].payload[0x10] == 9);
    bad = f; bad.events[3].payload[0x10] = uint8_t(ne::kCaughtWord);  // that is the host's to say
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = f; bad.applied = 2;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = f; bad.events[1].roles[1] = ne::Role::HostPlayer;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    f.applied = 0; f.count = 1; f.events[0].payload[0x18] = 1;
    bad = f; bad.events[0].roles[1] = ne::Role::HostPlayer;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = f; bad.events[0].roles[0] = ne::Role::ClientPlayer;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = f; bad.events[0] = fire;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
}

void TestRefusals()
{
    std::vector<uint8_t> bytes(MaxBytes + 64);
    Packet p = Base(Kind::Events);
    p.first = 1; p.count = 1; p.events[0] = Hit(0x11);
    const unsigned n = Encode(p, bytes.data(), unsigned(bytes.size()));
    assert(n);
    Packet q;
    // Truncation, extension, magic, version, reserved byte, kind.
    assert(!Decode(bytes.data(), n - 1, q) && !Decode(bytes.data(), n + 1, q) && !Decode(nullptr, n, q));
    auto mutate = [&](unsigned at, uint8_t value) { auto copy = bytes; copy[at] = value; return Decode(copy.data(), n, q); };
    assert(!mutate(0, 0) && !mutate(4, 2) && !mutate(7, 1) && !mutate(5, 3));
    // The record must stay a relayed id at its exact size with legal roles.
    assert(!mutate(Header, 15));                 // B15 is not relayed
    assert(!mutate(Header, 28));                 // paired actions are not relayed
    assert(!mutate(Header + 1, 2));              // the client's own player as target
    assert(!mutate(Header + 2, 3));              // no such role
    assert(!mutate(Header + 6, 59));             // B25 is 60 bytes
    // Load and epochs must be complete.
    Packet bad = p; bad.load.hostNonce = 0;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = p; bad.target.generation = 0;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = p; bad.first = 0;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = p; bad.count = 0;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = p; bad.applied = 1;                    // receipts travel only in an Ack
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = p; bad.events[0].roles[0] = ne::Role::ClientPlayer;
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad = p; bad.events[0].id = 19; bad.events[0].size = 24; bad.events[0].roles[2] = ne::Role::HostPlayer;  // B19 has no extra pair
    assert(!Encode(bad, bytes.data(), unsigned(bytes.size())));
    bad.events[0].roles[2] = ne::Role::Shared;
    assert(Encode(bad, bytes.data(), unsigned(bytes.size())));
    Packet pel = p; pel.events[0] = Pellets(4); pel.events[0].size -= 1;   // size disagrees with the count
    assert(!Encode(pel, bytes.data(), unsigned(bytes.size())));
    Packet ack = Base(Kind::Ack); ack.count = 1; ack.events[0] = Hit(1);
    assert(!Encode(ack, bytes.data(), unsigned(bytes.size())));
    // Capacity.
    assert(!Encode(p, bytes.data(), n - 1) && Encode(p, bytes.data(), n) == n);
    // An Ack with trailing bytes.
    Packet a = Base(Kind::Ack);
    const unsigned m = Encode(a, bytes.data(), unsigned(bytes.size()));
    assert(m == Header && !Decode(bytes.data(), m + 4, q));
}

} // namespace

int main()
{
    TestRoundTrip();
    TestHitsOnTheFriend();
    TestRefusals();
    return 0;
}
