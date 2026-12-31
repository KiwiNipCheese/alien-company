// The Steam branch of SteamTransport (src/net/transport.cpp) against a fake
// ISteamNetworking005 that follows the documented Steamworks limits
// (partner.steamgames.com/doc/api/ISteamNetworking): unreliable sends are at
// most 1200 bytes, reliable messages up to 1 MB, ReadP2PPacket truncates into a
// short buffer and still dequeues, GetP2PSessionState fills Valve's 20-byte
// P2PSessionState_t. No Steam, no game: steam_api.dll lookups and the Steam
// registry key are redirected to in-process fakes before transport.cpp is
// compiled into this test.
//
// The twin testbed never runs this branch ([net] transport = udp), so these are
// the only checks of the code path two real PCs use.
#include <windows.h>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

namespace fake {

constexpr uint32_t kUnreliableMax = 1200;          // EP2PSend 0/1: "can't be bigger than 1200 bytes"
constexpr uint32_t kReliableMax = 1024 * 1024;      // EP2PSend 2/3: "up to 1MB"
constexpr uint32_t kAccount = 12345;

// Valve's layout: four uint8, two int32, uint32, uint16, packed 8 (Windows
// VALVE_CALLBACK_PACK_LARGE) -> 20 bytes including tail padding.
struct ValveSessionState
{
    uint8_t  connectionActive, connecting, sessionError, usingRelay;
    int32_t  bytesQueuedForSend, packetsQueuedForSend;
    uint32_t remoteIP;
    uint16_t remotePort;
};
static_assert(sizeof(ValveSessionState) == 20, "Valve's P2PSessionState_t is 20 bytes");

struct Packet { uint64_t sender = 0; int channel = 0; std::vector<uint8_t> data; };

// Slot order of ISteamNetworking005; MSVC x86 virtual calls are __thiscall,
// CSteamID by value is the same 8 stack bytes as uint64_t.
class Networking
{
public:
    virtual bool SendP2PPacket(uint64_t peer, const void* data, uint32_t size, int type, int channel)
    {
        ++sendCalls;
        if (!peer || !data || !size) return false;
        if (type <= 1 && size > kUnreliableMax) { ++rejectedUnreliable; return false; }
        if (size > kReliableMax) { ++rejectedReliable; return false; }
        if (type >= 2 && queuedBytes + size > queueLimit) { ++rejectedQueueFull; return false; }
        Packet p; p.sender = peer; p.channel = channel;
        p.data.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        sent.push_back(std::move(p));
        if (type >= 2) queuedBytes += size;
        return true;
    }
    virtual bool IsP2PPacketAvailable(uint32_t* size, int channel)
    {
        ++availableCalls;
        for (const Packet& p : inbox)
            if (p.channel == channel) { if (size) *size = uint32_t(p.data.size()); return true; }
        if (size) *size = 0;
        return false;
    }
    virtual bool ReadP2PPacket(void* dest, uint32_t cb, uint32_t* size, uint64_t* sender, int channel)
    {
        for (auto it = inbox.begin(); it != inbox.end(); ++it)
        {
            if (it->channel != channel) continue;
            const uint32_t n = uint32_t(it->data.size()) < cb ? uint32_t(it->data.size()) : cb;   // truncates
            if (n) std::memcpy(dest, it->data.data(), n);
            if (size) *size = n;
            if (sender) *sender = it->sender;
            truncated += it->data.size() > cb ? 1 : 0;
            inbox.erase(it);
            return true;
        }
        return false;
    }
    virtual bool AcceptP2PSessionWithUser(uint64_t peer) { accepted.push_back(peer); return peer != 0; }
    virtual bool CloseP2PSessionWithUser(uint64_t peer) { closed.push_back(peer); return true; }
    virtual bool CloseP2PChannelWithUser(uint64_t, int) { return true; }
    virtual bool GetP2PSessionState(uint64_t peer, ValveSessionState* out)
    {
        if (!peer || !out) return false;
        ValveSessionState s{};
        s.connectionActive = 1; s.usingRelay = relay ? 1 : 0;
        s.bytesQueuedForSend = int32_t(queuedBytes); s.packetsQueuedForSend = 3;
        s.remoteIP = 0x0A000001; s.remotePort = 27015;
        // Steam may copy the whole 20-byte struct; this fake writes only the 18
        // data bytes so the test itself never corrupts its caller's stack. The
        // layout check in main() is the real assertion.
        std::memcpy(out, &s, offsetof(ValveSessionState, remotePort) + sizeof(s.remotePort));
        return true;
    }
    virtual bool AllowP2PPacketRelay(bool allow) { relayAllowed = allow; relayCalls++; return true; }

