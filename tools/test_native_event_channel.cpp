#include <windows.h>
#include <algorithm>
DWORD TestEventTick();
#define GetTickCount TestEventTick
#include "../src/net/native_event_channel.cpp"
#undef GetTickCount
#include "world_channel_test_stubs.h"
#include <cstdio>
#include <cstring>
#include <deque>

// The session half of the native event relay against doubles of the game half.
namespace {
namespace nw = aimp::native_event_wire;
namespace ne = aimp::native_event;
std::deque<aimp::NativeEventCaptured> captured;
std::vector<std::pair<uint32_t, uint8_t>> submitted;   // sequence, id
aimp::NativeEventRole role = aimp::NativeEventRole::None;
unsigned configures = 0;
bool refuse = false;
std::deque<nw::Event> scriptOut;
std::vector<nw::Event> scriptIn;
std::deque<nw::Event> blastOut;
std::vector<nw::Event> blastIn;
std::deque<nw::Event> friendOut;
std::vector<nw::Event> friendIn;
bool tellsHits = false;
bool tellsBlows = false;
unsigned friendTells = 0, friendTellsBlows = 0;
aimp::NativeEventRelayTotals totals;

nw::Event Hit(uint8_t fill)
{
    nw::Event e;
    e.id = 25; e.size = 60;
    std::memset(e.payload, fill, 60);
    return e;
}
void Capture(uint8_t fill, uint32_t at) { aimp::NativeEventCaptured c; c.event = Hit(fill); c.capturedAt = at; captured.push_back(c); }
void Begin(uint64_t id, uint32_t now)
{
    world_channel_fixture::endpoint = id; world_channel_fixture::now = now;
    aimp::NativeEventChannelReset();
    captured.clear(); submitted.clear(); world_channel_fixture::packets.clear();
    role = aimp::NativeEventRole::None; configures = 0; refuse = false; totals = {};
    aimp::SteamTransport::Get().Init();
}
void Tick(bool ready = true)
{
    const uint64_t peer = world_channel_fixture::Player().peer;
    aimp::NativeEventChannelTick(1, &peer, 1, ready);
}
nw::Packet Sent(unsigned index)
{
    nw::Packet p;
    const auto& bytes = world_channel_fixture::packets.at(index);
    assert(nw::Decode(bytes.data(), unsigned(bytes.size()), p));
    return p;
}
// What the host sends to the client: its epoch as source, the client's as target.
std::vector<uint8_t> FromHost(uint32_t first, unsigned count, uint64_t clientNonce = 22)
{
    nw::Packet p;
    p.kind = nw::Kind::Events;
    p.load = {1, 11, clientNonce, 3};
    const auto client = world_channel_fixture::Player();   // endpoint 2's view
    p.source = {client.peerEpoch, client.peerGeneration};
    p.target = {client.localEpoch, client.generation};
    p.first = first; p.count = uint8_t(count);
    for (unsigned i = 0; i < count; ++i) p.events[i] = Hit(uint8_t(first + i));
    std::vector<uint8_t> bytes(nw::MaxBytes);
    bytes.resize(nw::Encode(p, bytes.data(), unsigned(bytes.size())));
    assert(!bytes.empty());
    return bytes;
}
} // namespace

