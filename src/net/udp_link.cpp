#include "net/udp_link.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <random>
#include <thread>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace aimp {
namespace {

using namespace udp_wire;

void Put16(uint8_t* p, uint16_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void Put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
void Put64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = uint8_t(v >> (8 * i)); }
uint16_t Get16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t Get32(const uint8_t* p) { uint32_t v = 0; for (int i = 3; i >= 0; --i) v = (v << 8) | p[i]; return v; }
uint64_t Get64(const uint8_t* p) { uint64_t v = 0; for (int i = 7; i >= 0; --i) v = (v << 8) | p[i]; return v; }

// Sequence numbers compare modulo 2^32.
int32_t SeqDiff(uint32_t a, uint32_t b) { return int32_t(a - b); }

uint64_t DefaultClockMs()
{
    static const LONGLONG freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return uint64_t(now.QuadPart / freq) * 1000 + uint64_t(now.QuadPart % freq) * 1000 / uint64_t(freq);
}

uint32_t RandomIncarnation()
{
    uint64_t x = 0;
    try { std::random_device rd; x = (uint64_t(rd()) << 32) | rd(); } catch (...) {}
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    x ^= uint64_t(t.QuadPart) ^ (uint64_t(GetCurrentProcessId()) << 20);
    x += 0x9E3779B97F4A7C15ULL;   // splitmix64 finaliser
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    x ^= x >> 31;
    const uint32_t r = uint32_t(x ^ (x >> 32));
    return r ? r : 1;
}

// The local address the routing table picks toward remote (a connected UDP
// socket sends nothing). Winsock must already be started.
uint32_t LocalAddressToward(uint32_t remote)
{
    uint32_t ip = 0;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    to.sin_addr.s_addr = htonl(remote);
    if (connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0)
    {
        sockaddr_in local{};
        int len = sizeof(local);
        if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0)
            ip = ntohl(local.sin_addr.s_addr);
    }
    closesocket(s);
    return ip;
}

const char* SkipSpace(const char* s) { while (*s == ' ' || *s == '\t') ++s; return s; }

// Digits only, no sign, value <= max. Advances s past the digits.
bool ParseNumber(const char*& s, uint32_t max, uint32_t& out)
{
    if (*s < '0' || *s > '9') return false;
    uint32_t v = 0;
    int digits = 0;
    while (*s >= '0' && *s <= '9')
    {
        if (++digits > 5) return false;
        v = v * 10 + uint32_t(*s++ - '0');
    }
    if (v > max) return false;
    out = v;
    return true;
}

bool ParseAddressPrefix(const char*& s, uint32_t& ip)
{
    if (_strnicmp(s, "localhost", 9) == 0) { s += 9; ip = 0x7F000001; return true; }
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
    {
        uint32_t octet = 0;
        if (i && *s++ != '.') return false;
        if (!ParseNumber(s, 255, octet)) return false;
        v = (v << 8) | octet;
    }
    ip = v;
    return true;
}

struct OutFragment
{
    uint32_t seq = 0;
    uint16_t index = 0, count = 0;
    std::vector<uint8_t> payload;
    uint64_t enqueuedMs = 0, firstSentMs = 0, deadlineMs = 0;
    uint16_t transmissions = 0;
    bool     acked = false;
};

struct InSlot
{
    bool     present = false;
    uint16_t index = 0, count = 0;
    std::vector<uint8_t> payload;
};

struct Peer
{
    uint64_t    id = 0;
    uint32_t    ip = 0;
    uint16_t    port = 0;
    sockaddr_in addr{};
    bool        learned = false;

    uint32_t remoteInc = 0;          // 0 until a hello exchange with the current remote incarnation
    uint32_t closedInc = 0;          // the incarnation that said bye; never adopted again
    bool     heard = false;
    uint64_t lastRecvMs = 0;
    bool     wasAlive = false, lost = false;
    uint64_t lostAtMs = 0;
    uint64_t nextHelloMs = 0;
    uint32_t hellosSent = 0;
    uint64_t nextPingMs = 0, nextStaleHelloMs = 0;
    uint32_t pingNonce = 0;
    bool     idWarned = false, backlogWarned = false, expiryWarned = false;

    // Reliable send: unacked fragments in sequence order; front() is the base.
    uint32_t nextSeq = 0;
    std::deque<OutFragment> out;
    uint32_t queuedBytes = 0, queuedMessages = 0;

    // Reliable receive: slots indexed by seq % Window, then reassembly.
    uint32_t recvNext = 0;
    std::vector<InSlot> window = std::vector<InSlot>(Window);
    std::vector<uint8_t> assembly;
    uint16_t assemblyCount = 0, assemblyNext = 0;
    bool     ackPending = false;

    // RFC 6298 estimator.
    bool     rttValid = false;
    double   srtt = 0.0, rttvar = 0.0;
    uint32_t rto = 0;

    UdpPeerStats stats;
};

} // namespace

// ---------------------------------------------------------------------------
// Identity helpers
// ---------------------------------------------------------------------------

uint64_t UdpPeerIdFromEndpoint(uint32_t ipv4, uint16_t port)
{
    if (!ipv4 || !port) return 0;
    return kUdpPeerIdTag | (uint64_t(ipv4) << 16) | port;
}

uint64_t UdpPeerIdFromEndpoint(const char* ipPort)
{
    uint32_t ip = 0;
    uint16_t port = 0;
    return UdpParseEndpoint(ipPort, ip, port) ? UdpPeerIdFromEndpoint(ip, port) : 0;
}

bool UdpEndpointFromPeerId(uint64_t id, uint32_t& ipv4, uint16_t& port)
{
    if ((id & 0xFFFF000000000000ULL) != kUdpPeerIdTag) return false;
    ipv4 = uint32_t(id >> 16);
    port = uint16_t(id);
    return ipv4 != 0 && port != 0;
}

bool UdpParseAddress(const char* text, uint32_t& ipv4)
{
    if (!text) return false;
    const char* s = SkipSpace(text);
    uint32_t ip = 0;
    if (!ParseAddressPrefix(s, ip) || *SkipSpace(s)) return false;
    ipv4 = ip;
    return true;
}