    std::deque<Packet> inbox;
    std::vector<Packet> sent;
    std::vector<uint64_t> accepted, closed;
    uint64_t queuedBytes = 0, queueLimit = 512 * 1024;
    unsigned sendCalls = 0, availableCalls = 0, rejectedUnreliable = 0, rejectedReliable = 0, rejectedQueueFull = 0;
    unsigned truncated = 0, relayCalls = 0;
    bool relayAllowed = false, relay = true;
};

Networking g_networking;
const HMODULE kSteamApi = reinterpret_cast<HMODULE>(0x5EA70000);

extern "C" void* __cdecl SteamNetworking() { return &g_networking; }

HMODULE WINAPI GetModuleHandleA_(LPCSTR name)
{
    return name && !_stricmp(name, "steam_api.dll") ? kSteamApi : ::GetModuleHandleA(name);
}
FARPROC WINAPI GetProcAddress_(HMODULE module, LPCSTR name)
{
    if (module == kSteamApi)
        return name && !std::strcmp(name, "SteamNetworking") ? reinterpret_cast<FARPROC>(&SteamNetworking) : nullptr;
    return ::GetProcAddress(module, name);
}
// HKCU\Software\Valve\Steam\ActiveProcess\ActiveUser, without touching the real registry.
LSTATUS WINAPI RegOpenKeyExA_(HKEY, LPCSTR, DWORD, REGSAM, PHKEY out) { *out = reinterpret_cast<HKEY>(0x1234); return ERROR_SUCCESS; }
LSTATUS WINAPI RegQueryValueExA_(HKEY, LPCSTR, LPDWORD, LPDWORD type, LPBYTE data, LPDWORD size)
{
    if (type) *type = REG_DWORD;
    if (data && size && *size >= 4) { const DWORD v = kAccount; std::memcpy(data, &v, 4); *size = 4; }
    return ERROR_SUCCESS;
}
LSTATUS WINAPI RegCloseKey_(HKEY) { return ERROR_SUCCESS; }

} // namespace fake

#define GetModuleHandleA fake::GetModuleHandleA_
#define GetProcAddress fake::GetProcAddress_
#define RegOpenKeyExA fake::RegOpenKeyExA_
#define RegQueryValueExA fake::RegQueryValueExA_
#define RegCloseKey fake::RegCloseKey_
#include "net/transport.cpp"
#undef GetModuleHandleA
#undef GetProcAddress
#undef RegOpenKeyExA
#undef RegQueryValueExA
#undef RegCloseKey

// Every wire format and the class it travels in (src/net/*_wire.h).
#include "net/checkpoint_transfer.h"
#include "net/load_wire.h"
#include "net/player_wire.h"
#include "net/npc_position_wire.h"
#include "net/npc_pose_wire.h"
#include "net/npc_lifecycle_wire.h"
#include "net/npc_paired_wire.h"
#include "net/alien_wire.h"
#include "net/avatar_wire.h"
#include "net/native_event_wire.h"
#include "net/door_wire.h"
#include "net/door_request.h"
#include "net/pickup_wire.h"
#include "net/tool_wire.h"
#include "net/hiding_wire.h"
#include "net/hiding_kill_wire.h"
#include "net/hearing_wire.h"
#include "net/gameplay_admission.h"
#include "net/session.h"

namespace aimp {
Config& Config::Get() { static Config config; return config; }
void LogWrite(const char* level, const char* fmt, ...)
{
    if (!std::getenv("AIMP_STEAM_TEST_VERBOSE")) return;
    char text[1024];
    va_list args;
    va_start(args, fmt);
    _vsnprintf_s(text, sizeof(text), _TRUNCATE, fmt, args);
    va_end(args);
    std::printf("  [%s] %s\n", level, text);
}
} // namespace aimp

