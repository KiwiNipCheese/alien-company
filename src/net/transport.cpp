#include "net/transport.h"
#include "net/udp_link.h"
#include "core/config.h"
#include "core/log.h"

#include <windows.h>
#include <algorithm>
#include <climits>
#include <string>

namespace aimp {
namespace {

// --- [net] transport = udp ------------------------------------------------
void UdpLog(void*, int level, const char* text)
{
    if (level >= 2)      AIMP_ERR("UDP: %s", text);
    else if (level == 1) AIMP_WARN("UDP: %s", text);
    else                 AIMP_INFO("UDP: %s", text);
}

std::string g_udpInitError;            // last bind/open failure, to log changes only
ULONGLONG   g_udpNextInitLog = 0;
ULONGLONG   g_udpNextStats   = 0;      // periodic link statistics
uint64_t    g_udpWarnedPeer  = 0;      // one warning per unusable peer id
constexpr ULONGLONG kUdpStatsIntervalMs = 10000;

// What a twin link profile did since the link opened (one line, with the peer lines).
void LogUdpProfile(const UdpLinkProfileStats& p)
{
    const auto& s = p.shaper;
    LogWrite("INFO", "UDP link profile: %s; %llu datagrams shaped: %llu delayed (max %u ms, %u held now, max %u), "
             "lost %llu, outage %llu, NoDelay dropped %llu (pacer backlog %u ms, max %u ms), reordered %llu, "
             "oversize refused %llu%s",
             p.shaping ? "active" : "inactive", static_cast<unsigned long long>(s.admitted),
             static_cast<unsigned long long>(s.held), s.maxDelayMs, p.heldNow, p.maxHeld,
             static_cast<unsigned long long>(s.lossDropped), static_cast<unsigned long long>(s.outageDropped),
             static_cast<unsigned long long>(s.noDelayDropped), p.backlogMs, s.maxBacklogMs,
             static_cast<unsigned long long>(s.reordered), static_cast<unsigned long long>(p.oversizeRefused),
             p.outageRemainingMs ? " -- OUTAGE in progress" : "");
}

// One line per peer: liveness, round trip, traffic both ways, recovery work
// and the reliable backlog -- enough to tell a dead peer from a lossy one.
void LogUdpPeer(bool warnings, const UdpPeerStats& s)
{
    char last[24] = "never";
    if (s.sinceRecvMs != UINT32_MAX) _snprintf_s(last, sizeof(last), _TRUNCATE, "%ums ago", s.sinceRecvMs);
    char line[640];
    _snprintf_s(line, sizeof(line), _TRUNCATE,
                "UDP link %s (id %llu): %s rtt=%ums rto=%ums last=%s sent=%llu dgrams/%lluKB (rel %llu, unrel %llu) "
                "recv=%llu dgrams/%lluKB (rel %llu, unrel %llu) rtx=%llu dup=%llu rejected=%llu "
                "queued=%uB/%u msgs inflight=%u expired=%llu resets=%llu",
                UdpEndpointText(s.ip, s.port).c_str(), static_cast<unsigned long long>(s.id),
                s.alive ? "alive" : s.connected ? "SILENT" : "waiting for hello", s.rttMs, s.rtoMs, last,
                s.datagramsSent, s.bytesSent / 1024, s.reliableSent, s.unreliableSent,
                s.datagramsRecv, s.bytesRecv / 1024, s.reliableRecv, s.unreliableRecv,
                s.retransmits, s.duplicates, s.rejected, s.queuedBytes, s.queuedMessages, s.inFlight,
                s.expired, s.resets);
    LogWrite(warnings && !s.alive ? "WARN" : "INFO", "%s", line);
}

// --- ISteamNetworking005 vtable ------------------------------------------
// Slot order from the Steamworks SDK the game was built against. Only the
// P2P block at the head of the interface is used; the deprecated socket API
// that follows it is untouched.
constexpr int kSendP2PPacket           = 0;
constexpr int kIsP2PPacketAvailable    = 1;
constexpr int kReadP2PPacket           = 2;
constexpr int kAcceptP2PSessionWithUser = 3;
constexpr int kCloseP2PSessionWithUser = 4;
constexpr int kAllowP2PPacketRelay     = 7;

// Our traffic lives on a dedicated channel so it can never be confused with
// anything else in the process.
constexpr int kChannel = 7;

// k_EP2PSendReliable carries "up to 1MB of data in a single message".
constexpr uint32_t kMaxReceiveBytes = 1024 * 1024;

using SendP2PPacket_t = bool(__thiscall*)(void* self, uint64_t peer, const void* data,
                                          uint32_t size, int sendType, int channel);
using IsP2PPacketAvailable_t = bool(__thiscall*)(void* self, uint32_t* outSize, int channel);
using ReadP2PPacket_t = bool(__thiscall*)(void* self, void* dest, uint32_t destSize,
                                          uint32_t* outSize, uint64_t* outSender, int channel);
using AcceptP2PSession_t = bool(__thiscall*)(void* self, uint64_t peer);
using CloseP2PSession_t  = bool(__thiscall*)(void* self, uint64_t peer);
using AllowP2PRelay_t    = bool(__thiscall*)(void* self, bool allow);

template <typename Fn>
Fn VCall(void* iface, int index)
{
    void** vtbl = *reinterpret_cast<void***>(iface);
    return reinterpret_cast<Fn>(vtbl[index]);
}

using SteamNetworkingAccessor_t = void*(__cdecl*)();

} // namespace

uint64_t QuerySelfSteamIdFromRegistry()
{
    HKEY key = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Valve\\Steam\\ActiveProcess", 0,
                      KEY_QUERY_VALUE | KEY_WOW64_32KEY, &key) != ERROR_SUCCESS)
        return 0;

    DWORD accountId = 0, size = sizeof(accountId), type = 0;
    const LONG rc = RegQueryValueExA(key, "ActiveUser", nullptr, &type,
                                     reinterpret_cast<LPBYTE>(&accountId), &size);
    RegCloseKey(key);

    if (rc != ERROR_SUCCESS || type != REG_DWORD || accountId == 0)
        return 0;

    // universe=Public(1)<<56 | type=Individual(1)<<52 | instance=Desktop(1)<<32
    return 0x0110000100000000ULL | static_cast<uint64_t>(accountId);
}