bool UdpParseEndpoint(const char* text, uint32_t& ipv4, uint16_t& port)
{
    if (!text) return false;
    const char* s = SkipSpace(text);
    uint32_t ip = 0, p = 0;
    if (!ParseAddressPrefix(s, ip) || *s++ != ':' || !ParseNumber(s, 65535, p) || !p || *SkipSpace(s))
        return false;
    ipv4 = ip;
    port = uint16_t(p);
    return true;
}

std::string UdpEndpointText(uint32_t ipv4, uint16_t port)
{
    char buf[32];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%u.%u.%u.%u:%u", (ipv4 >> 24) & 255, (ipv4 >> 16) & 255,
                (ipv4 >> 8) & 255, ipv4 & 255, unsigned(port));
    return buf;
}

std::string UdpPeerIdText(uint64_t id)
{
    uint32_t ip = 0;
    uint16_t port = 0;
    if (UdpEndpointFromPeerId(id, ip, port)) return UdpEndpointText(ip, port);
    char buf[32];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%llu", static_cast<unsigned long long>(id));
    return buf;
}

// ---------------------------------------------------------------------------
// Link
// ---------------------------------------------------------------------------

struct UdpLink::Impl
{
    mutable std::mutex mutex;
    UdpLinkOptions options;
    SOCKET   sock = INVALID_SOCKET;
    bool     wsa = false;
    uint16_t port = 0;
    uint64_t selfId = 0;
    uint32_t incarnation = 0;
    std::vector<std::unique_ptr<Peer>> peers;
    std::vector<UdpMessage> inbox;
    std::vector<uint8_t> rx = std::vector<uint8_t>(65536);
    std::vector<uint8_t> tx = std::vector<uint8_t>(DataHeaderBytes + MaxUnreliablePayload);

    struct Held { uint64_t releaseMs; uint64_t peer; sockaddr_in addr; std::vector<uint8_t> bytes; };
    std::vector<Held> held;   // UdpFate::Delay

    // Twin link profile (net/link_profile.h): datagrams the shaper delayed,
    // in release order, plus the few it took out of that order.
    struct Shaped { uint64_t releaseUs; uint64_t peer; sockaddr_in addr; std::vector<uint8_t> bytes; };
    link_profile::Shaper shaper;
    std::deque<Shaped>  shaped;
    std::vector<Shaped> reordered;
    uint32_t maxShaped = 0;
    uint64_t oversizeRefused = 0;
    uint64_t lastDepartMs = 0;         // when the last transmitted datagram left the pacer
    uint32_t baseMaxQueuedBytes = 0;   // options.maxQueuedBytes before a profile cap
    bool     closing = false;          // Close(): the bye and the flush are never shaped
    std::thread       service;         // releases delayed datagrams every millisecond
    std::atomic<bool> serviceStop{false};

    bool     foreignWarned = false, versionWarned = false, protocolWarned = false;
    bool     oversizeWarned = false, tooLargeWarned = false, learnCapWarned = false;
    uint64_t nextUnknownHelloMs = 0, nextSocketErrorLogMs = 0;

    uint64_t Now() const { return options.clock ? options.clock(options.clockContext) : DefaultClockMs(); }

    uint32_t UnreliableLimit() const
    {
        return options.profile.unreliableMax ? (std::min)(options.profile.unreliableMax, MaxUnreliablePayload)
                                             : MaxUnreliablePayload;
    }

    void ApplyProfile(const link_profile::Profile& profile)
    {
        options.profile = profile;
        options.maxQueuedBytes = profile.maxReliableQueue ? profile.maxReliableQueue : baseMaxQueuedBytes;
        shaper.Configure(profile, port);
        if (options.serviceThread && profile.Shaping()) StartService();
    }

