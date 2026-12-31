// Reliable UDP link behind [net] transport = udp: two real links on 127.0.0.1
// in one process, a manual clock and a seeded drop/duplicate/delay filter,
// plus a raw socket for wire-level checks. This proves link delivery semantics
// only -- not game-session admission, NPC synchronization or native work.
#include "net/udp_link.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

using namespace aimp;
namespace uw = aimp::udp_wire;

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            std::printf("CHECK failed at line %d: %s\n", __LINE__, #expr);          \
            std::fflush(stdout);                                                    \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

namespace {

uint64_t g_now = 10000;
uint64_t Clock(void*) { return g_now; }

struct LogCapture
{
    int counts[3] = {};
    std::vector<std::string> lines;
    bool Has(const char* needle) const
    {
        for (const auto& l : lines) if (l.find(needle) != std::string::npos) return true;
        return false;
    }
    int Count(const char* needle) const
    {
        int n = 0;
        for (const auto& l : lines) n += l.find(needle) != std::string::npos ? 1 : 0;
        return n;
    }
};
LogCapture g_log;

void Log(void* context, int level, const char* text)
{
    LogCapture& c = context ? *static_cast<LogCapture*>(context) : g_log;
    if (level >= 0 && level < 3) ++c.counts[level];
    c.lines.push_back(text);
    if (std::getenv("AIMP_UDP_TEST_VERBOSE")) std::printf("  [link %d] %s\n", level, text);
}

UdpLinkOptions Options(uint32_t incarnation, LogCapture* log = nullptr)
{
    UdpLinkOptions o;
    o.clock = &Clock;
    o.log = &Log;
    o.logContext = log;
    o.incarnation = incarnation;
    return o;
}

// xorshift64*: deterministic per seed.
struct Rng
{
    uint64_t s;
    uint32_t Next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return uint32_t((s * 2685821657736338717ULL) >> 32); }
};

struct Lossy
{
    Rng rng;
    unsigned drop, duplicate, delay;
    unsigned seen = 0, dropped = 0, duplicated = 0, delayed = 0;
};

UdpFate LossyFilter(void* context, uint64_t, const uint8_t*, size_t)
{
    Lossy& f = *static_cast<Lossy*>(context);
    ++f.seen;
    const unsigned r = f.rng.Next() % 100;
    if (r < f.drop) { ++f.dropped; return UdpFate::Drop; }
    if (r < f.drop + f.duplicate) { ++f.duplicated; return UdpFate::Duplicate; }
    if (r < f.drop + f.duplicate + f.delay) { ++f.delayed; return UdpFate::Delay; }
    return UdpFate::Send;
}

struct Endpoint
{
    UdpLink link;
    std::vector<UdpMessage> got;
    size_t Reliable() const { size_t n = 0; for (const auto& m : got) n += m.reliable ? 1 : 0; return n; }
    std::vector<const UdpMessage*> ReliableOnly() const
    {
        std::vector<const UdpMessage*> out;
        for (const auto& m : got) if (m.reliable) out.push_back(&m);
        return out;
    }
};

void Open(Endpoint& e, const UdpLinkOptions& options, uint16_t port = 0)
{
    std::string error;
    const bool ok = e.link.Open("127.0.0.1", port, options, &error);
    if (!ok) std::printf("open failed: %s\n", error.c_str());
    CHECK(ok);
}

// A run-dependent high port, retried on conflict (another test or program).
uint16_t OpenFixed(UdpLink& link, const UdpLinkOptions& options)
{
    const uint16_t base = uint16_t(42000 + (GetCurrentProcessId() * 7919u + GetTickCount()) % 18000u);
    std::string error;
    for (unsigned i = 0; i < 64; ++i)
    {
        const uint16_t port = uint16_t(base + i * 37u);
        if (link.Open("127.0.0.1", port, options, &error)) return port;
    }
    std::printf("no free port near %u: %s\n", unsigned(base), error.c_str());
    CHECK(false);
    return 0;
}

void Step(std::initializer_list<Endpoint*> endpoints, uint32_t ms = 5)
{
    g_now += ms;
    for (Endpoint* e : endpoints)
        for (UdpMessage& m : e->link.Poll()) e->got.push_back(std::move(m));
}

template <class Done>
bool RunUntil(std::initializer_list<Endpoint*> endpoints, Done done, int maxSteps = 20000, uint32_t ms = 5)
{
    for (int i = 0; i < maxSteps; ++i)
    {
        if (done()) return true;
        Step(endpoints, ms);
        if ((i & 63) == 63) Sleep(0);
    }
    return done();
}

std::vector<uint8_t> Pattern(uint32_t index, uint32_t size)
{
    std::vector<uint8_t> v(size);
    for (uint32_t i = 0; i < size; ++i) v[i] = uint8_t(index * 131u + i * 7u + (i >> 8));
    if (size >= 4) { v[0] = uint8_t(index); v[1] = uint8_t(index >> 8); v[2] = uint8_t(index >> 16); v[3] = uint8_t(index >> 24); }
    return v;
}

// Sizes straddle the 1200-byte fragment boundary.
uint32_t SizeFor(uint32_t i)
{
    static const uint32_t sizes[] = {4, 17, 1199, 1200, 1201, 2400, 2401, 4000, 64, 900};
    return sizes[i % 10] + (i % 7);
}

bool Send(Endpoint& from, uint64_t to, uint32_t index)
{
    const auto m = Pattern(index, SizeFor(index));
    return from.link.SendReliable(to, m.data(), uint32_t(m.size()));
}

bool Matches(const UdpMessage& m, uint32_t index, uint64_t sender)
{
    return m.sender == sender && m.reliable && m.data == Pattern(index, SizeFor(index));
}

void Connect(Endpoint& a, Endpoint& b)
{
    const uint64_t id = a.link.AddPeer(0x7F000001, b.link.Port());
    CHECK(id == b.link.SelfId());
    CHECK(RunUntil({&a, &b}, [&] { return a.link.PeerAlive(b.link.SelfId()) && b.link.PeerAlive(a.link.SelfId()); }, 400));
}

// --- raw wire helpers ------------------------------------------------------

void Put16(std::vector<uint8_t>& b, uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void Put32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
void Put64(std::vector<uint8_t>& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (8 * i))); }
std::vector<uint8_t> Bytes(const char* text) { return std::vector<uint8_t>(text, text + std::strlen(text)); }
uint32_t Get32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t Get64(const uint8_t* p) { return uint64_t(Get32(p)) | uint64_t(Get32(p + 4)) << 32; }

