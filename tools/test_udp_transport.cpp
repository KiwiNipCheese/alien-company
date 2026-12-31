// Production SteamTransport with [net] transport = udp, driven against a
// UdpLink peer in the same process: Init, AddPeer, Send/Broadcast class
// mapping, Poll, learned peers, session state, Shutdown and bind failures.
// Steam is never touched. This is the transport layer only -- not Session,
// gameplay admission or any native application.
#include "net/transport.cpp"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            std::printf("CHECK failed at line %d: %s\n", __LINE__, #expr);          \
            std::fflush(stdout);                                                    \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

namespace aimp {
std::vector<std::string> g_lines;
Config& Config::Get() { static Config config; return config; }
void LogWrite(const char* level, const char* fmt, ...)
{
    char text[1024];
    va_list args;
    va_start(args, fmt);
    _vsnprintf_s(text, sizeof(text), _TRUNCATE, fmt, args);
    va_end(args);
    g_lines.push_back(std::string(level) + " " + text);
    if (std::getenv("AIMP_UDP_TEST_VERBOSE")) std::printf("  [%s] %s\n", level, text);
}
} // namespace aimp

using namespace aimp;

namespace {

int Count(const char* needle)
{
    int n = 0;
    for (const auto& l : g_lines) n += l.find(needle) != std::string::npos ? 1 : 0;
    return n;
}

struct Peer
{
    UdpLink link;
    std::vector<UdpMessage> got;
    void Poll() { for (UdpMessage& m : link.Poll()) got.push_back(std::move(m)); }
};

// Pumps the transport and any peers on the real clock until done (2 s cap).
template <class Done>
bool Pump(std::vector<ReceivedPacket>& received, std::initializer_list<Peer*> peers, Done done)
{
    const ULONGLONG deadline = GetTickCount64() + 2000;
    while (!done())
    {
        if (GetTickCount64() > deadline) return false;
        for (ReceivedPacket& p : SteamTransport::Get().Poll()) received.push_back(std::move(p));
        for (Peer* p : peers) p->Poll();
        Sleep(1);
    }
    return true;
}

std::vector<uint8_t> Bytes(const char* text) { return std::vector<uint8_t>(text, text + std::strlen(text)); }

uint16_t FreePort()
{
    UdpLink probe;
    std::string error;
    CHECK(probe.Open("127.0.0.1", 0, UdpLinkOptions{}, &error));
    return probe.Port();
}

} // namespace