    // Caller holds the mutex; the thread waits for it before its first pass.
    // A high-resolution waitable timer keeps the 1 ms pace even where the
    // process's timer-resolution request is ignored (hidden twin windows on
    // Windows 11); Sleep(1) is the fallback.
    void StartService()
    {
        if (service.joinable()) return;
        serviceStop.store(false, std::memory_order_release);
        service = std::thread([this] {
            HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
            while (!serviceStop.load(std::memory_order_acquire))
            {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (sock != INVALID_SOCKET && (!shaped.empty() || !reordered.empty())) ReleaseShaped(Now());
                }
                LARGE_INTEGER due;
                due.QuadPart = -10000;   // 1 ms, relative
                if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(timer, 50);
                else
                    Sleep(1);
            }
            if (timer) CloseHandle(timer);
        });
    }

    // Caller must NOT hold the mutex (the thread takes it every pass).
    void StopService()
    {
        if (!service.joinable()) return;
        serviceStop.store(true, std::memory_order_release);
        service.join();
        serviceStop.store(false, std::memory_order_release);
    }

    void ReleaseShaped(uint64_t now)
    {
        const uint64_t nowUs = now * 1000;
        while (!shaped.empty() && shaped.front().releaseUs <= nowUs)
        {
            const Shaped& s = shaped.front();
            RawSend(Find(s.peer), s.addr, s.bytes.data(), s.bytes.size(), now);
            shaped.pop_front();
        }
        for (size_t i = 0; i < reordered.size();)
        {
            if (reordered[i].releaseUs > nowUs) { ++i; continue; }
            const Shaped& s = reordered[i];
            RawSend(Find(s.peer), s.addr, s.bytes.data(), s.bytes.size(), now);
            reordered.erase(reordered.begin() + ptrdiff_t(i));
        }
    }

    void Log(int level, const char* fmt, ...) const
    {
        if (!options.log) return;
        char text[512];
        va_list args;
        va_start(args, fmt);
        _vsnprintf_s(text, sizeof(text), _TRUNCATE, fmt, args);
        va_end(args);
        options.log(options.logContext, level, text);
    }

    std::string Name(const Peer& p) const { return UdpEndpointText(p.ip, p.port); }

    Peer* Find(uint64_t id) const
    {
        for (const auto& p : peers) if (p->id == id) return p.get();
        return nullptr;
    }

    Peer* FindAddr(uint32_t ip, uint16_t port) const { return Find(UdpPeerIdFromEndpoint(ip, port)); }

    Peer* Create(uint32_t ip, uint16_t peerPort, bool learned)
    {
        auto p = std::make_unique<Peer>();
        p->id = UdpPeerIdFromEndpoint(ip, peerPort);
        p->ip = ip;
        p->port = peerPort;
        p->addr.sin_family = AF_INET;
        p->addr.sin_port = htons(peerPort);
        p->addr.sin_addr.s_addr = htonl(ip);
        p->learned = learned;
        p->rto = options.initialRtoMs;
        peers.push_back(std::move(p));
        return peers.back().get();
    }

    bool Alive(const Peer& p, uint64_t now) const
    {
        return p.remoteInc && p.heard && now - p.lastRecvMs < options.timeoutMs;
    }

    size_t Header(uint8_t* b, uint8_t type, uint32_t dst) const
    {
        Put32(b, Magic);
        b[4] = Version;
        b[5] = type;
        Put16(b + 6, 0);
        Put32(b + 8, incarnation);
        Put32(b + 12, dst);
        return HeaderBytes;
    }

    bool RawSend(Peer* p, const sockaddr_in& addr, const uint8_t* bytes, size_t n, uint64_t now)
    {
        const int sent = sendto(sock, reinterpret_cast<const char*>(bytes), int(n), 0,
                                reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
        if (sent == int(n))
        {
            if (p) { ++p->stats.datagramsSent; p->stats.bytesSent += n; }
            return true;
        }
        const int error = WSAGetLastError();
        if (now >= nextSocketErrorLogMs)
        {
            nextSocketErrorLogMs = now + 5000;
            Log(1, "sendto %s failed (WSA error %d); the reliable layer retransmits",
                UdpEndpointText(ntohl(addr.sin_addr.s_addr), ntohs(addr.sin_port)).c_str(), error);
        }
        return false;
    }

    // Every datagram goes through the optional test filter, then the twin
    // link profile.
    bool Transmit(Peer* p, const sockaddr_in& addr, const uint8_t* bytes, size_t n, uint64_t now)
    {
        lastDepartMs = now;
        UdpFate fate = UdpFate::Send;
        if (options.filter)
        {
            const uint64_t id = p ? p->id : UdpPeerIdFromEndpoint(ntohl(addr.sin_addr.s_addr), ntohs(addr.sin_port));
            fate = options.filter(options.filterContext, id, bytes, n);
        }
        switch (fate)
        {
        case UdpFate::Drop:
            if (p) ++p->stats.filtered;
            return true;
        case UdpFate::Delay:
            held.push_back({now + options.filterDelayMs, p ? p->id : 0, addr, std::vector<uint8_t>(bytes, bytes + n)});
            return true;
        case UdpFate::Duplicate:
            Emit(p, addr, bytes, n, now);
            return Emit(p, addr, bytes, n, now);
        default:
            return Emit(p, addr, bytes, n, now);
        }
    }

    // A shaped link decides each datagram's fate: sent now, held until its
    // release time, or lost (loss, outage, a NoDelay datagram behind too long
    // a pacer queue). A lost datagram still "left": the caller sees success,
    // as with a real network.
    bool Emit(Peer* p, const sockaddr_in& addr, const uint8_t* bytes, size_t n, uint64_t now)
    {
        const uint64_t nowUs = now * 1000;
        if (closing || !shaper.Active(nowUs)) return RawSend(p, addr, bytes, n, now);
        const auto d = shaper.Admit(nowUs, n, n > 5 && bytes[5] == Unreliable);
        lastDepartMs = (std::max)(lastDepartMs, (d.departUs + 999) / 1000);
        using V = link_profile::Shaper::Verdict;
        if (d.verdict == V::Send) return RawSend(p, addr, bytes, n, now);
        if (d.verdict != V::Hold) return true;
        Shaped s{d.releaseUs, p ? p->id : 0, addr, std::vector<uint8_t>(bytes, bytes + n)};
        if (d.reordered) reordered.push_back(std::move(s));
        else shaped.push_back(std::move(s));
        maxShaped = (std::max)(maxShaped, uint32_t(shaped.size() + reordered.size()));
        return true;
    }

    bool Transmit(Peer& p, const uint8_t* bytes, size_t n, uint64_t now) { return Transmit(&p, p.addr, bytes, n, now); }

    void SendHello(Peer* p, const sockaddr_in& addr, uint8_t type, uint32_t dst, uint64_t now)
    {
        uint8_t b[HelloBytes];
        Header(b, type, dst);
        Put64(b + 16, selfId);
        Put64(b + 24, UdpPeerIdFromEndpoint(ntohl(addr.sin_addr.s_addr), ntohs(addr.sin_port)));
        Put32(b + 32, MaxMessageBytes);
        Transmit(p, addr, b, sizeof(b), now);
    }

    void SendHello(Peer& p, uint8_t type, uint64_t now) { SendHello(&p, p.addr, type, p.remoteInc, now); }

    void SendAck(Peer& p, uint64_t now)
    {
        uint8_t b[AckBytes] = {};
        Header(b, Ack, p.remoteInc);
        Put32(b + HeaderBytes, p.recvNext);
        uint32_t sack[8] = {};
        for (uint32_t k = 1; k < Window; ++k)
            if (p.window[(p.recvNext + k) % Window].present)
                sack[(k - 1) >> 5] |= 1u << ((k - 1) & 31);
        for (int i = 0; i < 8; ++i) Put32(b + HeaderBytes + 4 + 4 * i, sack[i]);
        Transmit(p, b, sizeof(b), now);
        p.ackPending = false;
    }

    void SendPing(Peer& p, uint64_t now)
    {
        uint8_t b[PingBytes];
        Header(b, Ping, p.remoteInc);
        Put32(b + HeaderBytes, ++p.pingNonce);
        Put32(b + HeaderBytes + 4, uint32_t(now));
        Transmit(p, b, sizeof(b), now);
    }

    void SendFragment(Peer& p, const OutFragment& f, uint64_t now)
    {
        uint8_t* b = tx.data();
        Header(b, Data, p.remoteInc);
        Put32(b + HeaderBytes, f.seq);
        Put16(b + HeaderBytes + 4, f.index);
        Put16(b + HeaderBytes + 6, f.count);
        std::memcpy(b + DataHeaderBytes, f.payload.data(), f.payload.size());
        Transmit(p, b, DataHeaderBytes + f.payload.size(), now);
    }

    // Sends never-sent fragments inside the window and retransmits expired
    // ones. The window is counted from the oldest unacked fragment, which is
    // never ahead of the receiver's next expected sequence number, so the
    // receiver always has a slot for whatever arrives.
    void Pump(Peer& p, uint64_t now)
    {
        if (!p.remoteInc || p.out.empty()) return;
        unsigned budget = 64;   // retransmissions per pass; a long stall must not burst the whole window
        uint32_t position = 0;
        for (OutFragment& f : p.out)
        {
            if (position++ >= (options.profile.reliableWindow ? options.profile.reliableWindow : Window)) break;
            if (f.acked) continue;
            const bool first = f.transmissions == 0;
            if (!first)
            {
                if (now < f.deadlineMs || !budget) continue;
                --budget;
                ++p.stats.retransmits;
            }
            SendFragment(p, f, now);
            // A shaped link's pacer may hold the fragment: time it from when it
            // leaves, so queueing never looks like loss (unshaped: now).
            const uint64_t sentAt = (std::max)(now, lastDepartMs);
            if (first) f.firstSentMs = sentAt;
            if (f.transmissions < 0xFFFF) ++f.transmissions;
            const unsigned shift = (std::min)(unsigned(f.transmissions - 1), 3u);
            f.deadlineMs = sentAt + (std::min)(uint64_t(p.rto) << shift, uint64_t(options.maxRtoMs));
        }
    }

    void Sample(Peer& p, uint32_t rtt)
    {
        if (!p.rttValid)
        {
            p.srtt = rtt;
            p.rttvar = rtt / 2.0;
            p.rttValid = true;
        }
        else
        {
            p.rttvar = 0.75 * p.rttvar + 0.25 * std::fabs(p.srtt - rtt);
            p.srtt = 0.875 * p.srtt + 0.125 * rtt;
        }
        const double rto = p.srtt + (std::max)(4.0 * p.rttvar, 10.0);
        p.rto = (std::min)((std::max)(uint32_t(rto + 0.5), options.minRtoMs), options.maxRtoMs);
    }

    void Reset(Peer& p)
    {
        p.remoteInc = 0;
        p.out.clear();
        p.queuedBytes = p.queuedMessages = 0;
        p.nextSeq = 0;
        p.recvNext = 0;
        for (InSlot& s : p.window) { s.present = false; s.payload.clear(); }
        p.assembly.clear();
        p.assemblyCount = p.assemblyNext = 0;
        p.ackPending = false;
        p.rttValid = false;
        p.srtt = p.rttvar = 0.0;
        p.rto = options.initialRtoMs;
        p.nextHelloMs = 0;
        p.hellosSent = 0;
        p.wasAlive = p.lost = false;
        p.backlogWarned = false;
        ++p.stats.resets;
    }

    // Nothing queued while unconnected has been on the wire, so the survivors
    // are renumbered from the same base and the receiver -- which still
    // expects that base -- sees an unbroken sequence.
    void ExpireUnconnected(Peer& p, uint64_t now)
    {
        const uint32_t limit = options.unconnectedExpiryMs;
        if (!limit || p.remoteInc || p.out.empty() || now - p.out.front().enqueuedMs < limit) return;
        const uint32_t base = p.out.front().seq;
        unsigned dropped = 0;
        while (!p.out.empty() && now - p.out.front().enqueuedMs >= limit)
        {
            const OutFragment& f = p.out.front();
            p.queuedBytes -= uint32_t(f.payload.size());
            if (f.index + 1 == f.count) { --p.queuedMessages; ++dropped; }
            p.out.pop_front();
        }
        uint32_t seq = base;
        for (OutFragment& f : p.out) f.seq = seq++;
        p.nextSeq = seq;
        p.stats.expired += dropped;
        if (!p.expiryWarned)
        {
            p.expiryWarned = true;
            Log(1, "%s has not answered for %u ms: dropped %u queued reliable message(s), as a Steam session "
                   "that cannot connect would (further expiries are counted)", Name(p).c_str(), limit, dropped);
        }
    }

    void Adopt(Peer& p, uint32_t inc, uint64_t now)
    {
        p.remoteInc = inc;
        p.expiryWarned = false;
        p.nextPingMs = now + options.keepaliveMs;
        Log(0, "peer %s connected (id %llu, incarnation %08x)", Name(p).c_str(),
            static_cast<unsigned long long>(p.id), inc);
    }

    // Hello/HelloAck: adopt the sender's incarnation, or decide it is stale.
    bool AcceptIncarnation(Peer& p, uint32_t inc, uint64_t now)
    {
        if (inc == p.remoteInc) return true;
        if (inc == p.closedInc) return false;
        if (p.remoteInc)
        {
            if (p.heard && now - p.lastRecvMs < options.restartQuietMs) return false;
            Log(1, "peer %s restarted (incarnation %08x -> %08x); its reliable stream starts over",
                Name(p).c_str(), p.remoteInc, inc);
            Reset(p);
        }
        Adopt(p, inc, now);
        return true;
    }

    // Both ends must agree on IDs: the client's host authority is computed from
    // udp_peer, the host's from its own bind address.
    void CheckIdentity(Peer& p, uint64_t declaredSelf, uint64_t declaredUs)
    {
        if (p.idWarned) return;
        if (declaredSelf != p.id)
        {
            p.idWarned = true;
            Log(1, "peer at %s calls itself %s (id %llu); its traffic is attributed to id %llu. "
                   "Set that instance's [net] udp_bind to the address this side uses for it.",
                Name(p).c_str(), UdpPeerIdText(declaredSelf).c_str(),
                static_cast<unsigned long long>(declaredSelf), static_cast<unsigned long long>(p.id));
        }
        if (declaredUs != selfId)
        {
            p.idWarned = true;
            Log(1, "peer %s reaches us as %s (id %llu) but our id is %s (%llu); set [net] udp_bind to the "
                   "address the peer uses so host authority agrees on both sides",
                Name(p).c_str(), UdpPeerIdText(declaredUs).c_str(), static_cast<unsigned long long>(declaredUs),
                UdpPeerIdText(selfId).c_str(), static_cast<unsigned long long>(selfId));
        }
    }

    void ProtocolError(Peer& p, const char* what)
    {
        ++p.stats.rejected;
        if (protocolWarned) return;
        protocolWarned = true;
        Log(2, "protocol error from %s: %s (further errors are counted, not logged)", Name(p).c_str(), what);
    }

    void Assemble(Peer& p, const InSlot& s)
    {
        if (s.index == 0)
        {
            if (p.assemblyCount) ProtocolError(p, "fragment run interrupted");
            p.assembly.clear();
            p.assemblyCount = s.count;
            p.assemblyNext = 0;
        }
        else if (!p.assemblyCount || s.index != p.assemblyNext || s.count != p.assemblyCount)
        {
            ProtocolError(p, "fragment out of order");
            p.assembly.clear();
            p.assemblyCount = p.assemblyNext = 0;
            return;
        }
        p.assembly.insert(p.assembly.end(), s.payload.begin(), s.payload.end());
        if (++p.assemblyNext < p.assemblyCount) return;
        UdpMessage m;
        m.sender = p.id;
        m.reliable = true;
        m.data.swap(p.assembly);
        inbox.push_back(std::move(m));
        ++p.stats.reliableRecv;
        p.assembly.clear();
        p.assemblyCount = p.assemblyNext = 0;
    }

    void OnData(Peer& p, const uint8_t* b, size_t n)
    {
        if (n <= DataHeaderBytes) { ProtocolError(p, "empty data fragment"); return; }
        const uint32_t seq = Get32(b + HeaderBytes);
        const uint16_t index = Get16(b + HeaderBytes + 4);
        const uint16_t count = Get16(b + HeaderBytes + 6);
        const size_t size = n - DataHeaderBytes;
        if (!count || count > MaxFragments || index >= count || size > FragmentPayload)
        {
            ProtocolError(p, "malformed data fragment");
            return;
        }
        p.ackPending = true;   // duplicates are acked too: our previous ack may have been lost
        const int32_t ahead = SeqDiff(seq, p.recvNext);
        if (ahead < 0) { ++p.stats.duplicates; return; }
        if (ahead >= int32_t(Window)) { ++p.stats.rejected; return; }
        InSlot& slot = p.window[seq % Window];
        if (slot.present) { ++p.stats.duplicates; return; }
        slot.present = true;
        slot.index = index;
        slot.count = count;
        slot.payload.assign(b + DataHeaderBytes, b + n);
        for (;;)
        {
            InSlot& next = p.window[p.recvNext % Window];
            if (!next.present) break;
            next.present = false;
            ++p.recvNext;
            Assemble(p, next);
        }
    }

    void OnAck(Peer& p, const uint8_t* body, uint64_t now)
    {
        const uint32_t cumulative = Get32(body);
        if (SeqDiff(cumulative, p.nextSeq) > 0) { ++p.stats.rejected; return; }   // never assigned
        uint32_t sack[8];
        for (int i = 0; i < 8; ++i) sack[i] = Get32(body + 4 + 4 * i);
        bool sampled = false;
        uint32_t newest = 0;
        for (OutFragment& f : p.out)
        {
            if (f.acked) continue;
            const int32_t d = SeqDiff(f.seq, cumulative);
            bool acked = d < 0;
            if (!acked)
            {
                if (d > int32_t(Window)) break;
                if (d >= 1)
                {
                    const uint32_t bit = uint32_t(d - 1);
                    acked = ((sack[bit >> 5] >> (bit & 31)) & 1u) != 0;
                }
            }
            if (!acked) continue;
            f.acked = true;
            // Karn: only a fragment sent exactly once yields an RTT sample.
            if (f.transmissions == 1)
            {
                const uint32_t rtt = uint32_t(now - f.firstSentMs);
                if (!sampled || rtt < newest) newest = rtt;
                sampled = true;
            }
        }
        if (sampled) Sample(p, newest);
        while (!p.out.empty() && p.out.front().acked)
        {
            const OutFragment& f = p.out.front();
            p.queuedBytes -= uint32_t(f.payload.size());
            if (f.index + 1 == f.count) --p.queuedMessages;
            p.out.pop_front();
        }
        if (!p.queuedBytes) p.backlogWarned = false;
        Pump(p, now);
    }

    void Receive(const uint8_t* b, size_t n, const sockaddr_in& from, uint64_t now)
    {
        const uint32_t ip = ntohl(from.sin_addr.s_addr);
        const uint16_t fromPort = ntohs(from.sin_port);
        if (n < HeaderBytes || Get32(b) != Magic)
        {
            if (!foreignWarned)
            {
                foreignWarned = true;
                Log(1, "ignoring non-AIMP datagram from %s (further ones are ignored silently)",
                    UdpEndpointText(ip, fromPort).c_str());
            }
            return;
        }
        if (b[4] != Version)
        {
            if (!versionWarned)
            {
                versionWarned = true;
                Log(2, "%s speaks UDP link protocol v%u, we speak v%u -- ignoring it; install the same build on both ends",
                    UdpEndpointText(ip, fromPort).c_str(), unsigned(b[4]), unsigned(Version));
            }
            return;
        }
        const uint8_t type = b[5];
        const uint32_t src = Get32(b + 8), dst = Get32(b + 12);
        if (!src || src == incarnation) return;   // every sender has one; ours means we heard ourselves

        Peer* p = FindAddr(ip, fromPort);
        if (!p)
        {
            const bool handshake = n >= HelloBytes && (type == Hello || (type == HelloAck && dst == incarnation));
            if (!handshake || !options.acceptUnknown)
            {
                // An endpoint speaking our protocol that we do not know -- most
                // likely we restarted and it still addresses our previous
                // incarnation. A hello lets it handshake again.
                if (options.acceptUnknown && type != Hello && type != HelloAck && type != Bye && now >= nextUnknownHelloMs)
                {
                    nextUnknownHelloMs = now + options.helloIntervalMs;
                    SendHello(nullptr, from, Hello, src, now);
                }
                return;
            }
            unsigned learned = 0;
            for (const auto& q : peers) learned += q->learned ? 1u : 0u;
            if (learned >= options.maxLearnedPeers)
            {
                if (!learnCapWarned)
                {
                    learnCapWarned = true;
                    Log(1, "ignoring hello from %s: already %u learned peers", UdpEndpointText(ip, fromPort).c_str(), learned);
                }
                return;
            }
            p = Create(ip, fromPort, true);
            Log(0, "learned peer %s (id %llu) from its hello", Name(*p).c_str(), static_cast<unsigned long long>(p->id));
        }
        ++p->stats.datagramsRecv;
        p->stats.bytesRecv += n;

        if (type == Hello || type == HelloAck)
        {
            if (n < HelloBytes) { ProtocolError(*p, "short hello"); return; }
            if (type == HelloAck && dst != incarnation) return;   // answers an older incarnation of ours
            if (!AcceptIncarnation(*p, src, now)) return;
            p->heard = true;
            p->lastRecvMs = now;
            CheckIdentity(*p, Get64(b + 16), Get64(b + 24));
            if (type == Hello) SendHello(*p, HelloAck, now);
            Pump(*p, now);
            return;
        }
        if (dst != incarnation)
        {
            // Addressed to an older incarnation of ours: make it handshake again.
            if (type != Bye && now >= p->nextStaleHelloMs)
            {
                p->nextStaleHelloMs = now + options.helloIntervalMs;
                SendHello(*p, Hello, now);
            }
            return;
        }
        if (!p->remoteInc)
        {
            // It names our incarnation, so it has heard our hello; its own
            // hello or ack was lost or is still in flight.
            if (src == p->closedInc || type == Bye) return;
            Adopt(*p, src, now);
        }
        else if (src != p->remoteInc)
            return;   // a previous incarnation's leftovers
        p->heard = true;
        p->lastRecvMs = now;

        switch (type)
        {
        case Data:
            OnData(*p, b, n);
            break;
        case Ack:
            if (n >= AckBytes) OnAck(*p, b + HeaderBytes, now);
            else ProtocolError(*p, "short ack");
            break;
        case Unreliable:
            if (n > HeaderBytes)
            {
                UdpMessage m;
                m.sender = p->id;
                m.data.assign(b + HeaderBytes, b + n);
                inbox.push_back(std::move(m));
                ++p->stats.unreliableRecv;
            }
            break;
        case Ping:
            if (n >= PingBytes)
            {
                uint8_t r[PingBytes];
                Header(r, Pong, p->remoteInc);
                std::memcpy(r + HeaderBytes, b + HeaderBytes, 8);
                Transmit(*p, r, sizeof(r), now);
            }
            break;
        case Pong:
            // Only the latest ping measures the link; answers to older pings
            // after a stall would report the stall, not the round trip.
            if (n >= PingBytes && Get32(b + HeaderBytes) == p->pingNonce)
            {
                const uint32_t rtt = uint32_t(now) - Get32(b + HeaderBytes + 4);
                if (rtt < 60000) Sample(*p, rtt);
            }
            break;
        case Bye:
            Log(0, "peer %s closed its link (incarnation %08x)", Name(*p).c_str(), src);
            Reset(*p);
            p->closedInc = src;
            break;
        default:
            ProtocolError(*p, "unknown datagram type");
            break;
        }
    }

    void Update()
    {
        if (sock == INVALID_SOCKET) return;
        const uint64_t now = Now();
        if (!shaped.empty() || !reordered.empty()) ReleaseShaped(now);
        for (int guard = 0; guard < 4096; ++guard)
        {
            sockaddr_in from{};
            int fromLen = sizeof(from);
            const int got = recvfrom(sock, reinterpret_cast<char*>(rx.data()), int(rx.size()), 0,
                                     reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (got < 0)
            {
                const int error = WSAGetLastError();
                if (error == WSAEWOULDBLOCK) break;
                // ICMP port-unreachable echoes of our own sends, and oversize
                // datagrams, are per-datagram noise; keep draining.
                if (error == WSAECONNRESET || error == WSAENETRESET || error == WSAEMSGSIZE) continue;
                if (now >= nextSocketErrorLogMs)
                {
                    nextSocketErrorLogMs = now + 5000;
                    Log(2, "recvfrom failed (WSA error %d)", error);
                }
                break;
            }
            if (fromLen < int(sizeof(sockaddr_in)) || from.sin_family != AF_INET) continue;
            Receive(rx.data(), size_t(got), from, now);
        }
        for (const auto& up : peers)
        {
            Peer& p = *up;
            if (p.ackPending && p.remoteInc) SendAck(p, now);
            if (!p.remoteInc)
            {
                ExpireUnconnected(p, now);
                if (now >= p.nextHelloMs)
                {
                    SendHello(p, Hello, now);
                    p.nextHelloMs = now + options.helloIntervalMs * (p.hellosSent < 20 ? 1u : 4u);
                    ++p.hellosSent;
                }
            }
            else
            {
                Pump(p, now);
                if (now >= p.nextPingMs)
                {
                    SendPing(p, now);
                    p.nextPingMs = now + options.keepaliveMs;
                }
            }
            const bool alive = Alive(p, now);
            if (p.wasAlive && !alive && p.remoteInc)
            {
                p.lost = true;
                p.lostAtMs = now;
                Log(1, "peer %s silent for %llu ms; link reported dead until it answers", Name(p).c_str(),
                    static_cast<unsigned long long>(now - p.lastRecvMs));
            }
            else if (!p.wasAlive && alive && p.lost)
            {
                p.lost = false;
                Log(0, "peer %s answering again after %llu ms", Name(p).c_str(),
                    static_cast<unsigned long long>(now - p.lostAtMs));
            }
            p.wasAlive = alive;
        }
        if (!held.empty())
        {
            std::vector<Held> due;
            for (size_t i = 0; i < held.size();)
            {
                if (held[i].releaseMs <= now) { due.push_back(std::move(held[i])); held.erase(held.begin() + i); }
                else ++i;
            }
            for (const Held& h : due) RawSend(Find(h.peer), h.addr, h.bytes.data(), h.bytes.size(), now);
        }
    }

    void Close(bool notifyPeers)
    {
        if (sock != INVALID_SOCKET)
        {
            // What a shaped link still holds is already "on the wire": it goes
            // out now, ahead of the bye, which is never delayed or lost.
            closing = true;
            const uint64_t now = Now();
            for (const Shaped& s : shaped) RawSend(Find(s.peer), s.addr, s.bytes.data(), s.bytes.size(), now);
            for (const Shaped& s : reordered) RawSend(Find(s.peer), s.addr, s.bytes.data(), s.bytes.size(), now);
            shaped.clear();
            reordered.clear();
            if (notifyPeers)
            {
                for (const auto& p : peers)
                {
                    if (!p->remoteInc) continue;
                    uint8_t b[HeaderBytes];
                    Header(b, Bye, p->remoteInc);
                    Transmit(*p, b, sizeof(b), now);
                }
            }
            closesocket(sock);
            sock = INVALID_SOCKET;
            closing = false;
        }
        if (wsa) { WSACleanup(); wsa = false; }
        peers.clear();
        inbox.clear();
        held.clear();
        shaped.clear();
        reordered.clear();
        shaper = link_profile::Shaper{};
        maxShaped = 0;
        oversizeRefused = 0;
        selfId = 0;
        port = 0;
        incarnation = 0;
        foreignWarned = versionWarned = protocolWarned = oversizeWarned = tooLargeWarned = learnCapWarned = false;
    }
};

UdpLink::UdpLink() : m(std::make_unique<Impl>()) {}

UdpLink::~UdpLink() { Close(); }

bool UdpLink::Open(const char* bindIp, uint16_t port, const UdpLinkOptions& options, std::string* error)
{
    std::lock_guard<std::mutex> lock(m->mutex);
    char text[256];
    if (m->sock != INVALID_SOCKET)
    {
        _snprintf_s(text, sizeof(text), _TRUNCATE, "link already open on port %u", unsigned(m->port));
        if (error) *error = text;
        return false;
    }
    // Every failure below releases what this call acquired.
    auto fail = [&](const char* fmt, auto... args) {
        _snprintf_s(text, sizeof(text), _TRUNCATE, fmt, args...);
        if (error) *error = text;
        if (m->sock != INVALID_SOCKET) { closesocket(m->sock); m->sock = INVALID_SOCKET; }
        if (m->wsa) { WSACleanup(); m->wsa = false; }
        return false;
    };

    const char* bindText = bindIp && *bindIp ? bindIp : "0.0.0.0";
    uint32_t ip = 0;
    if (!UdpParseAddress(bindText, ip)) return fail("udp_bind '%s' is not an IPv4 address", bindText);

    WSADATA wsaData;
    const int startup = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (startup != 0) return fail("WSAStartup failed (error %d)", startup);
    m->wsa = true;
    m->options = options;

    m->sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (m->sock == INVALID_SOCKET) return fail("socket() failed (WSA error %d)", WSAGetLastError());

    // Exclusive: a second instance on the same port must fail loudly, never
    // share or steal the first one's datagrams.
    BOOL exclusive = TRUE;
    setsockopt(m->sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = htonl(ip);
    if (bind(m->sock, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) == SOCKET_ERROR)
    {
        const int e = WSAGetLastError();
        const std::string where = UdpEndpointText(ip, port);
        if (e == WSAEADDRINUSE)
            return fail("cannot bind %s: port already in use (another game instance or program holds it; "
                        "give each instance its own [net] udp_port)", where.c_str());
        if (e == WSAEADDRNOTAVAIL)
            return fail("cannot bind %s: address not available on this machine (check [net] udp_bind)", where.c_str());
        if (e == WSAEACCES)
            return fail("cannot bind %s: access denied (port reserved by Windows or blocked; try another [net] udp_port)",
                        where.c_str());
        return fail("cannot bind %s (WSA error %d)", where.c_str(), e);
    }

    u_long nonBlocking = 1;
    if (ioctlsocket(m->sock, FIONBIO, &nonBlocking) != 0)
        return fail("cannot make the socket non-blocking (WSA error %d)", WSAGetLastError());

    // Windows reports an ICMP port-unreachable for an earlier send as a
    // WSAECONNRESET from recvfrom. Peers that are not up yet are normal here.
    BOOL reportReset = FALSE;
    DWORD returned = 0;
    WSAIoctl(m->sock, SIO_UDP_CONNRESET, &reportReset, sizeof(reportReset), nullptr, 0, &returned, nullptr, nullptr);

    const int buffer = int(options.socketBufferBytes);
    setsockopt(m->sock, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));
    setsockopt(m->sock, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));

    sockaddr_in bound{};
    int boundLen = sizeof(bound);
    if (getsockname(m->sock, reinterpret_cast<sockaddr*>(&bound), &boundLen) != 0)
        return fail("getsockname failed (WSA error %d)", WSAGetLastError());
    m->port = ntohs(bound.sin_port);

    uint32_t idIp = ip;
    if (!idIp && options.peerHintIp) idIp = LocalAddressToward(options.peerHintIp);
    if (!idIp) idIp = 0x7F000001;
    m->selfId = UdpPeerIdFromEndpoint(idIp, m->port);
    m->incarnation = options.incarnation ? options.incarnation : RandomIncarnation();
    m->baseMaxQueuedBytes = options.maxQueuedBytes;
    m->ApplyProfile(options.profile);
    if (error) error->clear();
    return true;
}