std::vector<uint8_t> Header(uint8_t type, uint32_t src, uint32_t dst)
{
    std::vector<uint8_t> b;
    Put32(b, uw::Magic);
    b.push_back(uw::Version);
    b.push_back(type);
    Put16(b, 0);
    Put32(b, src);
    Put32(b, dst);
    return b;
}

std::vector<uint8_t> HelloPacket(uint8_t type, uint32_t src, uint32_t dst, uint64_t self, uint64_t you)
{
    auto b = Header(type, src, dst);
    Put64(b, self);
    Put64(b, you);
    Put32(b, uw::MaxMessageBytes);
    return b;
}

std::vector<uint8_t> DataPacket(uint32_t src, uint32_t dst, uint32_t seq, uint16_t index, uint16_t count, const char* text)
{
    auto b = Header(uw::Data, src, dst);
    Put32(b, seq);
    Put16(b, index);
    Put16(b, count);
    b.insert(b.end(), text, text + std::strlen(text));
    return b;
}

struct RawPeer
{
    SOCKET s = INVALID_SOCKET;
    uint16_t port = 0;
    uint64_t id = 0;
    sockaddr_in target{};

    explicit RawPeer(uint16_t targetPort)
    {
        s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        CHECK(s != INVALID_SOCKET);
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(0x7F000001);
        CHECK(bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0);
        int len = sizeof(local);
        CHECK(getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0);
        port = ntohs(local.sin_port);
        id = UdpPeerIdFromEndpoint(0x7F000001, port);
        u_long nonBlocking = 1;
        ioctlsocket(s, FIONBIO, &nonBlocking);
        target.sin_family = AF_INET;
        target.sin_port = htons(targetPort);
        target.sin_addr.s_addr = htonl(0x7F000001);
    }
    ~RawPeer() { closesocket(s); }

    void Send(const std::vector<uint8_t>& b)
    {
        CHECK(sendto(s, reinterpret_cast<const char*>(b.data()), int(b.size()), 0,
                     reinterpret_cast<const sockaddr*>(&target), sizeof(target)) == int(b.size()));
    }

    // Everything waiting. Loopback delivers within sendto in practice; allow
    // 20 ms of real time before concluding nothing was sent.
    std::vector<std::vector<uint8_t>> Drain()
    {
        std::vector<std::vector<uint8_t>> out;
        LARGE_INTEGER freq, start, now;
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&start);
        do
        {
            uint8_t buf[2048];
            for (;;)
            {
                const int n = recv(s, reinterpret_cast<char*>(buf), sizeof(buf), 0);
                if (n <= 0) break;
                out.emplace_back(buf, buf + n);
            }
            if (!out.empty()) break;
            Sleep(0);
            QueryPerformanceCounter(&now);
        } while ((now.QuadPart - start.QuadPart) * 1000 < freq.QuadPart * 20);
        return out;
    }

    // The latest datagram of a type, or empty.
    std::vector<uint8_t> Expect(uint8_t type)
    {
        std::vector<uint8_t> found;
        for (auto& d : Drain())
            if (d.size() >= uw::HeaderBytes && Get32(d.data()) == uw::Magic && d[5] == type) found = d;
        return found;
    }
};

// --- tests -----------------------------------------------------------------

void TestIds()
{
    const uint64_t a = UdpPeerIdFromEndpoint("127.0.0.1:27150");
    CHECK(a == 0xA1F07F0000016A0EULL);
    CHECK(a == UdpPeerIdFromEndpoint(0x7F000001, 27150));
    CHECK(a != UdpPeerIdFromEndpoint("127.0.0.1:27151"));
    CHECK(UdpPeerIdFromEndpoint("localhost:27150") == a);
    CHECK(UdpPeerIdFromEndpoint("  127.0.0.1:27150 ") == a);
    uint32_t ip = 0;
    uint16_t port = 0;
    CHECK(UdpEndpointFromPeerId(a, ip, port) && ip == 0x7F000001 && port == 27150);
    CHECK((a >> 56) == 0xA1);                         // never a Steam universe (0..5)
    CHECK(!UdpIsPeerId(0x0110000100000001ULL));       // a real individual SteamID64
    CHECK(!UdpIsPeerId(0) && UdpIsPeerId(a));
    CHECK(UdpPeerIdText(a) == "127.0.0.1:27150");
    CHECK(UdpPeerIdText(76561198000000000ULL) == "76561198000000000");
    for (const char* bad : {"", "127.0.0.1", "127.0.0.1:", "127.0.0.1:0", "127.0.0.1:65536", "256.0.0.1:5",
                            "1.2.3:4", "1.2.3.4.5:6", "abc:1", "127.0.0.1:27150x", "-1.0.0.1:5", "127.0.0.1:+5",
                            "0.0.0.0:27150"})
        CHECK(UdpPeerIdFromEndpoint(bad) == 0);
    CHECK(UdpPeerIdFromEndpoint(nullptr) == 0);
    CHECK(UdpPeerIdFromEndpoint(0x7F000001, 0) == 0 && UdpPeerIdFromEndpoint(0u, 5) == 0);
    CHECK(UdpParseAddress("0.0.0.0", ip) && ip == 0);
    // Injective: distinct endpoints never share an id.
    std::set<uint64_t> ids;
    for (uint32_t host : {0x7F000001u, 0x7F000002u, 0xC0A80001u, 0xC0A80101u, 0x0A000001u})
        for (uint32_t p : {1u, 2u, 27150u, 27151u, 65535u}) ids.insert(UdpPeerIdFromEndpoint(host, uint16_t(p)));
    CHECK(ids.size() == 25 && !ids.count(0));
}