int main()
{
    Config& cfg = Config::Get();
    SteamTransport& t = SteamTransport::Get();
    std::vector<ReceivedPacket> received;

    // The default transport is still Steam, which this process does not load.
    CHECK(cfg.transport == "steam" && !t.Init() && !t.Ready() && !t.UsingUdp());
    CHECK(Count("steam_api.dll not loaded") == 1);

    Peer peer;
    std::string error;
    CHECK(peer.link.Open("127.0.0.1", 0, UdpLinkOptions{}, &error));
    const uint64_t peerId = peer.link.SelfId();
    const uint16_t port = FreePort();
    cfg.transport = "udp";
    cfg.udpBind = "127.0.0.1";
    cfg.udpPort = port;
    cfg.udpPeer = UdpPeerIdText(peerId);
    cfg.peerSteamId = UdpPeerIdFromEndpoint(cfg.udpPeer.c_str());   // what Session::Start derives
    CHECK(cfg.peerSteamId == peerId);

    CHECK(t.Init() && t.Ready() && t.UsingUdp() && t.Init());
    const uint64_t self = t.SelfSteamId();
    CHECK(self == UdpPeerIdFromEndpoint(0x7F000001, port));
    CHECK(Count(("UDP transport: self=" + UdpPeerIdText(self) + " bind=127.0.0.1:" + std::to_string(port) +
                 " peer=" + cfg.udpPeer).c_str()) == 1);

    t.AddPeer(cfg.peerSteamId);
    t.AddPeer(cfg.peerSteamId);   // idempotent
    t.AddPeer(self);              // never ourselves
    CHECK(t.Peers().size() == 1 && t.Peers()[0] == peerId);
    t.AddPeer(76561198000000000ULL);   // a SteamID cannot be a UDP peer: warned once
    t.AddPeer(76561198000000000ULL);
    CHECK(t.Peers().size() == 1 && Count("is not a UDP endpoint id") == 1);

    // Reliable sends wait for the handshake; unreliable ones need a live link.
    CHECK(t.Send(peerId, "R1", 2, P2PSend::Reliable));
    CHECK(!t.Send(peerId, "U0", 2, P2PSend::UnreliableNoDelay));
    SteamTransport::SessionInfo info = t.QuerySessionState(peerId);
    CHECK(info.valid && info.udp && info.connecting && !info.connectionActive && info.bytesQueued == 2);
    CHECK(Pump(received, {&peer}, [&] { return peer.got.size() == 1; }));
    CHECK(peer.got[0].sender == self && peer.got[0].reliable && peer.got[0].data == Bytes("R1"));

    // Both send classes map onto the link: Reliable* ordered, Unreliable* datagrams.
    CHECK(t.Send(peerId, "R2", 2, P2PSend::ReliableWithBuffering));
    CHECK(t.Send(peerId, "U1", 2, P2PSend::Unreliable));
    CHECK(t.Send(peerId, "U2", 2, P2PSend::UnreliableNoDelay));
    CHECK(t.Broadcast("B1", 2, P2PSend::Reliable) == 1);
    CHECK(Pump(received, {&peer}, [&] { return peer.got.size() == 5; }));
    int reliable = 0;
    for (const auto& m : peer.got) reliable += m.reliable ? 1 : 0;
    CHECK(reliable == 3 && peer.got.back().data != Bytes("R1"));
    std::vector<std::vector<uint8_t>> ordered;
    for (const auto& m : peer.got) if (m.reliable) ordered.push_back(m.data);
    CHECK(ordered[0] == Bytes("R1") && ordered[1] == Bytes("R2") && ordered[2] == Bytes("B1"));
    CHECK(!t.Send(peerId, nullptr, 2, P2PSend::Reliable) && !t.Send(0, "x", 1, P2PSend::Reliable));
    std::vector<uint8_t> big(udp_wire::MaxUnreliablePayload + 1, 1);
    CHECK(!t.Send(peerId, big.data(), uint32_t(big.size()), P2PSend::Unreliable));
    CHECK(t.Send(peerId, big.data(), uint32_t(big.size()), P2PSend::Reliable));   // reliable fragments it

    // Inbound: Poll hands packets over with the peer's synthetic id.
    CHECK(peer.link.SendReliable(self, "P1", 2) && peer.link.SendUnreliable(self, "P2", 2));
    CHECK(Pump(received, {&peer}, [&] { return received.size() == 2; }));
    CHECK(received[0].sender == peerId && received[1].sender == peerId);
    CHECK((received[0].data == Bytes("P1") && received[1].data == Bytes("P2")) ||
          (received[0].data == Bytes("P2") && received[1].data == Bytes("P1")));
    info = t.QuerySessionState(peerId);
    CHECK(info.valid && info.udp && info.connectionActive && !info.connecting && info.error == 0 && !info.usingRelay);
    CHECK(!t.QuerySessionState(0x1234).valid);

    // A client nobody configured is authorised by its hello, like an accepted
    // Steam session, and its traffic is delivered.
    Peer client;
    CHECK(client.link.Open("127.0.0.1", 0, UdpLinkOptions{}, &error));
    CHECK(client.link.AddPeer(self) == self && client.link.SendReliable(self, "C1", 2));
    CHECK(Pump(received, {&peer, &client}, [&] { return received.size() == 3; }));
    CHECK(received[2].sender == client.link.SelfId() && received[2].data == Bytes("C1"));
    CHECK(t.Peers().size() == 2 && t.Peers()[1] == client.link.SelfId() && Count("authorised by its hello") == 1);
    CHECK(t.Broadcast("B2", 2, P2PSend::Reliable) == 2);

    t.LogSessionStates();
    CHECK(Count("UDP link 127.0.0.1:") == 2);

    // Shutdown says bye: peers drop this incarnation at once.
    t.Shutdown();
    CHECK(!t.Ready() && !t.UsingUdp() && t.Peers().empty());
    CHECK(Pump(received, {&peer, &client}, [&] {
        UdpPeerStats a, b;
        return peer.link.PeerStats(self, a) && !a.connected && client.link.PeerStats(self, b) && !b.connected;
    }));

    // A held port fails Init with a clear error, logged once across retries.
    cfg.udpPort = peer.link.Port();
    CHECK(!t.Init() && !t.Init() && !t.Ready());
    CHECK(Count("already in use") == 1 && Count("retrying every second") == 1);
    cfg.udpPort = 70000;
    CHECK(!t.Init() && Count("is not a port number") == 1);
    cfg.udpPort = port;
    CHECK(t.Init() && t.SelfSteamId() == self);
    t.Shutdown();

    // Twin testbed: a link profile handed over before Init (Session does it
    // from the twin runtime) shapes what the UDP link sends; off, it is "null".
    CHECK(t.LinkProfileJson() == "null" && !t.LinkOutage(100));
    link_profile::Profile profile;
    profile.latencyMs = 40;
    profile.unreliableMax = link_profile::kSteamUnreliableMax;
    profile.maxReliableQueue = link_profile::kSteamSendBufferBytes;
    t.SetLinkProfile(profile);
    CHECK(t.LinkProfile() == profile && t.LinkProfileJson() == "null");
    CHECK(t.Init() && Count("twin link profile (what this instance sends): latency 40 ms + jitter 0..0 ms") == 1);
    CHECK(Count("unreliable max 1200 B") == 1 && Count("reliable queue cap 524288 B") == 1);
    t.AddPeer(peerId);
    peer.got.clear();
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    CHECK(t.Send(peerId, "P", 1, P2PSend::Reliable));
    CHECK(Pump(received, {&peer}, [&] { return !peer.got.empty(); }));
    QueryPerformanceCounter(&t1);
    const double ms = double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(freq.QuadPart);
    CHECK(ms >= 79.0 && peer.got[0].data == Bytes("P"));   // hello out (40 ms), data out (40 ms)
    std::vector<uint8_t> steam(link_profile::kSteamUnreliableMax + 1, 2);
    CHECK(!t.Send(peerId, steam.data(), uint32_t(steam.size()), P2PSend::UnreliableNoDelay));   // Steam's limit
    CHECK(t.Send(peerId, steam.data(), uint32_t(steam.size() - 1), P2PSend::UnreliableNoDelay));
    std::string json = t.LinkProfileJson();
    for (const char* field : {"\"active\":true", "\"shaping\":true", "\"serviceThread\":true", "\"latencyMs\":40",
                              "\"unreliableMax\":1200", "\"maxReliableQueue\":524288", "\"oversizeRefused\":1",
                              "\"peer\":{\"valid\":true,\"alive\":true"})
    {
        if (json.find(field) == std::string::npos) std::printf("missing %s in %s\n", field, json.c_str());
        CHECK(json.find(field) != std::string::npos);
    }
    // Changed at runtime (twin-link:<key>:<value>), and an outage.
    profile.latencyMs = 0;
    t.SetLinkProfile(profile);
    CHECK(Count("twin link profile changed: latency 0 ms") == 1);
    t.SetLinkProfile(profile);   // unchanged: nothing to do, nothing logged
    CHECK(Count("twin link profile changed") == 1);
    json = t.LinkProfileJson();
    CHECK(json.find("\"active\":true,\"shaping\":false") != std::string::npos);
    CHECK(t.LinkOutage(150) && Count("twin link outage: every datagram this instance sends is lost for 150 ms") == 1);
    CHECK(t.LinkProfileJson().find("\"shaping\":true") != std::string::npos);   // the outage shapes
    t.LogSessionStates();
    CHECK(Count("UDP link profile: active") == 1);
    t.Shutdown();
    t.SetLinkProfile(link_profile::Profile{});

    std::printf("udp_transport: all tests passed\n");
    return 0;
}