SteamTransport& SteamTransport::Get()
{
    static SteamTransport s;
    return s;
}

bool SteamTransport::Init()
{
    if (m_networking || m_udp) return true;
    if (Config::Get().transport == "udp") return InitUdp();

    HMODULE steamApi = GetModuleHandleA("steam_api.dll");
    if (!steamApi)
    {
        AIMP_ERR("steam_api.dll not loaded in process -- is the game running through Steam?");
        return false;
    }

    auto accessor = reinterpret_cast<SteamNetworkingAccessor_t>(
        GetProcAddress(steamApi, "SteamNetworking"));
    if (!accessor)
    {
        AIMP_ERR("steam_api.dll does not export SteamNetworking");
        return false;
    }

    void* iface = accessor();
    if (!iface)
    {
        AIMP_ERR("SteamNetworking() returned null -- SteamAPI_Init has not run yet");
        return false;
    }

    // Sanity-check the interface pointer before we start calling through it:
    // a valid COM-style object has a readable vtable whose first slot points at
    // committed, executable memory inside a loaded module.
    void** vtbl = *reinterpret_cast<void***>(iface);
    if (IsBadReadPtr(vtbl, sizeof(void*) * 8))
    {
        AIMP_ERR("ISteamNetworking vtable at %p is not readable -- refusing to call it", vtbl);
        return false;
    }

    m_networking = iface;
    m_selfId     = QuerySelfSteamIdFromRegistry();

    // Let Valve's relay network carry traffic when a direct route cannot be
    // established. This is what removes the port-forwarding requirement.
    if (auto allow = VCall<AllowP2PRelay_t>(m_networking, kAllowP2PPacketRelay))
        allow(m_networking, true);

    AIMP_INFO("Steam P2P ready: ISteamNetworking=%p selfSteamID=%llu channel=%d",
              m_networking, static_cast<unsigned long long>(m_selfId), kChannel);
    if (m_selfId == 0)
        AIMP_WARN("could not determine our own SteamID from the registry; "
                  "the other player will need it from the Steam overlay instead");
    return true;
}