void TestOpenAndBindErrors()
{
    LogCapture log;
    UdpLink a;
    const uint16_t port = OpenFixed(a, Options(0x11111111, &log));
    CHECK(a.IsOpen() && a.Port() == port && a.Incarnation() == 0x11111111);
    CHECK(a.SelfId() == UdpPeerIdFromEndpoint(0x7F000001, port));
    CHECK(a.AddPeer(a.SelfId()) == 0);                // never a peer of ourselves

    std::string error;
    CHECK(!a.Open("127.0.0.1", 0, Options(1), &error) && error.find("already open") != std::string::npos);
    UdpLink b;
    CHECK(!b.Open("127.0.0.1", port, Options(0x22222222), &error));
    CHECK(error.find("already in use") != std::string::npos);
    CHECK(!b.Open("300.0.0.1", 0, Options(0x22222222), &error) && error.find("not an IPv4") != std::string::npos);
    CHECK(!b.IsOpen() && b.SelfId() == 0);

    UdpLink c;   // default options: random incarnation, real clock
    CHECK(c.Open("127.0.0.1", 0, UdpLinkOptions{}, &error) && c.Incarnation() != 0 && error.empty());

    a.Close();
    CHECK(!a.IsOpen() && a.SelfId() == 0);
    CHECK(b.Open("127.0.0.1", port, Options(0x22222222), &error));   // the port is free again
}

void TestReliableInOrder()
{
    Endpoint a, b;
    Open(a, Options(0xA0000001));
    Open(b, Options(0xB0000001));
    const uint64_t bId = a.link.AddPeer(0x7F000001, b.link.Port());
    CHECK(bId == b.link.SelfId() && a.link.AddPeer(bId) == bId && a.link.Peers().size() == 1);

    // Before the handshake reliable messages wait, unreliable ones are refused.
    const uint8_t one = 1;
    CHECK(!a.link.SendUnreliable(bId, &one, 1));
    CHECK(!a.link.SendReliable(bId, &one, 0) && !a.link.SendReliable(0x1234, &one, 1));
    for (uint32_t i = 0; i < 120; ++i) CHECK(Send(a, bId, i));
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() >= 120; }, 4000));
    CHECK(b.got.size() == 120);
    for (uint32_t i = 0; i < 120; ++i) CHECK(Matches(b.got[i], i, a.link.SelfId()));

    // b learned a from its hello and answers over the same link.
    UdpPeerStats s;
    CHECK(b.link.PeerStats(a.link.SelfId(), s) && s.learned && s.connected && s.alive);
    CHECK(s.remoteIncarnation == 0xA0000001 && s.reliableRecv == 120);
    for (uint32_t i = 0; i < 50; ++i) CHECK(Send(b, a.link.SelfId(), 1000 + i));
    CHECK(RunUntil({&a, &b}, [&] { return a.got.size() >= 50; }, 4000));
    for (uint32_t i = 0; i < 50; ++i) CHECK(Matches(a.got[i], 1000 + i, bId));

    // Exactly once: nothing more arrives, and every fragment was acknowledged.
    CHECK(!RunUntil({&a, &b}, [&] { return b.got.size() != 120 || a.got.size() != 50; }, 400));
    CHECK(a.link.PeerStats(bId, s) && !s.learned && s.reliableSent == 120);
    CHECK(s.queuedBytes == 0 && s.queuedMessages == 0 && s.queuedFragments == 0 && s.inFlight == 0);
    CHECK(s.retransmits == 0 && s.rtoMs >= 100);
}

void TestLossyDelivery()
{
    Lossy fa{{0x9E3779B97F4A7C15ULL}, 30, 10, 15}, fb{{0xD1B54A32D192ED03ULL}, 30, 10, 15};
    UdpLinkOptions oa = Options(0xA0000002), ob = Options(0xB0000002);
    oa.filter = &LossyFilter; oa.filterContext = &fa;
    ob.filter = &LossyFilter; ob.filterContext = &fb;
    Endpoint a, b;
    Open(a, oa);
    Open(b, ob);
    // Both sides configured: simultaneous hellos under loss.
    const uint64_t bId = a.link.AddPeer(0x7F000001, b.link.Port());
    const uint64_t aId = b.link.AddPeer(0x7F000001, a.link.Port());

    constexpr uint32_t N = 200;
    for (uint32_t i = 0; i < N; ++i) { CHECK(Send(a, bId, i)); CHECK(Send(b, aId, 5000 + i)); }
    unsigned unreliableSent = 0;
    for (int i = 0; i < 20000 && (a.Reliable() < N || b.Reliable() < N); ++i)
    {
        if (i < 400 && a.link.PeerAlive(bId))
        {
            char text[32];
            const int n = std::snprintf(text, sizeof(text), "U%05u", unreliableSent);
            unreliableSent += a.link.SendUnreliable(bId, text, uint32_t(n)) ? 1 : 0;
        }
        Step({&a, &b});
        if ((i & 63) == 63) Sleep(0);
    }
    CHECK(a.Reliable() == N && b.Reliable() == N);
    // Flush every remaining retransmission and delayed duplicate: still exactly once.
    CHECK(!RunUntil({&a, &b}, [&] { return a.Reliable() != N || b.Reliable() != N; }, 1500));
    const auto atB = b.ReliableOnly(), atA = a.ReliableOnly();
    for (uint32_t i = 0; i < N; ++i)
    {
        CHECK(Matches(*atB[i], i, aId));
        CHECK(Matches(*atA[i], 5000 + i, bId));
    }
    // Unreliable traffic arrives intact or not at all.
    size_t unreliable = 0;
    for (const auto& m : b.got)
        if (!m.reliable) { ++unreliable; CHECK(m.sender == aId && m.data.size() == 6 && m.data[0] == 'U'); }
    CHECK(unreliableSent > 0 && unreliable > 0 && unreliable <= 2 * unreliableSent);

    CHECK(fa.dropped && fa.duplicated && fa.delayed && fb.dropped && fb.duplicated && fb.delayed);
    UdpPeerStats sa, sb;
    CHECK(a.link.PeerStats(bId, sa) && b.link.PeerStats(aId, sb));
    CHECK(sa.retransmits > 0 && sb.retransmits > 0 && sa.duplicates > 0 && sb.duplicates > 0);
    CHECK(sa.reliableSent == N && sa.reliableRecv == N && sa.queuedBytes == 0 && sb.queuedBytes == 0);
    CHECK(sa.resets == 0 && sb.resets == 0);
    std::printf("  lossy: a sent %u datagrams (%u dropped, %u duplicated, %u delayed), %llu retransmits, %llu duplicates "
                "suppressed at a, %zu/%u unreliable delivered\n",
                fa.seen, fa.dropped, fa.duplicated, fa.delayed, static_cast<unsigned long long>(sa.retransmits),
                static_cast<unsigned long long>(sa.duplicates), unreliable, unreliableSent);
}