// Unreliable (UnreliableNoDelay) classes: Steam refuses anything over 1200 bytes.
static_assert(aimp::player_wire::StateBytes <= fake::kUnreliableMax);
static_assert(aimp::npc_position::MaxBytes <= fake::kUnreliableMax);
static_assert(aimp::npc_pose_wire::MaxPacket <= fake::kUnreliableMax);
static_assert(aimp::alien_wire::MaxBytes <= fake::kUnreliableMax);
static_assert(aimp::avatar::MaxPacket <= fake::kUnreliableMax);
static_assert(sizeof(aimp::MsgPose) <= fake::kUnreliableMax);
static_assert(sizeof(aimp::MsgProbe) <= fake::kUnreliableMax);
// Reliable classes: Steam's 1 MB message limit.
static_assert(aimp::checkpoint_transfer::MaxFrameBytes <= fake::kReliableMax);
static_assert(aimp::native_event_wire::MaxBytes <= fake::kReliableMax);

using namespace aimp;

namespace {

int g_failures = 0;
#define EXPECT(expr, what)                                                                   \
    do {                                                                                     \
        if (expr) std::printf("ok    %s\n", what);                                           \
        else { std::printf("FAIL  %s  (line %d: %s)\n", what, __LINE__, #expr); ++g_failures; } \
    } while (0)

constexpr uint64_t kPeer = 0x0110000100000000ULL | 777;

std::vector<uint8_t> CheckpointChunk()
{
    namespace ct = checkpoint_transfer;
    static std::vector<uint8_t> image(2 * 1024 * 1024, 0x5A);
    ct::Frame f;
    f.kind = ct::Kind::Chunk; f.hostNonce = 11; f.clientNonce = 22; f.attempt = 1;
    f.size = uint32_t(image.size()); f.chunkCount = ct::ChunkCount(f.size); f.index = 0;
    f.length = ct::ChunkLength(f.size, 0); f.payload = image.data();
    for (auto* d : {&f.identity.executable, &f.identity.module, &f.identity.archive, &f.identity.checkpoint}) d->fill(1);
    return ct::Encode(f);
}

void Inject(const std::vector<uint8_t>& data, int channel = 7)
{
    fake::Packet p; p.sender = kPeer; p.channel = channel; p.data = data;
    fake::g_networking.inbox.push_back(std::move(p));
}

} // namespace

int main()
{
    auto& net = fake::g_networking;
    SteamTransport& t = SteamTransport::Get();

    // --- Init / identity / relay ------------------------------------------
    EXPECT(t.Init() && t.Ready() && !t.UsingUdp(), "Init resolves ISteamNetworking through steam_api.dll");
    EXPECT(t.SelfSteamId() == (0x0110000100000000ULL | fake::kAccount), "self SteamID composed from ActiveUser");
    EXPECT(net.relayCalls == 1 && net.relayAllowed, "AllowP2PPacketRelay(true) at Init");
    t.AddPeer(kPeer); t.AddPeer(kPeer);
    EXPECT(net.accepted.size() == 1 && net.accepted[0] == kPeer && t.Peers().size() == 1, "AddPeer pre-accepts the session once");

    // --- Send classes and Steam's size limits ------------------------------
    std::vector<uint8_t> buf(fake::kUnreliableMax + 1, 0xAB);
    EXPECT(t.Send(kPeer, buf.data(), fake::kUnreliableMax, P2PSend::UnreliableNoDelay), "1200-byte unreliable send accepted");
    EXPECT(!t.Send(kPeer, buf.data(), fake::kUnreliableMax + 1, P2PSend::UnreliableNoDelay), "1201-byte unreliable send refused (Steam limit)");
    EXPECT(net.sent.back().channel == 7, "traffic uses channel 7");
    const auto chunk = CheckpointChunk();
    std::printf("      checkpoint Chunk frame = %u bytes (64 KiB payload + %u header)\n",
                unsigned(chunk.size()), checkpoint_transfer::HeaderBytes);
    EXPECT(t.Send(kPeer, chunk.data(), uint32_t(chunk.size()), P2PSend::Reliable), "checkpoint Chunk enqueued reliably");

    // --- Receive: a checkpoint chunk followed by ordinary traffic ----------
    net.inbox.clear();
    std::vector<uint8_t> load(load_wire::Bytes, 0x11), admission(gameplay_admission::Bytes, 0x22);
    Inject(chunk); Inject(load); Inject(admission);
    std::vector<ReceivedPacket> got;
    for (int frame = 0; frame < 5; ++frame)
        for (ReceivedPacket& p : t.Poll()) got.push_back(std::move(p));
    std::printf("      after 5 polls: delivered %u of 3, %u still queued in Steam\n",
                unsigned(got.size()), unsigned(net.inbox.size()));
    EXPECT(got.size() == 3 && got[0].data.size() == chunk.size(),
           "a 65,712-byte checkpoint chunk and the packets behind it are delivered");
    EXPECT(net.inbox.empty(), "nothing is left wedged at the head of channel 7");

    // --- A message larger than the receive cap is consumed, never wedges ---
    net.inbox.clear(); got.clear();
    Inject(std::vector<uint8_t>(fake::kReliableMax, 0x33)); Inject(load);
    for (int frame = 0; frame < 3; ++frame)
        for (ReceivedPacket& p : t.Poll()) got.push_back(std::move(p));
    EXPECT(net.inbox.empty() && got.size() == 2 && got.back().data.size() == load.size(),
           "a 1 MB message (Steam's reliable maximum) is delivered and cannot block later traffic");
    net.inbox.clear(); got.clear();
    Inject(std::vector<uint8_t>(fake::kReliableMax + 1, 0x44)); Inject(load);
    for (int frame = 0; frame < 3; ++frame)
        for (ReceivedPacket& p : t.Poll()) got.push_back(std::move(p));
    EXPECT(net.inbox.empty() && got.size() == 1 && got[0].data.size() == load.size(),
           "an over-limit message is consumed and dropped instead of wedging the channel");

    // --- Drain bound -------------------------------------------------------
    net.inbox.clear(); got.clear();
    for (int i = 0; i < 300; ++i) Inject(admission);
    const auto first = t.Poll().size(), second = t.Poll().size();
    EXPECT(first == 256 && second == 44, "Poll drains at most 256 packets per call");

    // --- Session state layout ---------------------------------------------
    std::printf("      P2PSessionState here: %u bytes, Valve's P2PSessionState_t: %u bytes\n",
                unsigned(sizeof(P2PSessionState)), unsigned(sizeof(fake::ValveSessionState)));
    EXPECT(sizeof(P2PSessionState) >= sizeof(fake::ValveSessionState),
           "GetP2PSessionState output buffer holds Valve's whole struct (no 2-byte stack overrun)");
    net.queuedBytes = 300000;
    const auto info = t.QuerySessionState(kPeer);
    EXPECT(info.valid && info.connectionActive && info.usingRelay && info.bytesQueued == 300000,
           "QuerySessionState reports relay and queued bytes");

    // --- Reliable send refused when Steam's queue is full ------------------
    const auto before = t.Counters();
    net.queuedBytes = net.queueLimit - 100;
    EXPECT(!t.Send(kPeer, load.data(), uint32_t(load.size()), P2PSend::Reliable),
           "reliable Send returns false when Steam's send queue is full (callers must retry)");
    net.queuedBytes = 0;

    // --- Traffic counters behind the periodic "link:" line ------------------
    EXPECT(t.Counters().sendFailures == before.sendFailures + 1 && t.Counters().reliableFailures == before.reliableFailures + 1 &&
           t.Counters().sentMessages == before.sentMessages, "a refused send counts as a (reliable) failure, not as sent");
    EXPECT(t.Send(kPeer, load.data(), uint32_t(load.size()), P2PSend::Reliable) &&
           t.Counters().sentMessages == before.sentMessages + 1 && t.Counters().sentBytes == before.sentBytes + load.size(),
           "an accepted send counts its message and bytes");
    {
        const auto received = t.Counters();
        net.inbox.clear(); Inject(load); Inject(admission);
        const auto polled = t.Poll().size();
        EXPECT(polled == 2 && t.Counters().receivedMessages == received.receivedMessages + 2 &&
               t.Counters().receivedBytes == received.receivedBytes + load.size() + admission.size(),
               "Poll counts every delivered message and its bytes");
    }

    t.Shutdown();
    EXPECT(net.closed.size() == 1 && net.closed[0] == kPeer && !t.Ready(), "Shutdown closes the P2P session");

    std::printf("%s: %d failure(s)\n", g_failures ? "FAILED" : "PASSED", g_failures);
    return g_failures ? 1 : 0;
}