void UdpLink::Close(bool notifyPeers)
{
    m->StopService();   // before the lock: the release thread takes it every pass
    std::lock_guard<std::mutex> lock(m->mutex);
    m->Close(notifyPeers);
}

bool UdpLink::IsOpen() const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    return m->sock != INVALID_SOCKET;
}

uint64_t UdpLink::SelfId() const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    return m->selfId;
}

uint16_t UdpLink::Port() const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    return m->port;
}

uint32_t UdpLink::Incarnation() const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    return m->incarnation;
}

uint64_t UdpLink::AddPeer(uint32_t ipv4, uint16_t port)
{
    std::lock_guard<std::mutex> lock(m->mutex);
    const uint64_t id = UdpPeerIdFromEndpoint(ipv4, port);
    if (!id || m->sock == INVALID_SOCKET || id == m->selfId) return 0;
    if (Peer* p = m->Find(id)) { p->learned = false; return id; }
    m->Create(ipv4, port, false);
    return id;
}

uint64_t UdpLink::AddPeer(uint64_t peerId)
{
    uint32_t ip = 0;
    uint16_t port = 0;
    return UdpEndpointFromPeerId(peerId, ip, port) ? AddPeer(ip, port) : 0;
}

bool UdpLink::HasPeer(uint64_t peerId) const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    return m->Find(peerId) != nullptr;
}