void TestFragmentation()
{
    LogCapture log;
    Endpoint a, b;
    Open(a, Options(0xA0000003, &log));
    Open(b, Options(0xB0000003));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();

    UdpPeerStats s;
    auto drained = [&] { return a.link.PeerStats(bId, s) && s.queuedBytes == 0 && s.queuedFragments == 0; };
    auto big = Pattern(7, 200 * 1024);
    CHECK(a.link.SendReliable(bId, big.data(), uint32_t(big.size())));
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() == 1; }, 2000));
    CHECK(b.got[0].reliable && b.got[0].data == big);
    CHECK(RunUntil({&a, &b}, drained, 400));

    // Steam's reliable ceiling, 1 MiB, still arrives as one message ...
    auto max = Pattern(9, uw::MaxMessageBytes);
    CHECK(a.link.SendReliable(bId, max.data(), uint32_t(max.size())));
    CHECK(a.link.PeerStats(bId, s) && s.queuedFragments == uw::MaxFragments && s.inFlight == uw::Window);
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() == 2; }, 4000));
    CHECK(b.got[1].data == max);
    CHECK(RunUntil({&a, &b}, drained, 400));
    // ... one byte more is refused, and logged once.
    max.push_back(0);
    CHECK(!a.link.SendReliable(bId, max.data(), uint32_t(max.size())));
    CHECK(!a.link.SendReliable(bId, max.data(), uint32_t(max.size())));
    CHECK(log.Count("exceeds the 1048576-byte limit") == 1);
    CHECK(a.link.PeerStats(bId, s) && s.queuedBytes == 0 && s.reliableSent == 2);
}

void TestFragmentationUnderLoss()
{
    Lossy fa{{0x1234567887654321ULL}, 10, 5, 10}, fb{{0x0F1E2D3C4B5A6978ULL}, 10, 5, 10};
    UdpLinkOptions oa = Options(0xA0000004), ob = Options(0xB0000004);
    oa.filter = &LossyFilter; oa.filterContext = &fa;
    ob.filter = &LossyFilter; ob.filterContext = &fb;
    Endpoint a, b;
    Open(a, oa);
    Open(b, ob);
    const uint64_t bId = a.link.AddPeer(0x7F000001, b.link.Port());
    auto big = Pattern(3, 256 * 1024);
    CHECK(a.link.SendReliable(bId, big.data(), uint32_t(big.size())));
    const uint8_t tail[] = {'e', 'n', 'd'};
    CHECK(a.link.SendReliable(bId, tail, sizeof(tail)));
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() >= 2; }, 20000));
    CHECK(b.got.size() == 2 && b.got[0].data == big && b.got[1].data == std::vector<uint8_t>(tail, tail + 3));
}

void TestUnreliable()
{
    LogCapture log;
    Endpoint a, b;
    Open(a, Options(0xA0000005, &log));
    Open(b, Options(0xB0000005));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();

    const char hello[] = "pose";
    CHECK(a.link.SendUnreliable(bId, hello, 4));
    std::vector<uint8_t> full(uw::MaxUnreliablePayload, 0x5A);
    CHECK(a.link.SendUnreliable(bId, full.data(), uint32_t(full.size())));
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() == 2; }, 200));
    CHECK(!b.got[0].reliable && b.got[0].sender == a.link.SelfId());
    CHECK(b.got[0].data == std::vector<uint8_t>(hello, hello + 4) && b.got[1].data == full);

    full.push_back(0);   // one byte over the datagram limit: dropped, logged once
    CHECK(!a.link.SendUnreliable(bId, full.data(), uint32_t(full.size())));
    CHECK(!a.link.SendUnreliable(bId, full.data(), uint32_t(full.size())));
    CHECK(log.Count("exceeds the 1400-byte datagram limit") == 1);
    CHECK(!a.link.SendUnreliable(0x1234, hello, 4));   // unknown peer
    UdpPeerStats s;
    CHECK(a.link.PeerStats(bId, s) && s.unreliableSent == 2 && s.rejected == 2);
    CHECK(!RunUntil({&a, &b}, [&] { return b.got.size() != 2; }, 100));
}

