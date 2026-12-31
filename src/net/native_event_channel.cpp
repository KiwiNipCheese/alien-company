#include "net/native_event_channel.h"

#include "game/character_spawn.h"
#include "game/native_event_relay.h"
#include "game/npc_weapon_relay.h"
#include "net/load_channel.h"
#include "net/native_event_wire.h"
#include "net/npc_weapon_wire.h"
#include "net/player_channel.h"
#include "net/session_timeouts.h"
#include "net/transport.h"

#include <windows.h>
#include <cstdio>

// The session-side half of the native event relay; the game-side half (native
// capture and application) is game/native_event_relay.cpp. Contract:
// native_event_channel.h.

namespace aimp {
namespace {
namespace nw = native_event_wire;
using session_timeouts::kOrderedEventMaxAgeMs;

constexpr uint32_t kAckIntervalMs = 250, kFriendWordMs = 2000;
uint32_t friendWordAt = 0;
NativeEventChannelSnapshot stats;
nw::LoadKey load;
nw::Epoch local, remote;
uint64_t self = 0, peer = 0;
uint32_t lastAckAt = 0, ackedHighest = 0, ackedApplied = 0, ackedSkipped = 0;
bool configured = false;

bool Has(const uint64_t* ids, unsigned count, uint64_t id)
{
    if (!ids) return false;
    for (unsigned i = 0; i < count; ++i) if (ids[i] == id) return true;
    return false;
}

// The admitted load and both player epochs, unchanged since Prepare.
bool Current()
{
    const auto l = LoadChannelRead();
    const auto p = PlayerChannelAdmissionRead();
    return l.enabled && l.gameplayReady && !l.restartRequired && l.host == load.host && l.hostNonce == load.hostNonce &&
           l.clientNonce == load.clientNonce && l.sequence == load.sequence && p.bound && !p.failed && p.host == load.host &&
           p.peer == peer && p.localEpoch == local.session && p.peerEpoch == remote.session && p.generation == local.generation &&
           p.peerGeneration == remote.generation && CharacterSpawnGeneration() == local.generation;
}

bool Prepare(uint64_t host, const uint64_t* admitted, unsigned count)
{
    const auto l = LoadChannelRead();
    const auto p = PlayerChannelAdmissionRead();
    const auto id = SteamTransport::Get().SelfSteamId();
    if (!host || !id || !l.enabled || !l.gameplayReady || l.restartRequired || !p.ready || p.failed || !p.bound ||
        l.host != host || p.host != host || !p.peer || !Has(admitted, count, p.peer)) return false;
    const nw::LoadKey key{host, l.hostNonce, l.clientNonce, l.sequence};
    const nw::Epoch own{p.localEpoch, p.generation}, other{p.peerEpoch, p.peerGeneration};
    if (!key.Valid() || !own.Valid() || !other.Valid()) return false;
    load = key; local = own; remote = other; self = id; peer = p.peer;
    stats.prepared = true;
    stats.host = self == host;
    stats.state = stats.host ? "host_relaying" : "client_applying";
    return true;
}

bool Send(nw::Packet& packet)
{
    packet.load = load; packet.source = local; packet.target = remote; packet.sentMs = GetTickCount();
    uint8_t bytes[nw::MaxBytes];
    const unsigned n = nw::Encode(packet, bytes, sizeof(bytes));
    return n && SteamTransport::Get().Send(peer, bytes, n, P2PSend::Reliable);
}

// Host: every captured event, in capture order, sequence numbers without gaps
// except where a send failed (the client counts those as gaps).
void SendCaptured(uint32_t now)
{
    NativeEventCaptured batch[64];
    for (;;) {
        const unsigned n = NativeEventRelayTake(batch, 64);
        if (!n) return;
        stats.taken += n;
        nw::Packet packet;
        packet.kind = nw::Kind::Events;
        auto flush = [&]() {
            if (!packet.count) return;
            packet.first = stats.nextSequence;
            stats.nextSequence += packet.count;
            if (Send(packet)) { ++stats.packets; stats.sent += packet.count; }
            else stats.sendFailures += packet.count;
            packet.count = 0;
        };
        for (unsigned i = 0; i < n; ++i) {
            const uint32_t age = now - batch[i].capturedAt;
            if (age > kOrderedEventMaxAgeMs) { ++stats.stale; continue; }
            nw::Event& e = packet.events[packet.count++];
            e = batch[i].event;
            e.age = uint16_t(age);
            if (packet.count == nw::MaxEvents) flush();
        }
        flush();
        if (n < 64) return;
    }
}

// Host: NPC weapon shots and drawn states (game/npc_weapon_relay.cpp), on the
// same reliable ordered path as the hits they cause.
void SendWeapons(uint32_t now)
{
    NpcWeaponOut out;
    for (unsigned n = 0; n < 64 && NpcWeaponRelayTake(out); ++n) {
        npc_weapon::Packet packet;
        packet.kind = out.kind;
        packet.load = load; packet.source = local; packet.target = remote; packet.sentMs = now;
        if (out.kind == npc_weapon::Kind::Shot) {
            const uint32_t age = now - out.capturedAt;
            if (age > kOrderedEventMaxAgeMs) { ++stats.stale; continue; }
            packet.shot = out.shot;
            packet.shot.age = uint16_t(age);
        } else {
            packet.states = out.states;
            for (unsigned i = 0; i < out.states; ++i) packet.state[i] = out.state[i];
        }
        uint8_t bytes[npc_weapon::MaxBytes];
        const unsigned size = npc_weapon::Encode(packet, bytes, sizeof(bytes));
        NpcWeaponRelaySent(size && SteamTransport::Get().Send(peer, bytes, size, P2PSend::Reliable), out.kind);
    }
}

// Client: what its own level scripts did to its own player; the host owns that health.
void SendScriptHits()
{
    nw::Packet packet;
    packet.kind = nw::Kind::ScriptHits;
    const unsigned n = NativeEventRelayTakeScriptHits(packet.events, nw::MaxEvents);
    if (!n) return;
    packet.count = uint8_t(n);
    if (!Send(packet)) stats.sendFailures += n;
}

// Client: the NPCs its own thrown fire struck on its screen.
void SendBlastHits()
{
    nw::Packet packet;
    packet.kind = nw::Kind::BlastHits;
    const unsigned n = NativeEventRelayTakeBlastHits(packet.events, nw::MaxEvents);
    if (!n) return;
    packet.count = uint8_t(n);
    if (!Send(packet)) stats.sendFailures += n;
}

// Client: the NPCs its own shots struck on its screen; now and then an empty one, by which the host knows that this friend tells them.
void SendFriendHits(uint32_t now)
{
    if (!NativeEventRelayTellsFriendHits()) return;
    for (;;) {
        nw::Packet packet;
        packet.kind = nw::Kind::FriendHits;
        packet.applied = NativeEventRelayTellsFriendBlows() ? nw::TellsBlows : 0;
        const unsigned n = NativeEventRelayTakeFriendHits(packet.events, nw::MaxEvents);
        if (!n && friendWordAt && now - friendWordAt < kFriendWordMs) return;
        packet.count = uint8_t(n);
        if (!Send(packet)) { stats.sendFailures += n; return; }
        friendWordAt = now ? now : 1;
        if (n < nw::MaxEvents) return;
    }
}

// Client: a receipt when something changed, at most every kAckIntervalMs.
void MaybeAck(uint32_t now)
{
    const NativeEventRelayTotals totals = NativeEventRelayTotalsRead();
    if (stats.highest == ackedHighest && totals.applied == ackedApplied && totals.skipped == ackedSkipped) return;
    if (lastAckAt && now - lastAckAt < kAckIntervalMs) return;
    nw::Packet ack;
    ack.kind = nw::Kind::Ack;
    ack.first = stats.highest; ack.applied = totals.applied; ack.skipped = totals.skipped;
    if (!Send(ack)) return;
    lastAckAt = now ? now : 1;
    ackedHighest = stats.highest; ackedApplied = totals.applied; ackedSkipped = totals.skipped;
    ++stats.acksSent;
}

} // namespace

void NativeEventChannelReset()
{
    if (configured) { NativeEventRelayConfigure(NativeEventRole::None); NpcWeaponRelayConfigure(NpcWeaponRole::None); }
    configured = false;
    stats = NativeEventChannelSnapshot{};
    load = {}; local = {}; remote = {}; self = peer = 0;
    lastAckAt = ackedHighest = ackedApplied = ackedSkipped = friendWordAt = 0;
}

void NativeEventChannelTick(uint64_t host, const uint64_t* admitted, unsigned count, bool gameplayReady)
{
    if (!gameplayReady) { if (stats.prepared || configured) NativeEventChannelReset(); return; }
    if (!stats.prepared && !Prepare(host, admitted, count)) {
        if (configured) { NativeEventRelayConfigure(NativeEventRole::None); NpcWeaponRelayConfigure(NpcWeaponRole::None); configured = false; }
        stats.state = "waiting_for_admission";
        return;
    }
    if (host != load.host || !Has(admitted, count, peer) || !Current()) {
        // The admitted session changed under us; the session's own channels
        // decide what that means. This one just stops and re-arms next time.
        NativeEventChannelReset();
        stats.state = "admission_changed";
        return;
    }
    NativeEventRelayConfigure(stats.host ? NativeEventRole::Host : NativeEventRole::Client);
    NpcWeaponRelayConfigure(stats.host ? NpcWeaponRole::Host : NpcWeaponRole::Client);
    configured = true;
    const uint32_t now = GetTickCount();
    if (stats.host) { SendCaptured(now); SendWeapons(now); }
    else { SendFriendHits(now); SendScriptHits(); SendBlastHits(); MaybeAck(now); }
}

bool NativeEventChannelReceive(uint64_t sender, const uint8_t* data, unsigned size)
{
    if (data && size >= 4 && nw::Get(data, 4) == npc_weapon::Magic) {
        npc_weapon::Packet weapon;
        if (!stats.prepared || stats.host || sender != peer || sender != load.host || !Current() || !npc_weapon::Decode(data, size, weapon) ||
            !(weapon.load == load) || !(weapon.source == remote) || !(weapon.target == local)) {
            ++stats.rejected;
            return true;
        }
        NpcWeaponRelaySubmit(weapon, GetTickCount());
        return true;
    }
    if (!data || size < 4 || nw::Get(data, 4) != nw::Magic) return false;
    nw::Packet packet;
    if (!stats.prepared || sender != peer || !Current() || !nw::Decode(data, size, packet) || !(packet.load == load) ||
        !(packet.source == remote) || !(packet.target == local)) {
        ++stats.rejected;
        return true;
    }
    if (stats.host) {
        if (packet.kind == nw::Kind::ScriptHits) {
            const uint32_t at = GetTickCount();
            for (unsigned i = 0; i < packet.count; ++i) if (!NativeEventRelaySubmitScriptHit(packet.events[i], at)) ++stats.refused;
            return true;
        }
        if (packet.kind == nw::Kind::BlastHits) {
            const uint32_t at = GetTickCount();
            for (unsigned i = 0; i < packet.count; ++i) if (!NativeEventRelaySubmitBlastHit(packet.events[i], at)) ++stats.refused;
            return true;
        }
        if (packet.kind == nw::Kind::FriendHits) {
            const uint32_t at = GetTickCount();
            NativeEventRelayFriendTells(packet.applied == nw::TellsBlows);
            for (unsigned i = 0; i < packet.count; ++i) if (!NativeEventRelaySubmitFriendHit(packet.events[i], at)) ++stats.refused;
            return true;
        }
        if (packet.kind != nw::Kind::Ack) { ++stats.rejected; return true; }
        ++stats.acksReceived;
        if (packet.first > stats.peerAcked) stats.peerAcked = packet.first;
        stats.peerApplied = packet.applied; stats.peerSkipped = packet.skipped;
        return true;
    }
    if (packet.kind != nw::Kind::Events || sender != load.host) { ++stats.rejected; return true; }
    ++stats.received;
    const uint32_t now = GetTickCount();
    for (unsigned i = 0; i < packet.count; ++i) {
        const uint32_t sequence = packet.first + i;
        if (sequence <= stats.highest) { ++stats.duplicates; continue; }
        if (sequence > stats.highest + 1) stats.gaps += sequence - stats.highest - 1;
        stats.highest = sequence;
        if (NativeEventRelaySubmit(packet.events[i], sequence, now)) ++stats.submitted;
        else ++stats.refused;
    }
    return true;
}

NativeEventChannelSnapshot NativeEventChannelRead() { return stats; }

std::string NativeEventChannelJson()
{
    const NativeEventChannelSnapshot s = stats;
    char head[900];
    snprintf(head, sizeof(head),
        "{\"channel\":{\"prepared\":%s,\"host\":%s,\"state\":\"%s\",\"taken\":%u,\"sent\":%u,\"packets\":%u,\"stale\":%u,\"sendFailures\":%u,"
        "\"received\":%u,\"rejected\":%u,\"duplicates\":%u,\"gaps\":%u,\"submitted\":%u,\"refused\":%u,\"acksSent\":%u,\"acksReceived\":%u,"
        "\"nextSequence\":%u,\"highest\":%u,\"peerAcked\":%u,\"peerApplied\":%u,\"peerSkipped\":%u},\"relay\":",
        s.prepared ? "true" : "false", s.host ? "true" : "false", s.state, s.taken, s.sent, s.packets, s.stale, s.sendFailures,
        s.received, s.rejected, s.duplicates, s.gaps, s.submitted, s.refused, s.acksSent, s.acksReceived,
        s.nextSequence, s.highest, s.peerAcked, s.peerApplied, s.peerSkipped);
    return std::string(head) + NativeEventRelayJson() + "}";
}

} // namespace aimp