// Opens the UDP link on udp_bind:udp_port. Session retries Init() once a
// second, so a failure is logged when it first happens or changes, and then
// every 30 s -- not every retry.
bool SteamTransport::InitUdp()
{
    const Config& cfg = Config::Get();
    UdpLinkOptions options;
    options.log = &UdpLog;
    // Twin testbed only: empty unless Session handed over the twin runtime's
    // [twin] link_* profile. The release thread starts only while it shapes.
    options.profile = m_profile;
    options.serviceThread = true;
    uint32_t peerIp = 0;
    uint16_t peerPort = 0;
    if (UdpParseEndpoint(cfg.udpPeer.c_str(), peerIp, peerPort))
        options.peerHintIp = peerIp;   // names our own address when bound to 0.0.0.0

    std::string error;
    UdpLink* link = nullptr;
    if (cfg.udpPort <= 0 || cfg.udpPort > 65535)
        error = "[net] udp_port " + std::to_string(cfg.udpPort) + " is not a port number (1-65535)";
    else
    {
        link = new UdpLink();
        if (!link->Open(cfg.udpBind.c_str(), static_cast<uint16_t>(cfg.udpPort), options, &error))
        {
            delete link;
            link = nullptr;
        }
    }
    if (!link)
    {
        const ULONGLONG now = GetTickCount64();
        if (error != g_udpInitError || now >= g_udpNextInitLog)
        {
            AIMP_ERR("UDP transport: %s -- retrying every second", error.c_str());
            g_udpInitError = error;
            g_udpNextInitLog = now + 30000;
        }
        return false;
    }

    m_udp    = link;
    m_selfId = link->SelfId();
    g_udpInitError.clear();
    g_udpNextStats = GetTickCount64() + kUdpStatsIntervalMs;
    AIMP_INFO("UDP transport: self=%s bind=%s:%u peer=%s id=%llu peer_id=%llu incarnation=%08x",
              UdpPeerIdText(m_selfId).c_str(), cfg.udpBind.c_str(), unsigned(link->Port()),
              cfg.udpPeer.empty() ? "(none: learned from hello)" : cfg.udpPeer.c_str(),
              static_cast<unsigned long long>(m_selfId), static_cast<unsigned long long>(cfg.peerSteamId),
              link->Incarnation());
    if (m_profile.Any())
        AIMP_WARN("UDP transport: twin link profile (what this instance sends): %s", DescribeLinkProfile(m_profile).c_str());
    return true;
}

std::string DescribeLinkProfile(const link_profile::Profile& p)
{
    const std::string rate = p.rateKbps ? std::to_string(p.rateKbps) + " kbit/s (" +
                                              std::to_string(p.RateBytesPerSecond() / 1024) + " KiB/s)"
                                        : std::string("unlimited");
    const std::string queue = p.maxReliableQueue ? std::to_string(p.maxReliableQueue) + " B" : std::string("link default");
    const std::string wrap = p.clockWrapS ? " (32-bit tick wraps " + std::to_string(p.clockWrapS) + " s after start)"
                                          : std::string();
    char text[512];
    _snprintf_s(text, sizeof(text), _TRUNCATE,
        "latency %u ms + jitter 0..%u ms, loss %.2f%%, reorder %.2f%%, rate %s, NoDelay drop beyond %u ms of pacer "
        "queue, reliable queue cap %s, unreliable max %u B, mod clock %+d ppm offset %lld ms%s",
        p.latencyMs, p.jitterMs, p.lossPpm / 10000.0, p.reorderPpm / 10000.0, rate.c_str(), p.noDelayDropMs,
        queue.c_str(), p.unreliableMax ? p.unreliableMax : udp_wire::MaxUnreliablePayload, p.clockSkewPpm,
        static_cast<long long>(p.clockOffsetMs), wrap.c_str());
    return text;
}