void TestLearnOnReceive()
{
    LogCapture log;
    Endpoint b;
    Open(b, Options(0xB0000006, &log));
    const uint32_t inc = b.link.Incarnation();
    const uint64_t self = b.link.SelfId();
    RawPeer r(b.link.Port());

    // Foreign bytes, a wrong protocol version and data from an unknown endpoint
    // create nothing and deliver nothing.
    r.Send({'n', 'o', 't', ' ', 'a', 'i', 'm', 'p', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    auto wrongVersion = HelloPacket(uw::Hello, 0x1234, 0, r.id, self);
    wrongVersion[4] = uw::Version + 1;
    r.Send(wrongVersion);
    Step({&b});
    CHECK(b.link.Peers().empty() && b.got.empty());
    CHECK(log.Has("non-AIMP datagram") && log.Has("speaks UDP link protocol v2"));
    r.Drain();
    r.Send(DataPacket(0x1234, 0x5555, 0, 0, 1, "zz"));
    Step({&b});
    CHECK(b.link.Peers().empty() && b.got.empty());
    // ... but the unknown sender is invited to handshake again.
    auto invite = r.Expect(uw::Hello);
    CHECK(invite.size() == uw::HelloBytes && Get32(&invite[8]) == inc && Get32(&invite[12]) == 0x1234);
    CHECK(Get64(&invite[16]) == self && Get64(&invite[24]) == r.id);

    // A valid hello creates a learned peer and is answered with our incarnation.
    r.Send(HelloPacket(uw::Hello, 0x1234, 0, r.id, self));
    Step({&b});
    UdpPeerStats s;
    CHECK(b.link.HasPeer(r.id) && b.link.PeerStats(r.id, s) && s.learned && s.connected && s.remoteIncarnation == 0x1234);
    CHECK(log.Has("learned peer"));
    auto ack = r.Expect(uw::HelloAck);
    CHECK(ack.size() == uw::HelloBytes && Get32(&ack[8]) == inc && Get32(&ack[12]) == 0x1234);
    CHECK(Get64(&ack[16]) == self && Get64(&ack[24]) == r.id);

    // Data naming our incarnation is delivered once and acknowledged; the
    // duplicate is acknowledged again but not delivered.
    const auto hi = DataPacket(0x1234, inc, 0, 0, 1, "hi");
    r.Send(hi);
    Step({&b});
    CHECK(b.got.size() == 1 && b.got[0].sender == r.id && b.got[0].reliable && b.got[0].data == Bytes("hi"));
    auto dataAck = r.Expect(uw::Ack);
    CHECK(dataAck.size() == uw::AckBytes && Get32(&dataAck[16]) == 1);
    r.Send(hi);
    Step({&b});
    auto again = r.Expect(uw::Ack);
    CHECK(b.got.size() == 1 && again.size() == uw::AckBytes && Get32(&again[16]) == 1);
    CHECK(b.link.PeerStats(r.id, s) && s.duplicates == 1);

    // Fragments out of order: held (and selectively acked) until complete.
    r.Send(DataPacket(0x1234, inc, 2, 1, 2, "B"));
    Step({&b});
    CHECK(b.got.size() == 1);
    auto sack = r.Expect(uw::Ack);
    CHECK(sack.size() == uw::AckBytes && Get32(&sack[16]) == 1 && (Get32(&sack[20]) & 1u));   // seq 2: bit 0
    r.Send(DataPacket(0x1234, inc, 1, 0, 2, "A"));
    Step({&b});
    auto whole = r.Expect(uw::Ack);
    CHECK(b.got.size() == 2 && b.got[1].data == Bytes("AB"));
    CHECK(whole.size() == uw::AckBytes && Get32(&whole[16]) == 3);

    // Traffic addressed to another incarnation of ours is never delivered.
    r.Send(DataPacket(0x1234, inc ^ 1, 3, 0, 1, "no"));
    auto unreliable = Header(uw::Unreliable, 0x1234, inc);
    unreliable.push_back('u');
    r.Send(unreliable);
    Step({&b});
    CHECK(b.got.size() == 3 && !b.got[2].reliable && b.got[2].data == Bytes("u"));

    // A different incarnation does not replace a live one ...
    r.Send(HelloPacket(uw::Hello, 0x9999, 0, r.id, self));
    Step({&b});
    CHECK(b.link.PeerStats(r.id, s) && s.remoteIncarnation == 0x1234 && s.resets == 0);
    // ... but does once the current one has been quiet (a real restart).
    g_now += 1600;
    r.Send(HelloPacket(uw::Hello, 0x9999, 0, r.id, self));
    Step({&b});
    CHECK(b.link.PeerStats(r.id, s) && s.remoteIncarnation == 0x9999 && s.resets == 1 && s.connected);
    CHECK(log.Has("restarted"));

    // Bye drops the incarnation at once; it can never be adopted again, a new one can.
    r.Send(Header(uw::Bye, 0x9999, inc));
    Step({&b});
    CHECK(b.link.PeerStats(r.id, s) && !s.connected && !s.alive && s.resets == 2);
    r.Send(HelloPacket(uw::Hello, 0x9999, 0, r.id, self));
    Step({&b});
    CHECK(b.link.PeerStats(r.id, s) && !s.connected);
    r.Send(HelloPacket(uw::Hello, 0x7777, 0, r.id, self));
    Step({&b});
    CHECK(b.link.PeerStats(r.id, s) && s.connected && s.remoteIncarnation == 0x7777);

    // A strict link learns nothing from unknown hellos.
    UdpLinkOptions strict = Options(0xC0000006);
    strict.acceptUnknown = false;
    Endpoint c;
    Open(c, strict);
    RawPeer q(c.link.Port());
    q.Send(HelloPacket(uw::Hello, 0x4321, 0, q.id, c.link.SelfId()));
    Step({&c});
    CHECK(c.link.Peers().empty() && q.Drain().empty());
}

void TestLivenessAndRestart()
{
    LogCapture log;
    Endpoint a, b;
    Open(a, Options(0xA0000007, &log));
    Open(b, Options(0xB0000007));
    const uint16_t bPort = b.link.Port();
    Connect(a, b);
    const uint64_t bId = b.link.SelfId(), aId = a.link.SelfId();

    // b stops servicing its socket: a reports it dead after the timeout.
    for (int i = 0; i < 700; ++i) Step({&a});
    UdpPeerStats s;
    CHECK(!a.link.PeerAlive(bId) && a.link.PeerStats(bId, s) && s.connected && !s.alive && s.sinceRecvMs >= 3000);
    CHECK(log.Has("silent for"));
    // b resumes: alive again.
    CHECK(RunUntil({&a, &b}, [&] { return a.link.PeerAlive(bId); }, 200));
    CHECK(log.Has("answering again"));

    // A clean close says bye: a drops the incarnation at once.
    b.link.Close();
    Step({&a});
    CHECK(!a.link.PeerAlive(bId) && a.link.PeerStats(bId, s) && !s.connected && s.resets == 1);
    CHECK(log.Has("closed its link"));

    // A restart on the same port: a's queued messages wait for the new
    // incarnation, whose stream starts at sequence 0.
    for (uint32_t i = 0; i < 10; ++i) CHECK(Send(a, bId, 200 + i));
    Endpoint b2;
    Open(b2, Options(0xB0000077), bPort);
    CHECK(b2.link.SelfId() == bId);
    CHECK(RunUntil({&a, &b2}, [&] { return b2.got.size() >= 10; }, 2000));
    for (uint32_t i = 0; i < 10; ++i) CHECK(Matches(b2.got[i], 200 + i, aId));
    CHECK(Send(b2, aId, 300));
    CHECK(RunUntil({&a, &b2}, [&] { return !a.got.empty(); }, 400));
    CHECK(Matches(a.got[0], 300, bId));
    CHECK(a.link.PeerStats(bId, s) && s.alive && s.remoteIncarnation == 0xB0000077);
}

void TestUnconnectedExpiry()
{
    LogCapture log;
    Endpoint a;
    Open(a, Options(0xA0000009, &log));
    uint16_t port = 0;
    {
        UdpLink probe;   // a free port with nobody listening on it yet
        std::string error;
        CHECK(probe.Open("127.0.0.1", 0, Options(1), &error));
        port = probe.Port();
    }
    const uint64_t bId = a.link.AddPeer(0x7F000001, port);
    for (uint32_t i = 0; i < 5; ++i) CHECK(Send(a, bId, 600 + i));
    for (int i = 0; i < 300; ++i) Step({&a}, 50);   // 15 s unanswered
    for (uint32_t i = 0; i < 3; ++i) CHECK(Send(a, bId, 700 + i));
    for (int i = 0; i < 120; ++i) Step({&a}, 50);   // the first five pass 20 s
    UdpPeerStats s;
    CHECK(a.link.PeerStats(bId, s) && !s.connected && s.expired == 5 && s.queuedMessages == 3);
    CHECK(log.Count("has not answered") == 1);

    // The late peer receives only current traffic, as an unbroken stream.
    Endpoint b;
    Open(b, Options(0xB0000009), port);
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() >= 3; }, 400));
    CHECK(b.got.size() == 3);
    for (uint32_t i = 0; i < 3; ++i) CHECK(Matches(b.got[i], 700 + i, a.link.SelfId()));
    CHECK(!RunUntil({&a, &b}, [&] { return b.got.size() != 3; }, 200));
    // A connected peer's backlog never expires, however long it is silent.
    for (uint32_t i = 0; i < 4; ++i) CHECK(Send(a, bId, 800 + i));
    for (int i = 0; i < 600; ++i) Step({&a}, 50);   // 30 s; b is not servicing its socket
    CHECK(a.link.PeerStats(bId, s) && s.connected && !s.alive && s.expired == 5);
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() >= 7; }, 400));
    for (uint32_t i = 0; i < 4; ++i) CHECK(Matches(b.got[3 + i], 800 + i, a.link.SelfId()));
}