std::vector<uint64_t> UdpLink::Peers() const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    std::vector<uint64_t> out;
    for (const auto& p : m->peers) out.push_back(p->id);
    return out;
}

std::vector<uint64_t> UdpLink::ConnectedPeers() const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    std::vector<uint64_t> out;
    for (const auto& p : m->peers) if (p->remoteInc) out.push_back(p->id);
    return out;
}

bool UdpLink::SendReliable(uint64_t peer, const void* data, uint32_t size)
{
    std::lock_guard<std::mutex> lock(m->mutex);
    if (m->sock == INVALID_SOCKET || !data || !size) return false;
    Peer* p = m->Find(peer);
    if (!p) return false;
    if (size > MaxMessageBytes)
    {
        if (!m->tooLargeWarned)
        {
            m->tooLargeWarned = true;
            m->Log(2, "reliable message of %u bytes exceeds the %u-byte limit; refused", size, MaxMessageBytes);
        }
        ++p->stats.rejected;
        return false;
    }
    if (uint64_t(p->queuedBytes) + size > m->options.maxQueuedBytes)
    {
        if (!p->backlogWarned)
        {
            p->backlogWarned = true;
            m->Log(1, "reliable backlog to %s is full (%u bytes unacknowledged); refusing sends until it drains",
                   m->Name(*p).c_str(), p->queuedBytes);
        }
        ++p->stats.rejected;
        return false;
    }
    const auto* bytes = static_cast<const uint8_t*>(data);
    const uint16_t count = uint16_t((size + FragmentPayload - 1) / FragmentPayload);
    const uint64_t now = m->Now();
    for (uint16_t i = 0; i < count; ++i)
    {
        OutFragment f;
        f.seq = p->nextSeq++;
        f.index = i;
        f.count = count;
        f.enqueuedMs = now;
        const uint32_t offset = uint32_t(i) * FragmentPayload;
        f.payload.assign(bytes + offset, bytes + offset + (std::min)(FragmentPayload, size - offset));
        p->out.push_back(std::move(f));
    }
    p->queuedBytes += size;
    ++p->queuedMessages;
    ++p->stats.reliableSent;
    m->Pump(*p, now);
    return true;
}