void SteamTransport::SetLinkProfile(const link_profile::Profile& profile)
{
    if (profile == m_profile) return;
    m_profile = profile;
    if (m_udp && m_udp->SetProfile(profile))
        AIMP_WARN("UDP transport: twin link profile changed: %s", DescribeLinkProfile(profile).c_str());
}

bool SteamTransport::LinkOutage(uint32_t ms)
{
    if (!m_udp || !m_udp->Outage(ms)) return false;
    AIMP_WARN("UDP transport: twin link outage: every datagram this instance sends is lost for %u ms", ms);
    return true;
}

std::string SteamTransport::LinkProfileJson() const
{
    UdpLinkProfileStats p;
    if (!m_udp || !m_udp->ProfileStats(p) || !(m_profile.Any() || p.shaping || p.shaper.admitted)) return "null";
    UdpPeerStats peer{};
    const bool havePeer = !m_peers.empty() && m_udp->PeerStats(m_peers.front(), peer);
    const auto& s = p.shaper;
    const auto& q = p.profile;
    char json[1600];
    _snprintf_s(json, sizeof(json), _TRUNCATE,
        "{\"active\":%s,\"shaping\":%s,\"serviceThread\":%s,\"latencyMs\":%u,\"jitterMs\":%u,\"lossPct\":%.4f,"
        "\"reorderPct\":%.4f,\"rateKbps\":%u,\"noDelayDropMs\":%u,\"maxReliableQueue\":%u,\"unreliableMax\":%u,"
        "\"clockSkewPpm\":%d,\"clockOffsetMs\":%lld,\"clockWrapS\":%u,"
        "\"admitted\":%llu,\"sent\":%llu,\"held\":%llu,\"lossDropped\":%llu,\"outageDropped\":%llu,\"noDelayDropped\":%llu,"
        "\"reordered\":%llu,\"pacedBytes\":%llu,\"maxBacklogMs\":%u,\"maxDelayMs\":%u,\"backlogMs\":%u,\"heldNow\":%u,"
        "\"maxHeld\":%u,\"outageRemainingMs\":%u,\"oversizeRefused\":%llu,"
        "\"peer\":{\"valid\":%s,\"alive\":%s,\"rttMs\":%u,\"rttVarMs\":%u,\"rtoMs\":%u,\"retransmits\":%llu,"
        "\"queuedBytes\":%u,\"inFlight\":%u,\"rejected\":%llu,\"reliableSent\":%llu,\"unreliableSent\":%llu}}",
        m_profile.Any() ? "true" : "false", p.shaping ? "true" : "false", p.serviceThread ? "true" : "false",
        q.latencyMs, q.jitterMs, q.lossPpm / 10000.0,
        q.reorderPpm / 10000.0, q.rateKbps, q.noDelayDropMs, q.maxReliableQueue, q.unreliableMax,
        q.clockSkewPpm, static_cast<long long>(q.clockOffsetMs), q.clockWrapS,
        static_cast<unsigned long long>(s.admitted), static_cast<unsigned long long>(s.sent),
        static_cast<unsigned long long>(s.held), static_cast<unsigned long long>(s.lossDropped),
        static_cast<unsigned long long>(s.outageDropped), static_cast<unsigned long long>(s.noDelayDropped),
        static_cast<unsigned long long>(s.reordered), static_cast<unsigned long long>(s.pacedBytes),
        s.maxBacklogMs, s.maxDelayMs, p.backlogMs, p.heldNow, p.maxHeld, p.outageRemainingMs,
        static_cast<unsigned long long>(p.oversizeRefused),
        havePeer ? "true" : "false", havePeer && peer.alive ? "true" : "false", peer.rttMs, peer.rttVarMs, peer.rtoMs,
        static_cast<unsigned long long>(peer.retransmits), peer.queuedBytes, peer.inFlight,
        static_cast<unsigned long long>(peer.rejected), static_cast<unsigned long long>(peer.reliableSent),
        static_cast<unsigned long long>(peer.unreliableSent));
    return json;
}