void TestCrashRestart()
{
    LogCapture log;
    Endpoint a, b;
    Open(a, Options(0xA0000008, &log));
    Open(b, Options(0xB0000008));
    const uint16_t bPort = b.link.Port();
    Connect(a, b);
    const uint64_t bId = b.link.SelfId(), aId = a.link.SelfId();
    for (uint32_t i = 0; i < 20; ++i) CHECK(Send(a, bId, i));
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() == 20; }, 400));

    // b dies without a bye and a new process binds the same port at once,
    // knowing nothing of a. a keeps addressing the dead incarnation.
    b.link.Close(false);
    Endpoint b2;
    Open(b2, Options(0xB0000088), bPort);
    for (uint32_t i = 0; i < 5; ++i) CHECK(Send(a, bId, 100 + i));
    // b2 never accepts the old incarnation's stream; it invites a to handshake,
    // and a accepts the new incarnation once the old one has been quiet.
    CHECK(RunUntil({&a, &b2}, [&] { UdpPeerStats s; return a.link.PeerStats(bId, s) && s.resets == 1 && s.connected; }, 1000));
    CHECK(log.Has("restarted"));
    CHECK(RunUntil({&a, &b2}, [&] { return b2.link.HasPeer(aId) && b2.link.PeerAlive(aId); }, 200));
    CHECK(b2.got.empty());
    for (uint32_t i = 0; i < 10; ++i) CHECK(Send(a, bId, 400 + i));
    CHECK(RunUntil({&a, &b2}, [&] { return b2.got.size() >= 10; }, 2000));
    CHECK(b2.got.size() == 10);
    for (uint32_t i = 0; i < 10; ++i) CHECK(Matches(b2.got[i], 400 + i, aId));
}

// --- twin link profile (net/link_profile.h) through two real links --------------

UdpLinkOptions Profiled(uint32_t incarnation, const link_profile::Profile& profile, LogCapture* log = nullptr)
{
    UdpLinkOptions o = Options(incarnation, log);
    o.profile = profile;
    return o;
}

link_profile::Profile Latency(uint32_t ms, uint32_t seed = 3)
{
    link_profile::Profile p;
    p.latencyMs = ms;
    p.seed = seed;
    return p;
}

size_t UnreliableCount(const Endpoint& e)
{
    size_t n = 0;
    for (const auto& m : e.got) n += m.reliable ? 0 : 1;
    return n;
}

void TestProfileLatency()
{
    Endpoint a, b;
    Open(a, Profiled(0xA0000010, Latency(60)));
    Open(b, Profiled(0xB0000010, Latency(60, 4)));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();
    b.got.clear();
    const uint64_t sentAt = g_now;
    CHECK(a.link.SendUnreliable(bId, "late", 4));
    CHECK(RunUntil({&a, &b}, [&] { return !b.got.empty(); }, 200, 1));
    CHECK(g_now - sentAt >= 60 && g_now - sentAt <= 62);
    CHECK(b.got[0].data == Bytes("late"));
    // The link's own round trip (pings and acks, both ways) sees both delays.
    UdpPeerStats s;
    CHECK(RunUntil({&a, &b}, [&] { return a.link.PeerStats(bId, s) && s.rttMs >= 115 && s.rttMs <= 140; }, 2000));
    UdpLinkProfileStats ps;
    CHECK(a.link.ProfileStats(ps) && ps.shaping && !ps.serviceThread && ps.shaper.held > 0 && ps.shaper.maxDelayMs == 60);
    CHECK(ps.profile.latencyMs == 60 && ps.shaper.lossDropped == 0);
}

void TestProfileLossReliable()
{
    link_profile::Profile p = Latency(20);
    p.lossPpm = 50000;   // 5 % of every datagram, both ways: data, acks, pings
    Endpoint a, b;
    Open(a, Profiled(0xA0000011, p));
    p.seed = 9;
    Open(b, Profiled(0xB0000011, p));
    const uint64_t bId = a.link.AddPeer(0x7F000001, b.link.Port());
    CHECK(RunUntil({&a, &b}, [&] { return a.link.PeerAlive(bId) && b.link.PeerAlive(a.link.SelfId()); }, 1000));
    // Unreliable traffic: lost datagrams are simply gone (~95 % arrive).
    for (unsigned i = 0; i < 2000; ++i)
    {
        char text[16];
        const int n = std::snprintf(text, sizeof(text), "U%05u", i);
        CHECK(a.link.SendUnreliable(bId, text, uint32_t(n)));
        Step({&a, &b});
    }
    RunUntil({&a, &b}, [&] { return false; }, 20);
    const size_t unreliable = UnreliableCount(b);
    CHECK(unreliable >= 1840 && unreliable <= 1960);
    // Reliable traffic: every message once, in order, late by a retransmission.
    constexpr uint32_t N = 300;
    for (uint32_t i = 0; i < N; ++i) CHECK(Send(a, bId, i));
    CHECK(RunUntil({&a, &b}, [&] { return b.Reliable() >= N; }, 20000));
    CHECK(!RunUntil({&a, &b}, [&] { return b.Reliable() != N; }, 600));
    const auto got = b.ReliableOnly();
    for (uint32_t i = 0; i < N; ++i) CHECK(Matches(*got[i], i, a.link.SelfId()));
    UdpPeerStats s;
    CHECK(RunUntil({&a, &b}, [&] { return a.link.PeerStats(bId, s) && s.queuedBytes == 0; }, 2000));
    CHECK(s.retransmits > 0 && s.resets == 0);
    UdpLinkProfileStats ps;
    CHECK(a.link.ProfileStats(ps) && ps.shaper.lossDropped > 0 && ps.shaper.lossDropped < ps.shaper.admitted / 10);
    std::printf("  profile loss: %zu/2000 unreliable delivered, %llu retransmits for %u reliable messages\n", unreliable,
                static_cast<unsigned long long>(s.retransmits), N);
}