bool UdpLink::SendUnreliable(uint64_t peer, const void* data, uint32_t size)
{
    std::lock_guard<std::mutex> lock(m->mutex);
    if (m->sock == INVALID_SOCKET || !data || !size) return false;
    Peer* p = m->Find(peer);
    if (!p) return false;
    const uint32_t limit = m->UnreliableLimit();
    if (size > limit)
    {
        if (!m->oversizeWarned)
        {
            m->oversizeWarned = true;
            m->Log(1, "unreliable message of %u bytes exceeds the %u-byte datagram limit%s; dropped "
                      "(further drops are counted, not logged)", size, limit,
                   limit < MaxUnreliablePayload ? " (twin link profile: Steam's unreliable limit)" : "");
        }
        ++p->stats.rejected;
        ++m->oversizeRefused;
        return false;
    }
    if (!p->remoteInc) return false;   // nothing to wait in: unreliable traffic needs a live link
    uint8_t* b = m->tx.data();
    m->Header(b, Unreliable, p->remoteInc);
    std::memcpy(b + HeaderBytes, data, size);
    ++p->stats.unreliableSent;
    return m->Transmit(*p, b, HeaderBytes + size, m->Now());
}

void UdpLink::Update()
{
    std::lock_guard<std::mutex> lock(m->mutex);
    m->Update();
}

