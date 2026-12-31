#pragma once
#include "net/link_profile.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aimp {

// ---------------------------------------------------------------------------
// Reliable UDP link: the transport behind [net] transport = udp.
//
// Lets two game instances on one PC (or a LAN) run the whole multiplayer path
// without Steam P2P. Self-contained -- no game, Config or log singletons -- so
// a test can drive two links in one process with an injected clock and a
// datagram filter that drops, duplicates and reorders.
//
// Identity. A peer IS its IPv4 endpoint. UdpPeerIdFromEndpoint() packs
// ip:port injectively under the 16-bit tag 0xA1F0, whose top byte is not a
// valid Steam universe: a synthetic ID can never equal a real SteamID64, two
// endpoints can never share an ID, and both sides derive the same ID from the
// same "ip:port" without exchanging anything.
//
// Delivery mirrors ISteamNetworking's two send classes:
//   reliable   ordered, exactly once. Messages up to 1 MiB (Steam's reliable
//              limit) are cut into 1200-byte fragments, each with its own
//              sequence number; cumulative + 256-bit selective acks; RFC 6298
//              retransmission timeout with exponential backoff; a send window
//              of 256 fragments so the receiver always has room.
//   unreliable one datagram, sent at once or dropped; at most 1400 bytes.
//
// Handshake. Every datagram carries the sender's random incarnation and the
// receiver incarnation the sender believes in. Data is accepted only when it
// names our current incarnation, so a restarted process never inherits the
// previous process's sequence space. A hello (magic + protocol version) from
// an unknown endpoint creates a peer, so a host need not know its client's
// port in advance; other traffic from unknown endpoints is never delivered.
//
// Threading: every public method takes one internal lock.
//
// Twin testbed: UdpLinkOptions::profile (net/link_profile.h) shapes what this
// link sends like a Steam path between two PCs -- latency, jitter, loss,
// reordering, a send-rate cap with NoDelay drops, Steam's 1200-byte unreliable
// limit. A delayed datagram waits in the link until its release time; with
// serviceThread a 1 ms thread releases it, so latency does not depend on how
// often the game calls Poll(). A reliable fragment's retransmission timer
// starts when the pacer lets it leave, not when it was queued. All-zero
// profile: unchanged behaviour.
// ---------------------------------------------------------------------------

namespace udp_wire {
constexpr uint32_t Magic   = 0x50445541;   // "AUDP" as little-endian bytes
constexpr uint8_t  Version = 1;
enum Type : uint8_t
{
    Hello = 1, HelloAck = 2, Data = 3, Ack = 4, Unreliable = 5, Ping = 6, Pong = 7, Bye = 8,
};
// magic u32 | version u8 | type u8 | flags u16 | sender incarnation u32 | receiver incarnation u32
constexpr size_t HeaderBytes     = 16;
constexpr size_t HelloBytes      = HeaderBytes + 20; // sender id u64 | receiver id u64 | max message u32
constexpr size_t DataHeaderBytes = HeaderBytes + 8;  // seq u32 | fragment index u16 | fragment count u16
constexpr size_t AckBytes        = HeaderBytes + 36; // next expected seq u32 | 256-bit selective ack
constexpr size_t PingBytes       = HeaderBytes + 8;  // nonce u32 | sender clock ms u32 (Pong echoes)
constexpr uint32_t FragmentPayload      = 1200;
constexpr uint32_t MaxUnreliablePayload = 1400;      // + header stays inside a 1472-byte Ethernet payload
constexpr uint32_t MaxMessageBytes      = 1u << 20;
constexpr uint32_t MaxFragments = (MaxMessageBytes + FragmentPayload - 1) / FragmentPayload;
constexpr uint32_t Window       = 256;               // fragments in flight per peer
} // namespace udp_wire

constexpr uint64_t kUdpPeerIdTag = 0xA1F0000000000000ULL;