void TestProfileRateCap()
{
    // 2048 kbit/s = Steam's 256 KiB/s: 256 KiB of reliable data takes ~1 s, and
    // waiting behind the pacer never counts as loss (no retransmission).
    link_profile::Profile p;
    p.rateKbps = 2048;
    p.seed = 5;
    Endpoint a, b;
    Open(a, Profiled(0xA0000012, p));
    Open(b, Options(0xB0000012));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();
    b.got.clear();
    const auto big = Pattern(11, 256 * 1024);
    const uint64_t start = g_now;
    CHECK(a.link.SendReliable(bId, big.data(), uint32_t(big.size())));
    CHECK(RunUntil({&a, &b}, [&] { return b.Reliable() == 1; }, 4000));
    const uint64_t took = g_now - start;
    CHECK(took >= 950 && took <= 1200);   // 219 fragments of <= 1224 bytes at 262144 B/s: ~1.02 s
    CHECK(b.ReliableOnly()[0]->data == big);
    UdpPeerStats s;
    CHECK(RunUntil({&a, &b}, [&] { return a.link.PeerStats(bId, s) && s.queuedBytes == 0; }, 400));
    CHECK(s.retransmits == 0);
    UdpLinkProfileStats ps;
    CHECK(a.link.ProfileStats(ps) && ps.shaper.maxBacklogMs >= 900 && ps.shaper.noDelayDropped == 0);
    std::printf("  profile rate: 256 KiB reliable in %llu ms at 2048 kbit/s, pacer queue up to %u ms, 0 retransmits\n",
                static_cast<unsigned long long>(took), ps.shaper.maxBacklogMs);
}

void TestProfileNoDelayDrops()
{
    // The pose stream's overload: 1000-byte unreliable datagrams every 5 ms
    // (~200 KB/s) through a 512 kbit/s (64 KiB/s) cap. What would wait more
    // than 200 ms behind the pacer is dropped, the rest arrives.
    link_profile::Profile p;
    p.rateKbps = 512;
    p.seed = 6;
    Endpoint a, b;
    Open(a, Profiled(0xA0000013, p));
    Open(b, Options(0xB0000013));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();
    b.got.clear();
    const std::vector<uint8_t> pose(1000, 0x33);
    for (int i = 0; i < 400; ++i)   // 2 s
    {
        CHECK(a.link.SendUnreliable(bId, pose.data(), uint32_t(pose.size())));   // a drop is not a failure
        Step({&a, &b});
    }
    RunUntil({&a, &b}, [&] { return false; }, 100);
    const size_t delivered = UnreliableCount(b);
    // 2 s x 65536 B/s / 1016 B, plus up to 200 ms that were queued: ~129..142.
    CHECK(delivered >= 115 && delivered <= 150);
    UdpLinkProfileStats ps;
    CHECK(a.link.ProfileStats(ps) && ps.shaper.noDelayDropped == 400 - delivered);
    // Every pose datagram that was not dropped arrived (pings may still wait).
    CHECK(ps.shaper.maxBacklogMs <= 220 && ps.maxHeld > 0);
    std::printf("  profile NoDelay: %zu/400 pose datagrams through a 512 kbit/s cap, %llu dropped\n", delivered,
                static_cast<unsigned long long>(ps.shaper.noDelayDropped));
}

void TestProfileReliableQueueCap()
{
    // Steam's send buffer: SendReliable fails while this many bytes wait.
    LogCapture log;
    link_profile::Profile p;
    p.maxReliableQueue = 131072;
    p.rateKbps = 512;
    Endpoint a, b;
    Open(a, Profiled(0xA0000014, p, &log));
    Open(b, Options(0xB0000014));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();
    b.got.clear();
    const auto m = Pattern(12, 60000);
    CHECK(a.link.SendReliable(bId, m.data(), uint32_t(m.size())));
    CHECK(a.link.SendReliable(bId, m.data(), uint32_t(m.size())));
    CHECK(!a.link.SendReliable(bId, m.data(), uint32_t(m.size())));   // 180000 > 131072
    CHECK(log.Has("reliable backlog"));
    UdpPeerStats s;
    CHECK(RunUntil({&a, &b}, [&] { return b.Reliable() == 2 && a.link.PeerStats(bId, s) && s.queuedBytes == 0; }, 2000));
    CHECK(a.link.SendReliable(bId, m.data(), uint32_t(m.size())));      // room again
    // Without the cap the link's own 8 MiB backlog applies again.
    CHECK(a.link.SetProfile(link_profile::Profile{}));
    for (int i = 0; i < 4; ++i) CHECK(a.link.SendReliable(bId, m.data(), uint32_t(m.size())));
    CHECK(RunUntil({&a, &b}, [&] { return b.Reliable() == 7; }, 2000));
}

void TestProfileUnreliableMax()
{
    LogCapture log;
    link_profile::Profile p;
    p.unreliableMax = link_profile::kSteamUnreliableMax;
    Endpoint a, b;
    Open(a, Profiled(0xA0000015, p, &log));
    Open(b, Options(0xB0000015));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();
    b.got.clear();
    std::vector<uint8_t> d(1200, 7);
    CHECK(a.link.SendUnreliable(bId, d.data(), uint32_t(d.size())));
    d.push_back(0);   // passes the twins' own 1400-byte limit, fails on Steam
    CHECK(!a.link.SendUnreliable(bId, d.data(), uint32_t(d.size())));
    CHECK(log.Count("exceeds the 1200-byte datagram limit (twin link profile: Steam's unreliable limit)") == 1);
    CHECK(RunUntil({&a, &b}, [&] { return b.got.size() == 1; }, 100) && b.got[0].data.size() == 1200);
    UdpLinkProfileStats ps;
    CHECK(a.link.ProfileStats(ps) && ps.oversizeRefused == 1 && !ps.shaping);   // a size limit alone shapes nothing
}