std::vector<UdpMessage> UdpLink::Poll()
{
    std::lock_guard<std::mutex> lock(m->mutex);
    m->Update();
    std::vector<UdpMessage> out;
    out.swap(m->inbox);
    return out;
}

bool UdpLink::PeerAlive(uint64_t peer) const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    const Peer* p = m->Find(peer);
    return p && m->Alive(*p, m->Now());
}

bool UdpLink::PeerStats(uint64_t peer, UdpPeerStats& out) const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    const Peer* p = m->Find(peer);
    if (!p) return false;
    const uint64_t now = m->Now();
    out = p->stats;
    out.id = p->id;
    out.ip = p->ip;
    out.port = p->port;
    out.learned = p->learned;
    out.connected = p->remoteInc != 0;
    out.alive = m->Alive(*p, now);
    out.remoteIncarnation = p->remoteInc;
    out.sinceRecvMs = p->heard ? uint32_t((std::min)(now - p->lastRecvMs, uint64_t(UINT32_MAX - 1))) : UINT32_MAX;
    out.rttMs = p->rttValid ? uint32_t(p->srtt + 0.5) : 0;
    out.rttVarMs = p->rttValid ? uint32_t(p->rttvar + 0.5) : 0;
    out.rtoMs = p->rto;
    out.queuedMessages = p->queuedMessages;
    out.queuedBytes = p->queuedBytes;
    out.queuedFragments = uint32_t(p->out.size());
    out.inFlight = 0;
    for (const OutFragment& f : p->out) out.inFlight += (f.transmissions && !f.acked) ? 1u : 0u;
    return true;
}