// ipv4 is in host order (127.0.0.1 == 0x7F000001). 0 for ip 0 or port 0.
uint64_t UdpPeerIdFromEndpoint(uint32_t ipv4, uint16_t port);
// "a.b.c.d:port" or "localhost:port"; 0 when malformed.
uint64_t UdpPeerIdFromEndpoint(const char* ipPort);
bool     UdpEndpointFromPeerId(uint64_t id, uint32_t& ipv4, uint16_t& port);
inline bool UdpIsPeerId(uint64_t id) { uint32_t ip; uint16_t port; return UdpEndpointFromPeerId(id, ip, port); }
bool     UdpParseAddress(const char* text, uint32_t& ipv4);                 // "a.b.c.d" | "localhost"
bool     UdpParseEndpoint(const char* text, uint32_t& ipv4, uint16_t& port); // port 1..65535 required
std::string UdpEndpointText(uint32_t ipv4, uint16_t port);
std::string UdpPeerIdText(uint64_t id);   // "a.b.c.d:port", or the decimal id when not synthetic

// What a test filter decides for one outgoing datagram.
enum class UdpFate : uint8_t { Send, Drop, Duplicate, Delay };

struct UdpLinkOptions
{
    uint32_t incarnation     = 0;     // 0: random per Open()
    // When bound to 0.0.0.0 the synthetic self ID uses the local address the
    // OS routes toward this peer address; 127.0.0.1 when 0 or unroutable.
    uint32_t peerHintIp      = 0;
    bool     acceptUnknown   = true;  // learn peers from a valid hello
    unsigned maxLearnedPeers = 8;
    uint32_t helloIntervalMs = 250;   // until the peer answers; x4 after 20 tries
    uint32_t keepaliveMs     = 500;   // ping cadence on a connected link
    uint32_t timeoutMs       = 3000;  // no valid datagram for this long = not alive
    // A hello from a different incarnation replaces the current one only after
    // the current one has been silent this long (or said bye): restarting a
    // process takes far longer, and a stale reordered hello must never reset a
    // live link.
    uint32_t restartQuietMs  = 1500;
    uint32_t initialRtoMs    = 250;
    uint32_t minRtoMs        = 100;
    uint32_t maxRtoMs        = 2000;
    uint32_t socketBufferBytes = 4u << 20;
    uint32_t maxQueuedBytes  = 8u << 20;  // per-peer reliable backlog; SendReliable fails beyond it
    // Reliable messages that waited this long for a peer that has not answered
    // its hello are dropped, as a Steam P2P session that cannot connect drops
    // its queue; a late peer then gets current traffic, not a stale backlog.
    // A connected peer's queue never expires. 0 disables.
    uint32_t unconnectedExpiryMs = 20000;

    // Optional hooks. clock returns monotonic milliseconds; log level is
    // 0 info, 1 warning, 2 error; filter sees every outgoing datagram.
    uint64_t (*clock)(void* context) = nullptr;
    void*    clockContext = nullptr;
    void     (*log)(void* context, int level, const char* text) = nullptr;
    void*    logContext = nullptr;
    UdpFate  (*filter)(void* context, uint64_t peer, const uint8_t* datagram, size_t size) = nullptr;
    void*    filterContext = nullptr;
    uint32_t filterDelayMs = 20;      // how long UdpFate::Delay holds a datagram

    // Twin testbed only (net/link_profile.h); all zero = off. maxReliableQueue
    // and unreliableMax, when set, replace maxQueuedBytes and the 1400-byte limit.
    link_profile::Profile profile;
    // Release delayed datagrams from a 1 ms thread as well as in Update().
    bool     serviceThread = false;
};