void TestProfileOutage()
{
    Endpoint a, b;
    Open(a, Options(0xA0000017));
    Open(b, Options(0xB0000017));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId(), aId = a.link.SelfId();
    b.got.clear();
    CHECK(a.link.Outage(1500));
    const uint64_t start = g_now;
    CHECK(Send(a, bId, 77));
    CHECK(a.link.SendUnreliable(bId, "lost", 4));
    CHECK(!RunUntil({&a, &b}, [&] { return !b.got.empty(); }, 280));   // 1.4 s: nothing gets through
    CHECK(RunUntil({&a, &b}, [&] { return b.Reliable() == 1; }, 1000));
    CHECK(g_now - start >= 1500 && Matches(b.got.back(), 77, aId) && UnreliableCount(b) == 0);
    UdpPeerStats s;
    CHECK(a.link.PeerStats(bId, s) && s.retransmits > 0 && s.alive);
    UdpLinkProfileStats ps;
    CHECK(a.link.ProfileStats(ps) && ps.shaper.outageDropped > 0 && ps.outageRemainingMs == 0 && !ps.shaping);
    CHECK(b.link.PeerAlive(aId));   // shorter than the 3 s liveness timeout
}

void TestProfileRuntimeChange()
{
    // A route change on a running link: +80 ms one way from now, then back.
    Endpoint a, b;
    Open(a, Options(0xA0000018));
    Open(b, Options(0xB0000018));
    Connect(a, b);
    const uint64_t bId = b.link.SelfId();
    auto timeOne = [&](const char* text) {
        b.got.clear();
        const uint64_t sentAt = g_now;
        CHECK(a.link.SendUnreliable(bId, text, uint32_t(std::strlen(text))));
        CHECK(RunUntil({&a, &b}, [&] { return !b.got.empty(); }, 300, 1));
        return g_now - sentAt;
    };
    CHECK(timeOne("now") <= 1);
    CHECK(a.link.SetProfile(Latency(80)));
    const uint64_t slow = timeOne("route");
    CHECK(slow >= 80 && slow <= 82);
    CHECK(a.link.SetProfile(link_profile::Profile{}));
    CHECK(timeOne("back") <= 1);
}

void TestProfileServiceThread()
{
    // The real clock, and the sender never polls again after sending: the 1 ms
    // release thread puts the delayed datagram on the wire (the game polls once
    // per frame; Steam's own thread sends between frames).
    UdpLinkOptions oa;
    oa.incarnation = 0xA0000016;
    oa.profile = Latency(30);
    oa.serviceThread = true;
    UdpLinkOptions ob;
    ob.incarnation = 0xB0000016;
    UdpLink a, b;
    std::string error;
    CHECK(a.Open("127.0.0.1", 0, oa, &error) && b.Open("127.0.0.1", 0, ob, &error));
    const uint64_t bId = a.AddPeer(0x7F000001, b.Port());
    const ULONGLONG deadline = GetTickCount64() + 3000;
    while (!(a.PeerAlive(bId) && b.PeerAlive(a.SelfId())) && GetTickCount64() < deadline)
    {
        a.Poll();
        b.Poll();
        Sleep(1);
    }
    CHECK(a.PeerAlive(bId) && b.PeerAlive(a.SelfId()));
    UdpLinkProfileStats ps;
    CHECK(a.ProfileStats(ps) && ps.serviceThread && ps.shaping);
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    CHECK(a.SendUnreliable(bId, "thread", 6));
    bool got = false;
    double ms = 0;
    while (!got && ms < 1000)
    {
        for (const auto& m : b.Poll()) got = got || (!m.reliable && m.data == Bytes("thread"));
        QueryPerformanceCounter(&t1);
        ms = double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(freq.QuadPart);
        if (!got) Sleep(1);
    }
    CHECK(got && ms >= 29.0 && ms <= 300.0);
    a.Close();   // joins the thread
    CHECK(!a.IsOpen() && !a.ProfileStats(ps));
    std::printf("  profile thread: a 30 ms datagram arrived after %.1f ms without the sender polling\n", ms);
}

} // namespace

int main()
{
    struct { const char* name; void (*run)(); } tests[] = {
        {"ids", TestIds},
        {"open_and_bind_errors", TestOpenAndBindErrors},
        {"reliable_in_order", TestReliableInOrder},
        {"lossy_delivery", TestLossyDelivery},
        {"fragmentation", TestFragmentation},
        {"fragmentation_under_loss", TestFragmentationUnderLoss},
        {"unreliable", TestUnreliable},
        {"learn_on_receive", TestLearnOnReceive},
        {"liveness_and_restart", TestLivenessAndRestart},
        {"unconnected_expiry", TestUnconnectedExpiry},
        {"crash_restart", TestCrashRestart},
        {"profile_latency", TestProfileLatency},
        {"profile_loss_reliable", TestProfileLossReliable},
        {"profile_rate_cap", TestProfileRateCap},
        {"profile_nodelay_drops", TestProfileNoDelayDrops},
        {"profile_reliable_queue_cap", TestProfileReliableQueueCap},
        {"profile_unreliable_max", TestProfileUnreliableMax},
        {"profile_outage", TestProfileOutage},
        {"profile_runtime_change", TestProfileRuntimeChange},
        {"profile_service_thread", TestProfileServiceThread},
    };
    LARGE_INTEGER freq, begin, end;
    QueryPerformanceFrequency(&freq);
    double total = 0.0;
    for (const auto& t : tests)
    {
        QueryPerformanceCounter(&begin);
        t.run();
        QueryPerformanceCounter(&end);
        const double ms = double(end.QuadPart - begin.QuadPart) * 1000.0 / double(freq.QuadPart);
        total += ms;
        std::printf("  %-26s ok  %7.1f ms\n", t.name, ms);
    }
    std::printf("udp_link: all tests passed in %.0f ms\n", total);
    return 0;
}
