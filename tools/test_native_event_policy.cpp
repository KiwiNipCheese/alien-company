#include "net/native_event_policy.h"
#include "net/native_net_stream.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <vector>

using namespace aimp::native_event;
namespace nn = aimp::native_net;

namespace {

// Retail apply id -> static descriptor, in list order (as the engine numbers them).
const nn::Descriptor* RetailApply(unsigned id)
{
    unsigned at = 0;
    for (int i = int(nn::kDescriptorCount) - 1; i >= 0; --i)
        if (nn::kDescriptors[i].list == nn::Apply) { if (at == id) return &nn::kDescriptors[i]; ++at; }
    return nullptr;
}

void TestPolicyTable()
{
    // Every F2 apply (B14..B31) has exactly one row, in id order.
    assert(kPolicyCount == 18);
    for (unsigned i = 0; i < kPolicyCount; ++i) {
        const Policy& p = kPolicy[i];
        assert(p.id == 14 + i && p.name && p.reason && *p.reason);
        const nn::Descriptor* d = RetailApply(p.id);
        assert(d && d->payload == p.bytes);                       // same sizes as the descriptor table
        assert(p.target == 0 || p.target == 8);
        if (p.bytes == 8) assert(p.target == 0 && p.source == -1);   // B15..B18: target only, at +0
        else assert(p.target == 8 && p.source == 0);
        assert(p.extra == -1 || (p.extra == 16 && (p.id == 25 || p.id == 26)));
    }
    const uint8_t relayed[] = {19, 20, 21, 23, 24, 25, 26};
    unsigned count = 0;
    for (const Policy& p : kPolicy) count += p.rule == Rule::Relay;
    assert(count == sizeof(relayed));
    for (uint8_t id : relayed) assert(Relayed(id));
    for (uint8_t id : {14, 15, 16, 17, 18, 22, 27, 28, 29, 30, 31}) assert(!Relayed(uint8_t(id)) && Find(uint8_t(id)));
    for (uint8_t id : {0, 13, 32, 37, 46, 255}) assert(!Find(uint8_t(id)) && !Relayed(uint8_t(id)));
    assert(nn::VariableSize(*RetailApply(kPelletId)) && kMaxPellets == nn::kMaxPellets && kPelletHead == nn::kPelletHead);
}

void TestPayloadBytes()
{
    uint8_t buffer[kMaxPayload] = {};
    assert(PayloadBytes(25, buffer, 60) == 60 && PayloadBytes(25, nullptr, 0) == 60);
    assert(PayloadBytes(19, buffer, 24) == 24 && PayloadBytes(15, buffer, 8) == 8);
    assert(PayloadBytes(40, buffer, 8) == -1);
    uint32_t count = 5;
    memcpy(buffer + kPelletCountOffset, &count, 4);
    assert(PayloadBytes(26, buffer, sizeof(buffer)) == 0x28 + 80);
    count = 17; memcpy(buffer + kPelletCountOffset, &count, 4);
    assert(PayloadBytes(26, buffer, sizeof(buffer)) == 312);
    count = 18; memcpy(buffer + kPelletCountOffset, &count, 4);
    assert(PayloadBytes(26, buffer, sizeof(buffer)) == -1);
    assert(PayloadBytes(26, buffer, kPelletHead - 1) == -1 && PayloadBytes(26, nullptr, 100) == -1);
}

void TestRoles()
{
    // Measured in the connected host dump: local player id 1, its copy of the client id 10.
    const Pair hostLocal{0xB222F72F, 0x84F4DFF8}, hostCopy{0xB222F72F, 0xA1A0000A}, joe{0xB360341C, 0x315B6826};
    const Players host{hostLocal, hostCopy};
    assert(RoleOnHost(hostLocal, host) == Role::HostPlayer && RoleOnHost(hostCopy, host) == Role::ClientPlayer);
    assert(RoleOnHost(joe, host) == Role::Shared && RoleOnHost(Pair{}, host) == Role::Shared);
    assert(RoleOnHost(hostLocal, Players{}) == Role::Shared);

    // The client loaded the same authored player; its copy of the host has its own synthetic pair.
    const Pair clientCopy{0xB222F72F, 0xA1A0000B};
    const Players client{hostLocal, clientCopy};
    Pair out;
    assert(PairOnClient(Role::HostPlayer, hostLocal, client, out) && out == clientCopy);
    assert(PairOnClient(Role::ClientPlayer, hostCopy, client, out) && out == hostLocal);
    assert(PairOnClient(Role::Shared, joe, client, out) && out == joe);
    assert(!PairOnClient(Role::Shared, Pair{}, client, out));
    assert(!PairOnClient(Role::HostPlayer, hostLocal, Players{hostLocal, Pair{}}, out));
    assert(!PairOnClient(Role(7), joe, client, out));

    uint8_t bytes[8];
    WritePair(bytes, joe);
    // Payload byte order: the dump's event log shows Joe 3 as 1c3460b3 26685b31.
    assert(bytes[0] == 0x1C && bytes[1] == 0x34 && bytes[2] == 0x60 && bytes[3] == 0xB3 && bytes[4] == 0x26 && bytes[7] == 0x31);
    assert(ReadPair(bytes) == joe && ReadPair(bytes) != hostLocal);
    assert(!strcmp(RoleName(Role::HostPlayer), "host_player") && !strcmp(RoleName(Role::Shared), "shared"));
}

void TestHostDecision()
{
    Role role = Role::ClientPlayer;
    HostTarget t;
    assert(DecideOnHost(t, role) == HostVerdict::Unregistered && role == Role::Shared);
    t.registered = true;
    assert(DecideOnHost(t, role) == HostVerdict::PairedAction);
    t.character = true;
    assert(DecideOnHost(t, role) == HostVerdict::Relay && role == Role::Shared);       // an NPC
    HostTarget local = t; local.player = local.hostLocal = true;
    assert(DecideOnHost(local, role) == HostVerdict::Relay && role == Role::HostPlayer);
    HostTarget copy = t; copy.player = copy.hostCopy = true;
    assert(DecideOnHost(copy, role) == HostVerdict::ClientOwned);
    // A shot or blast that struck the friend is shown on its own player; nothing else about the copy leaves the host.
    assert(DecideOnHost(copy, role, true) == HostVerdict::Relay && role == Role::ClientPlayer);
    assert(DecideOnHost(local, role, true) == HostVerdict::Relay && role == Role::HostPlayer);
    for (unsigned id = 0; id < 40; ++id) assert(HitShown(uint8_t(id)) == (id == 25 || id == 26));
    HostTarget other = t; other.player = true;
    assert(DecideOnHost(other, role) == HostVerdict::UnknownPlayer);
    for (unsigned v = 0; v < unsigned(HostVerdict::Count); ++v) assert(strcmp(HostVerdictName(HostVerdict(v)), "?"));
}

void TestClientDecision()
{
    ClientTarget t;
    assert(DecideOnClient(Role::Shared, Role::Shared, t) == ClientVerdict::RoleUnmapped);
    t.mapped = true;
    assert(DecideOnClient(Role::Shared, Role::Shared, t) == ClientVerdict::Unregistered);
    t.registered = true;
    assert(DecideOnClient(Role::Shared, Role::Shared, t) == ClientVerdict::PairedAction);
    t.character = true;
    assert(DecideOnClient(Role::Shared, Role::Shared, t) == ClientVerdict::BodyMismatch);
    t.bodyMatches = true;
    assert(DecideOnClient(Role::Shared, Role::Shared, t) == ClientVerdict::LocallyOwned);   // an owned replica takes damage: never
    t.passive = true;
    assert(DecideOnClient(Role::Shared, Role::Shared, t) == ClientVerdict::Apply);          // a held Joe replica
    ClientTarget paired = t; paired.paired = true;
    assert(DecideOnClient(Role::Shared, Role::Shared, paired) == ClientVerdict::Paired);
    ClientTarget player = t; player.player = true;
    assert(DecideOnClient(Role::Shared, Role::Shared, player) == ClientVerdict::PlayerAsShared);
    assert(DecideOnClient(Role::HostPlayer, Role::Shared, player) == ClientVerdict::CopyExpected);
    player.isCopy = true;
    assert(DecideOnClient(Role::HostPlayer, Role::Shared, player) == ClientVerdict::Apply);
    player.ownershipWindow = true;
    assert(DecideOnClient(Role::HostPlayer, Role::Shared, player) == ClientVerdict::OwnershipWindow);
    ClientTarget own = t; own.player = true;
    assert(DecideOnClient(Role::ClientPlayer, Role::Shared, own) == ClientVerdict::LocallyOwned);
    ClientTarget mine = own; mine.passive = false; mine.isLocal = true;
    assert(DecideOnClient(Role::ClientPlayer, Role::Shared, mine) == ClientVerdict::LocallyOwned);          // melee, or the switch is off
    assert(DecideOnClient(Role::ClientPlayer, Role::Shared, mine, true) == ClientVerdict::Apply);
    assert(DecideOnClient(Role::ClientPlayer, Role::ClientPlayer, mine, true) == ClientVerdict::OwnAttack); // its own blast was shown when it went off
    assert(DecideOnClient(Role::Shared, Role::Shared, mine, true) == ClientVerdict::LocallyOwned);
    ClientTarget held = mine; held.paired = true;
    assert(DecideOnClient(Role::ClientPlayer, Role::Shared, held, true) == ClientVerdict::Paired);
    ClientTarget dead = mine; dead.isLocal = false;
    assert(DecideOnClient(Role::ClientPlayer, Role::Shared, dead, true) == ClientVerdict::LocallyOwned);
    // Who presents a player's attack: the host player's attack is applied from the host,
    // the client's own attack was presented by the client engine when it happened.
    assert(DecideOnClient(Role::Shared, Role::HostPlayer, t) == ClientVerdict::Apply);
    assert(DecideOnClient(Role::Shared, Role::ClientPlayer, t) == ClientVerdict::OwnAttack);
    assert(DecideOnClient(Role::Shared, Role::ClientPlayer, ClientTarget{}) == ClientVerdict::OwnAttack);
    assert(!strcmp(ClientVerdictName(ClientVerdict::OwnAttack), "own_attack_presented_locally"));
    for (unsigned v = 0; v < unsigned(ClientVerdict::Count); ++v) assert(strcmp(ClientVerdictName(ClientVerdict(v)), "?"));
}

// Retail request id -> static descriptor, in list order.
const nn::Descriptor* RetailRequest(unsigned id)
{
    unsigned at = 0;
    for (int i = int(nn::kDescriptorCount) - 1; i >= 0; --i)
        if (nn::kDescriptors[i].list == nn::Request) { if (at == id) return &nn::kDescriptors[i]; ++at; }
    return nullptr;
}

void TestLocalRequestSuppression()
{
    // The request counterparts of the hit applies: A21..A24 relay to B23..B26.
    for (unsigned id = 21; id <= 24; ++id) {
        const nn::Descriptor* a = RetailRequest(id);
        const int b = nn::FindDescriptor(a->pair);
        assert(a && b >= 0 && nn::kDescriptors[b].rva == RetailApply(id + 2)->rva);
    }
    const Pair local{0xB222F72F, 0x84F4DFF8}, copy{0xB222F72F, 0xA1A0000A}, joe{0xB360341C, 0x315B6826};
    const Players client{local, copy};
    uint8_t payload[60] = {};
    WritePair(payload, copy);
    WritePair(payload + 8, joe);
    for (uint8_t id = 21; id <= 24; ++id) assert(SuppressedLocalRequest(id, payload, 60, client));
    assert(!SuppressedLocalRequest(20, payload, 60, client) && !SuppressedLocalRequest(25, payload, 60, client));
    assert(!SuppressedLocalRequest(24, payload, 7, client) && !SuppressedLocalRequest(24, nullptr, 60, client));
    assert(!SuppressedLocalRequest(24, payload, 60, Players{local, Pair{}}));   // no copy yet: nothing is the copy's
    WritePair(payload, local);                                                // the client's own shot: kept
    assert(!SuppressedLocalRequest(24, payload, 60, client));
    WritePair(payload, joe);                                                  // an NPC's attack: kept
    assert(!SuppressedLocalRequest(22, payload, 36, client));
}

std::vector<uint32_t> RequestTable()
{
    std::vector<uint32_t> table;
    for (int i = int(nn::kDescriptorCount) - 1; i >= 0; --i)
        if (nn::kDescriptors[i].list == nn::Request) table.push_back(0x00760000 + nn::kDescriptors[i].rva + 4);
    return table;
}
void PutRecord(std::vector<uint8_t>& out, uint16_t id, const std::vector<uint8_t>& payload)
{
    out.push_back(uint8_t(id)); out.push_back(uint8_t(id >> 8));
    out.insert(out.end(), payload.begin(), payload.end());
}

void TestFilterBuffer()
{
    const auto table = RequestTable();
    const nn::IdMap map = nn::BuildIdMap(nn::Request, table.data(), unsigned(table.size()), 0x00760000);
    assert(map.ready);
    const Pair local{0xB222F72F, 0x84F4DFF8}, copy{0xB222F72F, 0xA1A0000A};
    const Players client{local, copy};
    auto pellets = [](const Pair& source, uint32_t count, uint8_t fill) {
        std::vector<uint8_t> p(kPelletHead + count * kPelletBytes, fill);
        WritePair(p.data(), source);
        memcpy(p.data() + kPelletCountOffset, &count, 4);
        return p;
    };
    std::vector<uint8_t> melee(36, 0x22);
    WritePair(melee.data(), copy);
    std::vector<uint8_t> buffer;
    PutRecord(buffer, 34, std::vector<uint8_t>(16, 0x11));     // a weapon give: kept
    PutRecord(buffer, 24, pellets(copy, 2, 0x33));             // the copy's shot: dropped
    PutRecord(buffer, 24, pellets(local, 1, 0x44));            // the client's own shot: kept
    PutRecord(buffer, 22, melee);                              // the copy's melee: dropped
    const auto original = buffer;
    std::vector<uint8_t> scratch(4096);
    auto drop = [&](uint16_t id, const uint8_t* payload, uint32_t bytes) {
        const nn::Descriptor* d = map.Find(id);
        int retail = -1, at = 0;
        for (int i = int(nn::kDescriptorCount) - 1; i >= 0 && retail < 0; --i)
            if (nn::kDescriptors[i].list == nn::Request) { if (&nn::kDescriptors[i] == d) retail = at; ++at; }
        return retail >= 0 && SuppressedLocalRequest(uint8_t(retail), payload, bytes, client);
    };
    auto parse = [](const uint8_t* data, uint32_t size, const nn::IdMap& m, auto&& fn) { return nn::Parse(data, size, m, fn); };
    FilterResult r = FilterBuffer(buffer.data(), uint32_t(buffer.size()), map, parse, scratch.data(), uint32_t(scratch.size()), drop);
    assert(r.parsed && r.kept == 2 && r.dropped == 2 && r.size == 2 + 16 + 2 + kPelletHead + 16);
    std::vector<uint8_t> left(buffer.begin(), buffer.begin() + r.size);
    std::vector<std::pair<uint16_t, uint8_t>> seen;
    const auto again = nn::Parse(left.data(), uint32_t(left.size()), map, [&](uint16_t id, const uint8_t* p, uint32_t) { seen.push_back({id, p[8]}); });
    assert(!again.error && seen.size() == 2 && seen[0].first == 34 && seen[1].first == 24 && seen[1].second == 0x44);
    // Nothing to drop: untouched. Unparseable or too large for the scratch: untouched.
    std::vector<uint8_t> clean;
    PutRecord(clean, 34, std::vector<uint8_t>(16, 0x11));
    r = FilterBuffer(clean.data(), uint32_t(clean.size()), map, parse, scratch.data(), uint32_t(scratch.size()), drop);
    assert(r.parsed && !r.dropped && r.size == clean.size());
    auto broken = original;
    broken.push_back(0x2C); broken.push_back(0x00);           // id 44: not a request id
    r = FilterBuffer(broken.data(), uint32_t(broken.size()), map, parse, scratch.data(), uint32_t(scratch.size()), drop);
    assert(!r.parsed && !r.dropped && r.size == broken.size() && std::equal(original.begin(), original.end(), broken.begin()));
    auto big = original;
    r = FilterBuffer(big.data(), uint32_t(big.size()), map, parse, scratch.data(), 8, drop);
    assert(!r.parsed && r.size == big.size() && big == original);
}

void TestDotGuard()
{
    uint8_t before[kDotBytes] = {}, after[kDotBytes] = {};
    assert(!DotArmedByApply(before, after));
    after[0] = 1;
    assert(DotArmedByApply(before, after));
    before[0] = 1;   // already burning before the replay (host lane state): leave it
    assert(!DotArmedByApply(before, after));
    assert(kDotOffset == 0x320 + 0x34);
}

// The friend's own fire on an NPC of its screen: asked of the host, and each blast strikes once.
void TestBlastHits()
{
    const Pair own{1, 2}, copy{3, 4}, alien{5, 6}, other{7, 8};
    const Players mine{own, copy};
    uint8_t p[60] = {};
    WritePair(p, own); WritePair(p + 8, alien);
    const uint16_t ammo = 13; const int16_t worth = 5000; const float at[3] = {-3.8f, 17.8f, -22.2f};
    memcpy(p + 0x18, &ammo, 2); p[0x1A] = 2; memcpy(p + 0x20, at, 12); memcpy(p + 0x38, &worth, 2);
    assert(BlastHit(25, p, 60, mine));
    assert(!ScriptHit(25, p, 60, own));
    assert(!BlastHit(26, p, 60, mine) && !BlastHit(25, p, 59, mine) && !BlastHit(25, nullptr, 60, mine) && !BlastHit(25, p, 60, Players{}));
    auto with = [&](auto change) { uint8_t q[60]; memcpy(q, p, 60); change(q); return BlastHit(25, q, 60, mine); };
    assert(!with([&](uint8_t* q) { q[0x1C] = 1; }));                       // a script's
    assert(!with([&](uint8_t* q) { WritePair(q, copy); }));                // the host's throw, seen here
    assert(!with([&](uint8_t* q) { WritePair(q + 8, own); }));             // itself: its health is the host's already
    assert(!with([&](uint8_t* q) { WritePair(q + 8, copy); }));            // the other player: no friendly fire by this way
    assert(!with([&](uint8_t* q) { WritePair(q + 8, Pair{}); }));
    assert(!with([&](uint8_t* q) { const uint16_t bad = 45; memcpy(q + 0x18, &bad, 2); }));
    assert(!with([&](uint8_t* q) { q[0x1A] = 0xFF; }) && !with([&](uint8_t* q) { q[0x1A] = 8; }));
    assert(!with([&](uint8_t* q) { const int16_t none = 0; memcpy(q + 0x38, &none, 2); }));
    // EMP, flashbang and smoke are worth nothing and are told all the same; nothing else is.
    for (uint16_t kind = 0; kind < kAmmoKinds; ++kind)
        assert(with([&](uint8_t* q) { const int16_t none = 0; memcpy(q + 0x38, &none, 2); memcpy(q + 0x18, &kind, 2); }) ==
               (kind == 20 || kind == 21 || kind == 23 || kind == 24 || kind == 30 || kind == 31 || kind == 36 || kind == 37));
    assert(BlastReachM(13) == 11.f && BlastReachM(24) == 11.f && BlastReachM(21) > 15.f && BlastReachM(23) > 20.f && BlastReachM(37) > 20.f);
    assert(!with([&](uint8_t* q) { const uint32_t nan = 0x7FC00000; memcpy(q + 0x24, &nan, 4); }));

    BlastLedger l;
    assert(l.First(alien, 13, true, 1000) && !l.First(alien, 13, false, 1200));   // the friend's word first, then the copy's fire: once
    assert(l.First(alien, 13, false, 5000) && !l.First(alien, 13, true, 5100));   // the other way round
    assert(l.First(alien, 13, true, 9000));                                       // the next throw is a new one
    assert(l.First(other, 13, false, 9100) && l.First(alien, 14, false, 9100));   // another NPC, another item
    assert(l.First(alien, 13, false, 9000 + BlastLedger::kWindowMs + 1));         // long after: a blast of its own
    BlastLedger flash;                                                            // one flash, twenty of them, on both machines: each of them once
    for (uint32_t i = 1; i <= 20; ++i) assert(flash.First(Pair{kNpcLeaf, i}, 23, false, 1000 + i));
    for (uint32_t i = 1; i <= 20; ++i) assert(!flash.First(Pair{kNpcLeaf, i}, 23, true, 1200 + i));
    BlastLedger shot;                                                             // a shot at a Joe that holds the other player: by the copy, then the friend's word
    assert(shot.First(other, 0, false, 1000) && shot.Spent(other, 0, true, 1040) && !shot.Spent(other, 0, true, 1050));
    assert(shot.First(other, 0, false, 2000) && !shot.Spent(other, 0, true, 2000 + BlastLedger::kSameShotMs + 1) && !shot.Spent(alien, 0, true, 2010) && !shot.Spent(other, 27, true, 2010));
    BlastLedger two;                                                              // two throws before the copy's first is through
    assert(two.First(alien, 13, true, 0xFFFFFF00u) && two.First(alien, 13, true, 100) && !two.First(alien, 13, false, 200) && !two.First(alien, 13, false, 1500) && two.First(alien, 13, false, 1600));
}

// What the friend's own shots strike on its screen: told to the host, which drops the same of its copy.
void TestFriendHits()
{
    const Pair own{0xB222F72F, 0xF7523918}, copy{0xB222F72F, 0xA1A0000D}, person{kNpcLeaf, 7}, prop{0x12345678, 9};
    const Players mine{own, copy};
    auto pellets = [&](const Pair& from, const Pair& at, uint16_t ammo, int16_t worth) {
        std::vector<uint8_t> p(0x28 + 2 * 16, 0);
        const uint32_t count = 2;
        WritePair(p.data(), from); WritePair(p.data() + 8, at);
        memcpy(p.data() + 0x18, &ammo, 2); memcpy(p.data() + kPelletCountOffset, &count, 4);
        memcpy(p.data() + 0x28 + 0xC, &worth, 2);
        return p;
    };
    const Struck human{true, true, false}, joe{true, false, false}, alien{true, false, true}, thing{};
    auto told = [&](const std::vector<uint8_t>& p, Struck at = {true, true, false}, bool blows = false) { return FriendHit(26, p.data(), uint32_t(p.size()), mine, at, blows); };
    for (uint16_t gun : {0, 1, 25, 4, 5, 9, 27, 6}) for (bool blows : {false, true})
        assert(told(pellets(own, person, gun, 535), human, blows) && told(pellets(own, person, gun, 535), joe, blows) && told(pellets(own, person, gun, 0), alien, blows));
    for (uint16_t near : {22, 26, 29}) {                                                                 // jack and baton: with friend_blows, not at the Alien
        assert(!told(pellets(own, person, near, 1)) && !told(pellets(own, person, near, 1), joe) && !told(pellets(own, person, near, 1), alien, true));
        assert(told(pellets(own, person, near, 0), human, true) && told(pellets(own, person, near, 1), joe, true));
    }
    assert(!told(pellets(own, person, 12, 535), human, true) && !told(pellets(own, prop, 1, 535), thing, true));      // no gun; a thing of the level
    assert(!told(pellets(copy, person, 1, 535)) && !told(pellets(own, copy, 1, 535)) && !told(pellets(own, own, 1, 535)) && !told(pellets(own, Pair{}, 1, 535)));
    auto p = pellets(own, person, 1, 535);
    assert(!FriendHit(26, p.data(), uint32_t(p.size()) - 1, mine, human, true) && !FriendHit(26, nullptr, 72, mine, human, true) && !FriendHit(26, p.data(), uint32_t(p.size()), Players{}, human, true));
    uint8_t blow[36] = {};
    WritePair(blow, own); WritePair(blow + 8, person);
    assert(FriendHit(24, blow, 36, mine, human, false) && !FriendHit(24, blow, 36, mine, joe, false));   // a person; a Joe with friend_blows only
    assert(FriendHit(24, blow, 36, mine, human, true) && FriendHit(24, blow, 36, mine, joe, true) && !FriendHit(24, blow, 36, mine, alien, true));
    assert(!FriendHit(23, blow, 36, mine, human, true) && !FriendHit(24, blow, 35, mine, human, true));
    // The start of a swing, and of a finishing blow; not the word that a Joe has caught one.
    uint8_t start[20] = {};
    WritePair(start, own); WritePair(start + 8, person);
    assert(FriendHit(21, start, 20, mine, joe, true) && FriendHit(21, start, 20, mine, human, true) && !FriendHit(21, start, 20, mine, joe, false) && !FriendHit(21, start, 20, mine, alien, true));
    assert(!FriendHit(20, start, 20, mine, joe, true));
    start[0x10] = uint8_t(kFinishWord); assert(FriendHit(20, start, 20, mine, joe, true) && SwingShape(20, start, 20) && !SwingShape(20, start, 19));
    start[0x10] = uint8_t(kCaughtWord); assert(!FriendHit(20, start, 20, mine, joe, true) && LogicWord(start, 20) == kCaughtWord);

    // The host: the same hits of the copy are dropped, everything else stays.
    auto dropped = [&](const std::vector<uint8_t>& q, Struck at = {true, false, false}, bool blows = false) { return CopyHitYields(24, q.data(), uint32_t(q.size()), mine, at, blows); };
    assert(dropped(pellets(copy, person, 1, 535)) && dropped(pellets(copy, person, 1, 0)) && dropped(pellets(copy, person, 27, 0), alien));
    assert(!dropped(pellets(own, person, 1, 535)) && !dropped(pellets(copy, prop, 1, 535), thing, true) && !dropped(pellets(copy, person, 29, 1)) && !dropped(pellets(copy, own, 1, 535)));
    assert(dropped(pellets(copy, person, 29, 1), joe, true) && dropped(pellets(copy, person, 29, 1), human, true) && !dropped(pellets(copy, person, 29, 1), alien, true));
    WritePair(blow, copy);
    assert(CopyHitYields(22, blow, 36, mine, human, false) && !CopyHitYields(22, blow, 36, mine, joe, false) && !CopyHitYields(21, blow, 36, mine, human, true));
    assert(CopyHitYields(22, blow, 36, mine, joe, true) && !CopyHitYields(22, blow, 36, mine, alien, true));
    assert(!CopyHitYields(22, blow, 36, Players{own, Pair{}}, human, true) && !CopyHitYields(24, nullptr, 36, mine, human, true));
    WritePair(start, copy);
    assert(CopyHitYields(19, start, 20, mine, joe, true) && !CopyHitYields(19, start, 20, mine, joe, false) && !CopyHitYields(18, start, 20, mine, joe, true));    // its finishing blow stays

    // Whatever is told is dropped of the copy and the other way round: no hit counts twice, none is lost between the two.
    for (int who = 0; who < 3; ++who) for (bool blows : {false, true}) for (uint16_t ammo = 0; ammo < kAmmoKinds; ++ammo) {
        const Struck at = who == 0 ? human : who == 1 ? joe : alien;
        assert(told(pellets(own, person, ammo, 0), at, blows) == dropped(pellets(copy, person, ammo, 0), at, blows));
        WritePair(blow, own); const bool mineTold = FriendHit(24, blow, 36, mine, at, blows);
        WritePair(blow, copy); assert(mineTold == CopyHitYields(22, blow, 36, mine, at, blows));
    }
}

// One swing of the friend: its start, the Joe's answer, its impact.
void TestSwings()
{
    using L = SwingLedger;
    const Pair joe{kNpcLeaf, 1}, other{kNpcLeaf, 2};
    Pair out;
    { L l; l.Begin(joe, false, 1000); assert(l.Land(joe, 1550) == L::Impact::Strike && l.Land(joe, 1560) == L::Impact::Twice); }                  // once
    { L l; l.Begin(joe, false, 1000); l.Catch(); assert(l.Land(joe, 1550) == L::Impact::Caught);                                                   // caught: never
      l.Begin(joe, false, 2000); assert(l.Land(joe, 2550) == L::Impact::Strike); }                                                                  // the next one lands
    { L l; l.Begin(joe, false, 1000); l.Catch(); l.Begin(joe, false, 1900); assert(l.Land(joe, 2450) == L::Impact::Strike); }                      // its friend heard in time: no impact
    { L l; l.Begin(joe, false, 1000); l.Catch(); assert(l.Land(other, 1550) == L::Impact::Strike); }                                               // somebody else was struck
    { L l; assert(l.Land(joe, 100) == L::Impact::Strike && l.Land(joe, 800) == L::Impact::Strike); }                                               // from behind: no start is told
    { L l; l.Begin(joe, false, 1000); assert(l.Land(joe, 9000) == L::Impact::Strike && l.Land(other, 9001) == L::Impact::Strike); }                // a standstill between the two
    // Every swing in a row counts once, across the wrap of the clock.
    { L l; uint32_t t = 0xFFFFF000u; unsigned struck = 0, caught = 0;
      for (int i = 0; i < 40; ++i, t += 900) { l.Begin(joe, false, t); if (i % 4 == 3) l.Catch(); const auto r = l.Land(joe, t + 550); struck += r == L::Impact::Strike; caught += r == L::Impact::Caught; }
      assert(struck == 30 && caught == 10); }
    // The copy's swing: a picture at the told one, once for each word.
    { L l; assert(l.CopySwing(500) == L::Copy::Own); l.Begin(joe, false, 1000); assert(l.CopySwing(1040) == L::Copy::Told && l.CopySwing(1500) == L::Copy::Own); }
    { L l; l.Begin(joe, false, 1000); l.Catch(); assert(l.CopySwing(1040) == L::Copy::Nobody); }
    { L l; assert(l.CopySwing(980) == L::Copy::Own); l.Begin(joe, false, 1000); assert(l.CopySwing(1900) == L::Copy::Own); }                       // it was a little early
    { L l; l.Begin(joe, false, 1000); assert(l.CopySwing(1000 + L::kCopyMs + 1) == L::Copy::Own); }
    // A finishing blow: the copy's own, before or after the word, or an ordinary one in its place, once.
    { L l; l.Begin(joe, true, 1000); assert(!l.FinishDue(1399, out) && l.FinishDue(1400, out) && out == joe && !l.FinishDue(1500, out) && l.Land(joe, 1400) == L::Impact::Strike); }
    { L l; l.Begin(joe, true, 1000); assert(l.CopySwing(1030) == L::Copy::Told); l.CopyFinishes(joe, 1040); assert(!l.FinishDue(5000, out)); }
    { L l; l.CopyFinishes(joe, 900); l.Begin(joe, true, 1000); assert(!l.FinishDue(5000, out)); }
    { L l; l.CopyFinishes(other, 900); l.Begin(joe, true, 1000); assert(l.FinishDue(5000, out) && out == joe); }
    // The struck one holds back until the swing is over, not longer.
    { L l; l.Begin(joe, false, 1000); l.Notice(1000); assert(!l.NoticeOver(1500, out)); l.Land(joe, 1550); assert(!l.NoticeOver(1800, out) && l.NoticeOver(1900, out) && out == joe && !l.NoticeOver(3000, out)); }
    { L l; l.Begin(joe, false, 1000); l.Notice(1000); assert(l.NoticeOver(2200, out) && !l.NoticeOver(2300, out)); }
    { L l; l.Begin(joe, false, 1000); l.Notice(1000); assert(l.NoticeOver(1100, out, true) && out == joe && !l.NoticeOver(1100, out, true)); }
}

void TestScriptHits()
{
    const Pair own{0xB222F72F, 0x2E4BC649}, joe{0xB360341C, 0x315B6826};
    uint8_t p[kMaxPayload] = {};
    WritePair(p, own); WritePair(p + 8, own);
    const uint16_t ammo = 18; const int16_t amount = 30;
    memcpy(p + 0x18, &ammo, 2); memcpy(p + 0x38, &amount, 2);
    assert(HitAmount(25, p, 60) == 30 && !HitAmount(25, p, 59) && !HitAmount(25, nullptr, 60));
    assert(!ScriptHit(25, p, 60, own));                      // a blast (+1C = 0): both machines have it already
    p[0x1C] = 1;
    assert(ScriptHit(25, p, 60, own) && !ScriptHit(25, p, 60, joe) && !ScriptHit(25, p, 60, Pair{}) && !ScriptHit(24, p, 36, own));
    WritePair(p, joe);
    assert(!ScriptHit(25, p, 60, own));                      // somebody did it
    WritePair(p, own);
    assert(HitKey(25, p, 60) == (Pair{19, 30}));
    const int16_t heal = -5; memcpy(p + 0x38, &heal, 2);
    assert(!ScriptHit(25, p, 60, own));
    uint8_t q[kMaxPayload] = {};
    WritePair(q, own); WritePair(q + 8, own);
    const uint32_t count = 2; memcpy(q + kPelletCountOffset, &count, 4);
    memcpy(q + 0x28 + 0xC, &amount, 2); memcpy(q + 0x38 + 0xC, &amount, 2);
    assert(HitAmount(26, q, 0x28 + 32) == 60 && ScriptHit(26, q, 0x28 + 32, own));
}

void TestRecent()
{
    Recent<4> recent;
    const Pair a{1, 2}, b{3, 4};
    assert(!recent.Near(25, a, 1000, 500));
    recent.Add(25, a, 1000);
    assert(recent.Near(25, a, 1400, 500) && recent.Near(25, a, 700, 500) && !recent.Near(25, a, 1600, 500));
    assert(!recent.Near(24, a, 1000, 500) && !recent.Near(25, b, 1000, 500));
    for (uint32_t i = 0; i < 4; ++i) recent.Add(23, b, 2000 + i);   // the ring forgets the oldest
    assert(!recent.Near(25, a, 1000, 500) && recent.Near(23, b, 2003, 0));
}

} // namespace

int main()
{
    TestPolicyTable();
    TestPayloadBytes();
    TestRoles();
    TestHostDecision();
    TestClientDecision();
    TestLocalRequestSuppression();
    TestFilterBuffer();
    TestDotGuard();
    TestScriptHits();
    TestBlastHits();
    TestFriendHits();
    TestSwings();
    TestRecent();
    return 0;
}