bool UdpLink::SetProfile(const link_profile::Profile& profile)
{
    std::lock_guard<std::mutex> lock(m->mutex);
    if (m->sock == INVALID_SOCKET) return false;
    m->ApplyProfile(profile);
    return true;
}

bool UdpLink::Outage(uint32_t ms)
{
    std::lock_guard<std::mutex> lock(m->mutex);
    if (m->sock == INVALID_SOCKET) return false;
    m->shaper.Outage(m->Now() * 1000, ms);
    return true;
}

bool UdpLink::ProfileStats(UdpLinkProfileStats& out) const
{
    std::lock_guard<std::mutex> lock(m->mutex);
    if (m->sock == INVALID_SOCKET) return false;
    const uint64_t nowUs = m->Now() * 1000;
    out = UdpLinkProfileStats{};
    out.shaping = m->shaper.Active(nowUs);
    out.serviceThread = m->service.joinable();
    out.profile = m->options.profile;
    out.shaper = m->shaper.stats();
    out.backlogMs = m->shaper.BacklogMs(nowUs);
    out.heldNow = uint32_t(m->shaped.size() + m->reordered.size());
    out.maxHeld = m->maxShaped;
    out.outageRemainingMs = m->shaper.OutageRemainingMs(nowUs);
    out.oversizeRefused = m->oversizeRefused;
    return true;
}

} // namespace aimp
