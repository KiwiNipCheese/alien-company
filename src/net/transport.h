#pragma once
#include "net/link_profile.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aimp {

// ---------------------------------------------------------------------------
// Peer-to-peer transport built on the game's own Steam integration.
//
// AI.exe already links steam_api.dll and already calls SteamAPI_Init and
// SteamAPI_RunCallbacks every frame, so Steam is live in the process before we
// touch anything. We simply borrow the ISteamNetworking interface out of it.
//
// The version strings baked into this build of steam_api.dll are:
//     SteamClient012 / SteamUser017 / SteamFriends014
//     SteamMatchMaking009 / SteamNetworking005 / SteamUtils006
// so ISteamNetworking005 is what SteamNetworking() hands back, and its vtable
// layout is fixed. Using it buys us NAT traversal and Valve's relay network for
// free -- no port forwarding, works over the internet.
//
// [net] transport = udp swaps ISteamNetworking for a reliable UDP link
// (net/udp_link.h) so two instances on one PC or a LAN run the same path.
// Every caller is unchanged: peer IDs become synthetic 64-bit endpoint IDs,
// Reliable* sends use the link's ordered channel, Unreliable* one datagram.
// ---------------------------------------------------------------------------

class UdpLink;

enum class P2PSend : int
{
    Unreliable          = 0,
    UnreliableNoDelay   = 1,
    Reliable            = 2,
    ReliableWithBuffering = 3,
};

struct ReceivedPacket
{
    uint64_t             sender = 0;
    std::vector<uint8_t> data;
};

class SteamTransport
{
public:
    static SteamTransport& Get();

    // Locates steam_api.dll in the host process and resolves ISteamNetworking,
    // or with [net] transport = udp opens the UDP link on udp_bind:udp_port.
    bool Init();
    void Shutdown();

    bool Ready() const { return m_networking != nullptr || m_udp != nullptr; }
    bool UsingUdp() const { return m_udp != nullptr; }
    uint64_t SelfSteamId() const { return m_selfId; }

    // Pre-authorise a peer so its packets are delivered without us having to
    // service Steam's P2PSessionRequest_t callback.
    void AddPeer(uint64_t steamId);

    bool Send(uint64_t peer, const void* data, uint32_t size, P2PSend type);
    // From the alive beat's own thread (net/alive_beat.h): one small unreliable packet, no counter and no peer list touched.
    // ISteamNetworking may be called from any thread; the UDP link locks itself. Shutdown waits for that thread first.
    bool SendBeat(uint64_t peer, const void* data, uint32_t size);
    // Returns how many peers the send actually reached, so callers can count
    // real traffic rather than attempts. A 'sent' figure that climbs while
    // nobody is connected is worse than useless when diagnosing a dead link.
    int Broadcast(const void* data, uint32_t size, P2PSend type);

    // Drains every queued packet on our channel.
    std::vector<ReceivedPacket> Poll();

    const std::vector<uint64_t>& Peers() const { return m_peers; }

    // What Steam thinks of our link to a peer. This is the difference between
    // "they are not answering" and knowing *why*: whether the session is live,
    // whether it is relayed, how much is stuck in our send queue, and -- most
    // useful of all -- whether the other end is even running this game.
    struct SessionInfo
    {
        bool        valid = false;
        bool        connectionActive = false;
        bool        connecting = false;
        bool        usingRelay = false;
        int         bytesQueued = 0;
        int         packetsQueued = 0;
        unsigned    error = 0;
        const char* errorText = "none";
        // UDP transport only.
        bool               udp = false;
        unsigned           rttMs = 0;
        unsigned           sinceRecvMs = 0;
        unsigned long long retransmits = 0;
    };

    SessionInfo QuerySessionState(uint64_t peer) const;
    void LogSessionStates();

    // Twin testbed only (net/link_profile.h): the Steam-like profile the UDP
    // link opens with, or applies at once when it is already open. Session
    // sets it from the twin runtime before Init(); the Steam branch never
    // reads it. Same thread as Session::Tick (Present).
    void SetLinkProfile(const link_profile::Profile& profile);
    const link_profile::Profile& LinkProfile() const { return m_profile; }
    bool LinkOutage(uint32_t ms);          // every datagram we send is lost for ms
    std::string LinkProfileJson() const;   // "null" unless the UDP link has a profile

    // Everything this transport carried since the process started (both
    // transports), for the periodic "link:" line. A refused Send (Steam: too
    // large, or "too many bytes queued") counts as a failure, not as sent.
    struct Traffic
    {
        uint64_t sentMessages = 0, sentBytes = 0, sendFailures = 0, reliableFailures = 0;
        uint64_t receivedMessages = 0, receivedBytes = 0;
    };
    const Traffic& Counters() const { return m_traffic; }

private:
    bool InitUdp();
    void LogUdpStats(bool warnings);

    void*                 m_networking = nullptr;  // ISteamNetworking005*
    UdpLink*              m_udp        = nullptr;  // [net] transport = udp; owned
    uint64_t              m_selfId     = 0;
    std::vector<uint64_t> m_peers;
    link_profile::Profile m_profile;
    Traffic               m_traffic;
};

// "60 ms + 0..15 ms jitter, 1.00% loss, 2048 kbit/s (256 KiB/s) ..." for logs.
std::string DescribeLinkProfile(const link_profile::Profile& profile);

// Reads the currently logged-in account from the Steam registry keys and
// composes a 64-bit SteamID. Avoids calling ISteamUser::GetSteamID, whose
// by-value CSteamID return has a fiddly x86 ABI.
uint64_t QuerySelfSteamIdFromRegistry();

} // namespace aimp