void SteamTransport::Shutdown()
{
    if (m_udp)
    {
        m_udp->Close();   // a bye lets peers drop this incarnation at once
        delete m_udp;
        m_udp = nullptr;
        m_peers.clear();
        return;
    }
    if (!m_networking) return;
    auto closeSession = VCall<CloseP2PSession_t>(m_networking, kCloseP2PSessionWithUser);
    for (uint64_t p : m_peers)
        closeSession(m_networking, p);
    m_peers.clear();
    m_networking = nullptr;
}

void SteamTransport::AddPeer(uint64_t steamId)
{
    if (m_udp)
    {
        if (steamId == 0 || steamId == m_selfId) return;
        if (std::find(m_peers.begin(), m_peers.end(), steamId) != m_peers.end()) return;
        if (!m_udp->AddPeer(steamId))
        {
            if (g_udpWarnedPeer != steamId)
            {
                g_udpWarnedPeer = steamId;
                AIMP_WARN("UDP transport: peer %llu is not a UDP endpoint id (a SteamID?) -- set [net] "
                          "peer_steamid = 0 and udp_peer = ip:port", static_cast<unsigned long long>(steamId));
            }
            return;
        }
        m_peers.push_back(steamId);
        AIMP_INFO("UDP peer %s added (id %llu)", UdpPeerIdText(steamId).c_str(),
                  static_cast<unsigned long long>(steamId));
        return;
    }
    if (!m_networking || steamId == 0 || steamId == m_selfId) return;
    if (std::find(m_peers.begin(), m_peers.end(), steamId) != m_peers.end()) return;

    m_peers.push_back(steamId);

    // Pre-authorising the peer means Steam delivers its packets immediately
    // rather than holding them pending a P2PSessionRequest_t callback.
    auto accept = VCall<AcceptP2PSession_t>(m_networking, kAcceptP2PSessionWithUser);
    const bool ok = accept(m_networking, steamId);
    AIMP_INFO("peer %llu added, AcceptP2PSessionWithUser -> %d",
              static_cast<unsigned long long>(steamId), ok);
}

bool SteamTransport::Send(uint64_t peer, const void* data, uint32_t size, P2PSend type)
{
    const bool reliable = type == P2PSend::Reliable || type == P2PSend::ReliableWithBuffering;
    bool sent = false;
    if (m_udp)
    {
        if (!peer || !data || !size) return false;
        // Like SendP2PPacket, a send to a peer nobody added opens the link.
        if (!m_udp->HasPeer(peer) && !m_udp->AddPeer(peer)) return false;
        sent = reliable ? m_udp->SendReliable(peer, data, size) : m_udp->SendUnreliable(peer, data, size);
    }
    else
    {
        if (!m_networking || !peer || !data || !size) return false;
        auto send = VCall<SendP2PPacket_t>(m_networking, kSendP2PPacket);
        sent = send(m_networking, peer, data, size, static_cast<int>(type), kChannel);
    }
    if (sent) { ++m_traffic.sentMessages; m_traffic.sentBytes += size; }
    else { ++m_traffic.sendFailures; if (reliable) ++m_traffic.reliableFailures; }
    return sent;
}