DWORD TestEventTick() { return world_channel_fixture::now; }
namespace aimp {
void NativeEventRelayConfigure(NativeEventRole r) { role = r; ++configures; }
unsigned NativeEventRelayTake(NativeEventCaptured* out, unsigned capacity)
{
    unsigned n = 0;
    while (n < capacity && !captured.empty()) { out[n++] = captured.front(); captured.pop_front(); }
    return n;
}
bool NativeEventRelaySubmit(const native_event_wire::Event& e, uint32_t sequence, uint32_t receivedAt)
{
    assert(receivedAt == world_channel_fixture::now);
    if (refuse) return false;
    submitted.push_back({sequence, e.payload[0]});
    return true;
}
NativeEventRelayTotals NativeEventRelayTotalsRead() { return totals; }
unsigned NativeEventRelayTakeScriptHits(native_event_wire::Event* out, unsigned capacity)
{
    unsigned n = 0;
    while (n < capacity && !scriptOut.empty()) { out[n++] = scriptOut.front(); scriptOut.pop_front(); }
    return n;
}
bool NativeEventRelaySubmitScriptHit(const native_event_wire::Event& e, uint32_t receivedAt)
{
    assert(receivedAt == world_channel_fixture::now);
    scriptIn.push_back(e);
    return true;
}
unsigned NativeEventRelayTakeBlastHits(native_event_wire::Event* out, unsigned capacity)
{
    unsigned n = 0;
    while (n < capacity && !blastOut.empty()) { out[n++] = blastOut.front(); blastOut.pop_front(); }
    return n;
}
bool NativeEventRelaySubmitBlastHit(const native_event_wire::Event& e, uint32_t) { blastIn.push_back(e); return true; }
bool NativeEventRelayTellsFriendHits() { return tellsHits; }
unsigned NativeEventRelayTakeFriendHits(native_event_wire::Event* out, unsigned capacity)
{
    unsigned n = 0;
    while (n < capacity && !friendOut.empty()) { out[n++] = friendOut.front(); friendOut.pop_front(); }
    return n;
}
bool NativeEventRelayTellsFriendBlows() { return tellsBlows; }
void NativeEventRelayFriendTells(bool blows) { ++friendTells; friendTellsBlows += blows; }
bool NativeEventRelaySubmitFriendHit(const native_event_wire::Event& e, uint32_t) { friendIn.push_back(e); return true; }
std::string NativeEventRelayJson() { return "{}"; }
}
// The NPC weapon relay's game half (game/npc_weapon_relay.cpp) as doubles.
namespace {
std::deque<aimp::NpcWeaponOut> weaponOut;
std::vector<aimp::npc_weapon::Packet> weaponIn;
aimp::NpcWeaponRole weaponRole = aimp::NpcWeaponRole::None;
unsigned weaponSent = 0, weaponFailed = 0;
aimp::NpcWeaponOut WeaponShot(uint32_t at)
{
    aimp::NpcWeaponOut o;
    o.kind = aimp::npc_weapon::Kind::Shot; o.capturedAt = at;
    o.shot.shooter = {0xB360341C, 0xF9E9A9FB}; o.shot.weapon = {0x6C31580C, 0x12345678}; o.shot.count = 1; o.shot.hostTick = at;
    const uint32_t tag = aimp::npc_weapon::kHitdTag;
    std::memcpy(o.shot.records, &tag, 4);
    return o;
}
}
namespace aimp {
void NpcWeaponRelayConfigure(NpcWeaponRole r) { weaponRole = r; }
bool NpcWeaponRelayTake(NpcWeaponOut& out)
{
    if (weaponOut.empty()) return false;
    out = weaponOut.front(); weaponOut.pop_front();
    return true;
}
void NpcWeaponRelaySent(bool ok, npc_weapon::Kind) { ok ? ++weaponSent : ++weaponFailed; }
bool NpcWeaponRelaySubmit(const npc_weapon::Packet& p, uint32_t) { weaponIn.push_back(p); return true; }
}