// What the profile did to this link's outgoing datagrams.
struct UdpLinkProfileStats
{
    bool     shaping = false;          // the profile (or an outage) shapes traffic now
    bool     serviceThread = false;    // the release thread runs
    link_profile::Profile profile;
    link_profile::Shaper::Stats shaper;
    uint32_t backlogMs = 0;            // pacer queue a datagram sent now would wait behind
    uint32_t heldNow = 0, maxHeld = 0; // datagrams waiting for their release time
    uint32_t outageRemainingMs = 0;
    uint64_t oversizeRefused = 0;      // unreliable sends over the payload limit
};

struct UdpMessage
{
    uint64_t             sender   = 0;
    bool                 reliable = false;
    std::vector<uint8_t> data;
};

struct UdpPeerStats
{
    uint64_t id = 0;
    uint32_t ip = 0;
    uint16_t port = 0;
    bool     learned   = false;   // created by an inbound hello rather than AddPeer
    bool     connected = false;   // hello exchanged with the current remote incarnation
    bool     alive     = false;   // connected and heard from within timeoutMs
    uint32_t remoteIncarnation = 0;
    uint32_t sinceRecvMs = 0;     // UINT32_MAX when never heard
    uint32_t rttMs = 0, rttVarMs = 0, rtoMs = 0;
    uint32_t queuedMessages = 0, queuedBytes = 0, queuedFragments = 0, inFlight = 0;
    uint64_t datagramsSent = 0, datagramsRecv = 0, bytesSent = 0, bytesRecv = 0;
    uint64_t reliableSent = 0, reliableRecv = 0, unreliableSent = 0, unreliableRecv = 0;
    uint64_t retransmits = 0, duplicates = 0, filtered = 0, rejected = 0, resets = 0, expired = 0;
};

class UdpLink
{
public:
    UdpLink();
    ~UdpLink();
    UdpLink(const UdpLink&) = delete;
    UdpLink& operator=(const UdpLink&) = delete;

    // Binds a non-blocking socket ("0.0.0.0" listens on every interface; port 0
    // takes an ephemeral port). On failure fills *error -- bind failure, port
    // already in use, bad address -- and returns false.
    bool Open(const char* bindIp, uint16_t port, const UdpLinkOptions& options = {},
              std::string* error = nullptr);
    // notifyPeers sends a best-effort bye so peers drop this incarnation at
    // once instead of waiting for the liveness timeout.
    void Close(bool notifyPeers = true);
    bool IsOpen() const;

    uint64_t SelfId() const;
    uint16_t Port() const;
    uint32_t Incarnation() const;

    // Idempotent; returns the peer id, 0 for an invalid endpoint or ourselves.
    uint64_t AddPeer(uint32_t ipv4, uint16_t port);
    uint64_t AddPeer(uint64_t peerId);           // a synthetic id names its endpoint
    bool HasPeer(uint64_t peerId) const;
    std::vector<uint64_t> Peers() const;         // configured and learned
    std::vector<uint64_t> ConnectedPeers() const;

    // Queues an ordered message. False when the peer is unknown, the message is
    // empty or larger than MaxMessageBytes, or the peer's backlog is full.
    // Messages wait while the handshake completes, as Steam's reliable sends do.
    bool SendReliable(uint64_t peer, const void* data, uint32_t size);
    // One datagram now; false when not connected or larger than MaxUnreliablePayload.
    bool SendUnreliable(uint64_t peer, const void* data, uint32_t size);

    // Drains the socket and runs acks, retransmission, hellos and keepalives.
    void Update();
    // Update() and hand over every message delivered since the last Poll().
    std::vector<UdpMessage> Poll();

    bool PeerAlive(uint64_t peer) const;
    bool PeerStats(uint64_t peer, UdpPeerStats& out) const;

    // Twin testbed: change the profile of an open link (the next datagram uses
    // it; queue order is kept), start an outage that loses every datagram for
    // ms from now, and read what the profile did. False when not open.
    bool SetProfile(const link_profile::Profile& profile);
    bool Outage(uint32_t ms);
    bool ProfileStats(UdpLinkProfileStats& out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace aimp