bool SteamTransport::SendBeat(uint64_t peer, const void* data, uint32_t size)
{
    if (!peer || !data || !size) return false;
    if (m_udp) return m_udp->SendUnreliable(peer, data, size);
    if (!m_networking) return false;
    return VCall<SendP2PPacket_t>(m_networking, kSendP2PPacket)(m_networking, peer, data, size,
                                                                static_cast<int>(P2PSend::UnreliableNoDelay), kChannel);
}

int SteamTransport::Broadcast(const void* data, uint32_t size, P2PSend type)
{
    int sent = 0;
    for (uint64_t p : m_peers)
        sent += Send(p, data, size, type) ? 1 : 0;
    return sent;
}

namespace {

// Valve's P2PSessionState_t (isteamnetworking.h, packed 8 on Windows): 18 data
// bytes plus 2 bytes of tail padding. Steam may copy all 20, so the buffer we
// hand it must be at least that large (pack(1) made it 18).
struct P2PSessionState
{
    uint8_t  connectionActive;
    uint8_t  connecting;
    uint8_t  sessionError;      // EP2PSessionError
    uint8_t  usingRelay;
    int32_t  bytesQueuedForSend;
    int32_t  packetsQueuedForSend;
    uint32_t remoteIP;
    uint16_t remotePort;
    uint16_t padding;
};
static_assert(sizeof(P2PSessionState) == 20, "matches Valve's P2PSessionState_t");

using GetP2PSessionState_t = bool(__thiscall*)(void*, uint64_t peer, P2PSessionState* out);
constexpr int kGetP2PSessionState = 6;

const char* P2PErrorText(uint8_t e)
{
    switch (e)
    {
    case 0: return "none";
    case 1: return "peer is NOT RUNNING THIS GAME";
    case 2: return "peer has no rights to this app";
    case 3: return "peer is not logged in to Steam";
    case 4: return "timed out / unreachable";
    default: return "unknown";
    }
}

} // namespace

SteamTransport::SessionInfo SteamTransport::QuerySessionState(uint64_t peer) const
{
    SessionInfo info;
    if (m_udp)
    {
        UdpPeerStats s;
        if (!peer || !m_udp->PeerStats(peer, s)) return info;
        info.valid            = true;
        info.connectionActive = s.alive;
        info.connecting       = !s.connected;
        info.bytesQueued      = static_cast<int>(s.queuedBytes);
        info.packetsQueued    = static_cast<int>(s.queuedFragments);
        info.error            = s.connected && !s.alive ? 4 : 0;   // the Steam code for timed out
        info.errorText        = P2PErrorText(static_cast<uint8_t>(info.error));
        info.udp              = true;
        info.rttMs            = s.rttMs;
        info.sinceRecvMs      = s.sinceRecvMs;
        info.retransmits      = s.retransmits;
        return info;
    }
    if (!m_networking || !peer) return info;

    auto get = VCall<GetP2PSessionState_t>(m_networking, kGetP2PSessionState);
    P2PSessionState st = {};
    if (!get(m_networking, peer, &st)) return info;

    info.valid            = true;
    info.connectionActive = st.connectionActive != 0;
    info.connecting       = st.connecting != 0;
    info.usingRelay       = st.usingRelay != 0;
    info.bytesQueued      = st.bytesQueuedForSend;
    info.packetsQueued    = st.packetsQueuedForSend;
    info.error            = st.sessionError;
    info.errorText        = P2PErrorText(st.sessionError);
    return info;
}

void SteamTransport::LogUdpStats(bool warnings)
{
    if (!m_udp) return;
    for (uint64_t p : m_peers)
    {
        UdpPeerStats s;
        if (m_udp->PeerStats(p, s)) LogUdpPeer(warnings, s);
    }
    UdpLinkProfileStats profile;
    if (m_profile.Any() && m_udp->ProfileStats(profile)) LogUdpProfile(profile);
}