int main()
{
    using namespace aimp;
    using namespace world_channel_fixture;

    // Host: captured events go out in order, 12 per packet, numbered from 1.
    Begin(1, 5000);
    Tick();
    assert(NativeEventChannelRead().prepared && NativeEventChannelRead().host && role == NativeEventRole::Host && packets.empty());
    for (unsigned i = 0; i < 13; ++i) Capture(uint8_t(i), now - 10);
    Capture(0xEE, now - session_timeouts::kOrderedEventMaxAgeMs - 1);   // waited too long on the host: dropped
    Tick();
    assert(packets.size() == 2);
    nw::Packet a = Sent(0), b = Sent(1);
    assert(a.kind == nw::Kind::Events && a.first == 1 && a.count == 12 && b.first == 13 && b.count == 1);
    assert(a.events[0].payload[0] == 0 && a.events[11].payload[0] == 11 && b.events[0].payload[0] == 12 && a.events[0].age == 10);
    assert(a.load == (nw::LoadKey{1, 11, 22, 3}) && a.source == (nw::Epoch{101, 31}) && a.target == (nw::Epoch{202, 41}));
    auto s = NativeEventChannelRead();
    assert(s.sent == 13 && s.packets == 2 && s.stale == 1 && s.taken == 14 && s.nextSequence == 14);
    // The client's receipt: only a matching Ack counts on the host.
    nw::Packet ack;
    ack.kind = nw::Kind::Ack; ack.load = {1, 11, 22, 3}; ack.source = {202, 41}; ack.target = {101, 31};
    ack.first = 13; ack.applied = 9; ack.skipped = 4;
    std::vector<uint8_t> bytes(nw::MaxBytes);
    bytes.resize(nw::Encode(ack, bytes.data(), unsigned(bytes.size())));
    assert(NativeEventChannelReceive(2, bytes.data(), unsigned(bytes.size())));
    s = NativeEventChannelRead();
    assert(s.acksReceived == 1 && s.peerAcked == 13 && s.peerApplied == 9 && s.peerSkipped == 4 && !s.rejected);
    assert(NativeEventChannelReceive(3, bytes.data(), unsigned(bytes.size())) && NativeEventChannelRead().rejected == 1);   // not the peer
    // Leaving gameplay stops the relay.
    Tick(false);
    assert(role == NativeEventRole::None && !NativeEventChannelRead().prepared);

    // Client: events are submitted once, in sequence order; duplicates and gaps are counted.
    Begin(2, 9000);
    Tick();
    assert(NativeEventChannelRead().prepared && !NativeEventChannelRead().host && role == NativeEventRole::Client);
    auto first = FromHost(1, 3);
    assert(NativeEventChannelReceive(1, first.data(), unsigned(first.size())));
    assert(submitted.size() == 3 && submitted[0] == std::make_pair(1u, uint8_t(1)) && submitted[2].first == 3);
    assert(NativeEventChannelReceive(1, first.data(), unsigned(first.size())));          // a duplicate
    auto later = FromHost(6, 2);
    assert(NativeEventChannelReceive(1, later.data(), unsigned(later.size())));
    s = NativeEventChannelRead();
    assert(submitted.size() == 5 && submitted[3].first == 6 && s.duplicates == 3 && s.gaps == 2 && s.highest == 7 && s.received == 3);
    refuse = true;
    auto refused = FromHost(8, 1);
    assert(NativeEventChannelReceive(1, refused.data(), unsigned(refused.size())) && NativeEventChannelRead().refused == 1);
    refuse = false;
    // Another load's events, or packets that are not ours, are refused / ignored.
    auto other = FromHost(9, 1, 23);
    assert(NativeEventChannelReceive(1, other.data(), unsigned(other.size())) && NativeEventChannelRead().rejected == 1);
    const uint8_t foreign[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    assert(!NativeEventChannelReceive(1, foreign, sizeof(foreign)));
    // The receipt: sent on change, at most every 250 ms.
    packets.clear();
    totals = {4, 1};
    Tick();
    assert(packets.size() == 1 && Sent(0).kind == nw::Kind::Ack && Sent(0).first == 8 && Sent(0).applied == 4 && Sent(0).skipped == 1);
    totals = {5, 1};
    now += 100; Tick();
    assert(packets.size() == 1);
    now += 150; Tick();
    assert(packets.size() == 2 && Sent(1).applied == 5);
    now += 1000; Tick();
    assert(packets.size() == 2);   // nothing changed

    // Damage a script did to the client's own player goes to the host; the host takes it only from its peer, the client never.
    Begin(2, 9000);
    Tick();
    packets.clear();
    nw::Event burn;
    burn.id = 25; burn.size = 60; burn.roles[0] = burn.roles[1] = ne::Role::ClientPlayer; burn.payload[0x1C] = 1; burn.payload[0x38] = 30;
    scriptOut.push_back(burn); scriptOut.push_back(burn);
    Tick();
    assert(packets.size() == 1 && Sent(0).kind == nw::Kind::ScriptHits && Sent(0).count == 2 && scriptOut.empty());
    const auto burned = packets[0];
    assert(NativeEventChannelReceive(1, burned.data(), unsigned(burned.size())) && scriptIn.empty() && NativeEventChannelRead().rejected == 1);
    Begin(1, 9000);
    Tick();
    assert(NativeEventChannelReceive(3, burned.data(), unsigned(burned.size())) && scriptIn.empty() && NativeEventChannelRead().rejected == 1);
    // The fixture calls each endpoint's own generation 31 and its peer's 41, so one endpoint's bytes never fit the other as they are: the
    // host sees another lifetime of its friend and refuses. With the host's view of the friend, as two real PCs have it, it takes them.
    assert(NativeEventChannelReceive(2, burned.data(), unsigned(burned.size())) && scriptIn.empty() && NativeEventChannelRead().rejected == 2);
    nw::Packet seen;
    assert(nw::Decode(burned.data(), unsigned(burned.size()), seen) && seen.source == (nw::Epoch{202, 31}) && seen.target == (nw::Epoch{101, 41}));
    seen.source = {Player().peerEpoch, Player().peerGeneration}; seen.target = {Player().localEpoch, Player().generation};
    std::vector<uint8_t> asked(nw::MaxBytes);
    asked.resize(nw::Encode(seen, asked.data(), unsigned(asked.size())));
    assert(NativeEventChannelReceive(2, asked.data(), unsigned(asked.size())) && scriptIn.size() == 2 && scriptIn[0].payload[0x38] == 30);
    assert(NativeEventChannelRead().rejected == 2 && !NativeEventChannelRead().refused);

    // What the client's own fire struck on its screen goes the same way, in a packet of its own.
    Begin(2, 9000);
    Tick();
    packets.clear();
    nw::Event fire;
    fire.id = 25; fire.size = 60; fire.roles[1] = ne::Role::ClientPlayer; fire.payload[8] = 5; fire.payload[0x18] = 13; fire.payload[0x38] = 100;
    blastOut.push_back(fire); scriptOut.push_back(burn);
    Tick();
    assert(packets.size() == 2 && Sent(0).kind == nw::Kind::ScriptHits && Sent(1).kind == nw::Kind::BlastHits && Sent(1).count == 1 && blastOut.empty());
    const auto thrown = packets[1];
    assert(NativeEventChannelReceive(1, thrown.data(), unsigned(thrown.size())) && blastIn.empty());        // the client takes none
    Begin(1, 9000);
    Tick();
    assert(nw::Decode(thrown.data(), unsigned(thrown.size()), seen));
    seen.source = {Player().peerEpoch, Player().peerGeneration}; seen.target = {Player().localEpoch, Player().generation};
    asked.assign(nw::MaxBytes, 0);
    asked.resize(nw::Encode(seen, asked.data(), unsigned(asked.size())));
    assert(NativeEventChannelReceive(3, asked.data(), unsigned(asked.size())) && blastIn.empty());
    assert(NativeEventChannelReceive(2, asked.data(), unsigned(asked.size())) && blastIn.size() == 1 && blastIn[0].payload[0x38] == 100 && scriptIn.size() == 2);

    // What the client's own shots struck: an empty word at once and every two seconds, the hits as soon as they are there.
    tellsHits = true;
    Begin(2, 9000);
    Tick();
    assert(packets.size() == 1 && Sent(0).kind == nw::Kind::FriendHits && !Sent(0).count);
    const auto word = packets[0];
    Tick();
    assert(packets.size() == 1);
    nw::Event mine;
    mine.id = 26; mine.size = 0x28 + 16; mine.roles[1] = ne::Role::ClientPlayer; ne::WritePair(mine.payload + 8, ne::Pair{ne::kNpcLeaf, 6});
    mine.payload[0x18] = 1; mine.payload[ne::kPelletCountOffset] = 1; mine.payload[0x28 + 0xC] = 100;
    for (unsigned i = 0; i < nw::MaxEvents + 1; ++i) friendOut.push_back(mine);
    Tick();
    assert(packets.size() == 3 && Sent(1).count == nw::MaxEvents && Sent(2).count == 1 && friendOut.empty());
    const auto struck = packets[2];
    now += 2000;
    tellsBlows = true;                                              // [net] friend_blows: said with every packet
    Tick();
    assert(packets.size() == 4 && !Sent(3).count && Sent(3).applied == nw::TellsBlows && !Sent(2).applied);
    const auto blows = packets[3];
    tellsBlows = false;
    assert(NativeEventChannelReceive(1, struck.data(), unsigned(struck.size())) && friendIn.empty() && !friendTells);      // the client takes none
    Begin(1, 9000);
    Tick();
    for (const auto& bytes : {word, struck, blows}) {
        assert(nw::Decode(bytes.data(), unsigned(bytes.size()), seen));
        seen.source = {Player().peerEpoch, Player().peerGeneration}; seen.target = {Player().localEpoch, Player().generation};
        asked.assign(nw::MaxBytes, 0);
        asked.resize(nw::Encode(seen, asked.data(), unsigned(asked.size())));
        assert(NativeEventChannelReceive(2, asked.data(), unsigned(asked.size())));
    }
    assert(friendTells == 3 && friendTellsBlows == 1 && friendIn.size() == 1 && friendIn[0].payload[0x28 + 0xC] == 100);
    tellsHits = false;

    // NPC weapon shots: the host sends each captured shot (stale ones dropped) as its own NWS1 packet
    // on the same reliable path; the client submits only the admitted host's, of this load and epochs.
    Begin(1, 5000);
    weaponOut.clear(); weaponIn.clear(); weaponSent = weaponFailed = 0;
    Tick();
    assert(weaponRole == NpcWeaponRole::Host);
    packets.clear();
    weaponOut.push_back(WeaponShot(now - 20));
    weaponOut.push_back(WeaponShot(now - session_timeouts::kOrderedEventMaxAgeMs - 1));
    Tick();
    assert(packets.size() == 1 && weaponSent == 1 && weaponOut.empty());
    npc_weapon::Packet shotPacket;
    assert(npc_weapon::Decode(packets[0].data(), unsigned(packets[0].size()), shotPacket));
    assert(shotPacket.kind == npc_weapon::Kind::Shot && shotPacket.shot.age == 20 && shotPacket.shot.count == 1 &&
           shotPacket.load == (nw::LoadKey{1, 11, 22, 3}) && shotPacket.source == (nw::Epoch{101, 31}));
    Tick(false);
    assert(weaponRole == NpcWeaponRole::None);
    Begin(2, 9000);
    Tick();
    assert(weaponRole == NpcWeaponRole::Client);
    {
        const auto client = Player();
        npc_weapon::Packet p = shotPacket;
        p.source = {client.peerEpoch, client.peerGeneration}; p.target = {client.localEpoch, client.generation};
        std::vector<uint8_t> wire(npc_weapon::MaxBytes);
        wire.resize(npc_weapon::Encode(p, wire.data(), unsigned(wire.size())));
        assert(NativeEventChannelReceive(1, wire.data(), unsigned(wire.size())) && weaponIn.size() == 1);
        const auto rejected = NativeEventChannelRead().rejected;
        assert(NativeEventChannelReceive(3, wire.data(), unsigned(wire.size())) && weaponIn.size() == 1 &&
               NativeEventChannelRead().rejected == rejected + 1);   // not the host
        p.load.clientNonce = 23;
        wire.assign(npc_weapon::MaxBytes, 0);
        wire.resize(npc_weapon::Encode(p, wire.data(), unsigned(wire.size())));
        assert(NativeEventChannelReceive(1, wire.data(), unsigned(wire.size())) && weaponIn.size() == 1);   // another load
    }
    std::puts("native event channel: ordered batches, stale drop, receipts, duplicates/gaps, admission binding, NPC weapon shots PASS");
    return 0;
}