void SteamTransport::LogSessionStates()
{
    if (m_udp) { LogUdpStats(true); return; }
    for (uint64_t p : m_peers)
    {
        const SessionInfo s = QuerySessionState(p);
        if (!s.valid)
        {
            AIMP_WARN("peer %llu: Steam has no session state at all",
                      static_cast<unsigned long long>(p));
            continue;
        }
        AIMP_INFO("peer %llu: active=%d connecting=%d relay=%d queued=%dB/%dpkt error=%u (%s)",
                  static_cast<unsigned long long>(p), s.connectionActive, s.connecting,
                  s.usingRelay, s.bytesQueued, s.packetsQueued, s.error, s.errorText);
    }
}

std::vector<ReceivedPacket> SteamTransport::Poll()
{
    std::vector<ReceivedPacket> out;
    if (m_udp)
    {
        std::vector<UdpMessage> messages = m_udp->Poll();
        out.reserve(messages.size());
        for (UdpMessage& m : messages)
        {
            ReceivedPacket pkt;
            pkt.sender = m.sender;
            pkt.data   = std::move(m.data);
            ++m_traffic.receivedMessages;
            m_traffic.receivedBytes += pkt.data.size();
            out.push_back(std::move(pkt));
        }
        // A peer that completed the link hello is authorised, as an accepted
        // Steam session would be. This is how a host without udp_peer learns
        // its client.
        for (uint64_t id : m_udp->ConnectedPeers())
        {
            if (std::find(m_peers.begin(), m_peers.end(), id) != m_peers.end()) continue;
            m_peers.push_back(id);
            AIMP_INFO("UDP peer %s authorised by its hello (id %llu)", UdpPeerIdText(id).c_str(),
                      static_cast<unsigned long long>(id));
        }
        const ULONGLONG now = GetTickCount64();
        if (!m_peers.empty() && now >= g_udpNextStats)
        {
            g_udpNextStats = now + kUdpStatsIntervalMs;
            LogUdpStats(false);
        }
        return out;
    }
    if (!m_networking) return out;

    auto available = VCall<IsP2PPacketAvailable_t>(m_networking, kIsP2PPacketAvailable);
    auto read      = VCall<ReadP2PPacket_t>(m_networking, kReadP2PPacket);

    uint32_t size = 0;
    // Bound the drain so a flood can never stall the frame we are called from.
    for (int guard = 0; guard < 256 && available(m_networking, &size, kChannel); ++guard)
    {
        // Steam's reliable limit is 1 MB; our largest frame is a 65,712-byte
        // checkpoint chunk (64 KiB + 176-byte header). Anything that does not
        // fit is still consumed -- ReadP2PPacket truncates into a short buffer
        // and dequeues -- because leaving it at the head of the channel would
        // block every later packet for the rest of the session.
        if (size == 0 || size > kMaxReceiveBytes)
        {
            uint8_t scratch[16];
            uint32_t got = 0;
            uint64_t sender = 0;
            const bool dropped = read(m_networking, scratch, sizeof(scratch), &got, &sender, kChannel);
            AIMP_WARN("Steam P2P: dropped a %u-byte packet from %llu on channel %d (limit %u)", size,
                      static_cast<unsigned long long>(sender), kChannel, kMaxReceiveBytes);
            if (!dropped) break;
            size = 0;
            continue;
        }

        ReceivedPacket pkt;
        pkt.data.resize(size);
        uint32_t got = 0;
        uint64_t sender = 0;
        if (!read(m_networking, pkt.data.data(), size, &got, &sender, kChannel))
            break;

        pkt.data.resize(got);
        pkt.sender = sender;
        ++m_traffic.receivedMessages;
        m_traffic.receivedBytes += got;

        // A peer we have not seen before: authorise it so the session stays up.
        if (std::find(m_peers.begin(), m_peers.end(), sender) == m_peers.end())
            AddPeer(sender);

        out.push_back(std::move(pkt));
        size = 0;
    }
    return out;
}

} // namespace aimp
