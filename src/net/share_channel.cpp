#include "net/share_channel.h"
#include "net/share_engine.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace aimp {
namespace {
using namespace share;
// A game thread never waits for the worker: every lock it takes it only tries, and what does not get through is lost like a datagram.
SRWLOCK lock = SRWLOCK_INIT;
std::deque<Packet> inbox, outbox;                     // under `lock`
std::string engineJson = "null"; uint32_t inboxFull = 0;   // under `lock`
constexpr size_t kInbox = 128, kOutbox = 40;
std::atomic<uint32_t> waiting{0};                     // outbox.size()

HANDLE worker = nullptr, wake = nullptr;
bool failed = false;                                  // session tick only
std::atomic<uint64_t> partner{0};
std::atomic<uint32_t> connection{0}, served{0};       // counts every change of `partner`; the one the worker's datagrams are for
std::atomic<bool> hosts{false};
std::atomic<uint64_t> manualAt{0};
uint64_t noticeUntil = 0; bool noticed = false;       // session tick and Present: one thread
Pace pace;
struct Cost { uint64_t calls = 0, us = 0; uint32_t worstUs = 0, slow = 0; uint64_t worstCycles = 0; } cost;   // slow: more than 200 us; cycles: this thread's own work
uint32_t sent = 0, held = 0, missed = 0; uint64_t sentBytes = 0;
std::atomic<uint32_t> handOverUs{0}, handOvers{0}, handOversLost{0}, received{0};

// Two buffers the worker has made and touched beforehand: a save is handed over by one copy in memory.
constexpr size_t kSlotBytes = 2 * 1024 * 1024 + 64 * 1024;
struct Slot { std::atomic<int> state{0}; uint8_t* bytes = nullptr; uint32_t size = 0; SaveKind kind = SaveKind::Checkpoint; Stamp stamp; bool host = false; } slots[2];   // 0 not made, 1 free, 2 filling, 3 full

uint64_t Us() { static LARGE_INTEGER f = [] { LARGE_INTEGER v; QueryPerformanceFrequency(&v); return v; }(); LARGE_INTEGER n; QueryPerformanceCounter(&n); return uint64_t(n.QuadPart) * 1000000 / uint64_t(f.QuadPart); }
struct Timed {
    uint64_t from = Us(), cycles = Cycles();
    static uint64_t Cycles() { ULONG64 c = 0; if (Config::Get().agentFiles) QueryThreadCycleTime(GetCurrentThread(), &c); return c; }
    ~Timed() { cost.worstCycles = (std::max)(cost.worstCycles, Cycles() - cycles); const auto us = Us() - from; ++cost.calls; cost.us += us; cost.slow += us > 200; if (us > cost.worstUs) cost.worstUs = uint32_t(us); }
};
// The logger's lock is shared with the game's threads: not to be held by a thread that may not run for a while.
void Say(void*, bool warning, const char* text) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    if (warning) AIMP_WARN("share: %s", text); else AIMP_INFO("share: %s", text);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
}
void HandOver(const uint8_t* bytes, size_t size, SaveKind kind, bool host) {
    if (!Config::Get().shareSaves || !bytes || !size) return;
    const auto from = Us();
    if (size <= kSlotBytes) for (auto& s : slots) {
        int free = 1; if (!s.state.compare_exchange_strong(free, 2)) continue;
        SYSTEMTIME t; GetLocalTime(&t);
        s.stamp.year = t.wYear; s.stamp.month = uint8_t(t.wMonth); s.stamp.day = uint8_t(t.wDay); s.stamp.hour = uint8_t(t.wHour); s.stamp.minute = uint8_t(t.wMinute); s.stamp.second = uint8_t(t.wSecond);
        std::memcpy(s.bytes, bytes, size); s.size = uint32_t(size); s.kind = kind; s.host = host; s.state = 3; SetEvent(wake);
        ++handOvers; const auto us = uint32_t(Us() - from); if (us > handOverUs) handOverUs = us;
        return;
    }
    if (!handOversLost++) AIMP_WARN("share: no copy of a save of %u bytes (%s)", unsigned(size), size > kSlotBytes ? "too large" : "the last ones are still being written");
}
std::string EngineJson(const Stats& s) {
    FILETIME made, ended, kernel, user; ULARGE_INTEGER k{}, u{};
    if (GetThreadTimes(GetCurrentThread(), &made, &ended, &kernel, &user)) { k.LowPart = kernel.dwLowDateTime; k.HighPart = kernel.dwHighDateTime; u.LowPart = user.dwLowDateTime; u.HighPart = user.dwHighDateTime; }
    const auto cut = s.partnerFolder.find_last_of('\\'); char out[1200];
    _snprintf_s(out, sizeof(out), _TRUNCATE,
        "{\"connected\":%s,\"silent\":%s,\"waiting\":%u,\"liveSize\":%u,\"liveSent\":%u,\"partnerLive\":%u,\"partnerFolder\":\"%s\",\"lastSave\":\"%s\",\"lastSha\":\"%s\","
        "\"savesKept\":%u,\"savesKnown\":%u,\"savesFailed\":%u,\"savesDelivered\":%u,\"savesReceived\":%u,\"savesPruned\":%u,\"filesDelivered\":%u,\"filesReceived\":%u,"
        "\"blocksSent\":%u,\"blocksReceived\":%u,\"resent\":%u,\"rejected\":%u,\"refused\":%u,\"foldersPruned\":%u,\"rawSent\":%llu,\"packedSent\":%llu,\"rawReceived\":%llu,\"cpuMs\":%llu}",
        s.connected ? "true" : "false", s.silent ? "true" : "false", s.waiting, s.liveSize, s.liveSent, s.partnerLive,
        cut == std::string::npos ? "" : s.partnerFolder.c_str() + cut + 1, s.lastSave.c_str(), s.lastSha.c_str(), s.savesKept, s.savesKnown, s.savesFailed, s.savesDelivered,
        s.savesReceived, s.savesPruned, s.filesDelivered, s.filesReceived, s.blocksSent, s.blocksReceived, s.resent, s.rejected, s.refused, s.foldersPruned,
        static_cast<unsigned long long>(s.rawSent), static_cast<unsigned long long>(s.packedSent), static_cast<unsigned long long>(s.rawReceived),
        static_cast<unsigned long long>((k.QuadPart + u.QuadPart) / 10000));
    return out;
}
DWORD WINAPI Run(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    if (Config::Get().shareSaves) for (auto& s : slots) {
        s.bytes = static_cast<uint8_t*>(VirtualAlloc(nullptr, kSlotBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (s.bytes) { std::memset(s.bytes, 0, kSlotBytes); s.state = 1; }
    }
    Options options; options.logFolder = ModuleDir(); options.folder = options.logFolder + "\\aimp-share"; options.pid = GetCurrentProcessId();
    options.logs = Config::Get().shareLogs; options.saves = Config::Get().shareSaves; options.say = &Say;
    Engine& engine = *new Engine(options);   // for the life of the process
    uint32_t seen = 0; bool on = false; std::deque<Packet> in;
    for (;;) {
        WaitForSingleObject(wake, on ? 50 : INFINITE);
        for (auto& s : slots) if (s.state == 3) { engine.KeepSave(s.bytes, s.size, s.kind, s.stamp, s.host, s.host); s.state = 1; }
        if (const uint32_t c = connection; c != seen) {
            seen = c; on = partner != 0;
            { AcquireSRWLockExclusive(&lock); inbox.clear(); outbox.clear(); waiting = 0; served = seen; ReleaseSRWLockExclusive(&lock); }
            if (on) engine.Connect(uint32_t(std::time(nullptr)), GetTickCount64()); else engine.Disconnect();
        }
        in.clear(); { AcquireSRWLockExclusive(&lock); in.swap(inbox); ReleaseSRWLockExclusive(&lock); }
        for (const auto& p : in) engine.Receive(p.bytes, p.size, GetTickCount64());
        engine.Step(GetTickCount64(), !waiting);
        const auto json = EngineJson(engine.Read());
        AcquireSRWLockExclusive(&lock); engineJson = json;
        for (Packet p; seen == connection && outbox.size() < kOutbox && engine.Next(p);) outbox.push_back(p);
        waiting = uint32_t(outbox.size()); ReleaseSRWLockExclusive(&lock);
    }
}
bool Worker() {
    if (worker || failed) return worker != nullptr;
    wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (wake) worker = CreateThread(nullptr, 256 * 1024, &Run, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    failed = !worker; if (failed) AIMP_WARN("share: no thread (%lu); no copies of logs and saves", GetLastError());
    return worker != nullptr;
}
}  // namespace

void ShareTick(uint64_t peer, bool hosting, uint32_t rttMs, uint32_t leastRttMs) {
    if (!Worker()) return;
    Timed timed; const auto now = GetTickCount64(); hosts = hosting;
    if (partner != peer) {
        partner = peer; ++connection; SetEvent(wake);
        if (peer && !noticed) { noticed = true; const bool logs = Config::Get().shareLogs, saves = Config::Get().shareSaves; if (logs) noticeUntil = now + 8000;
            AIMP_INFO("share: this game's logs %s your friend's PC, to find bugs ([share] logs = %d); the host's saves %s in aimp-share ([share] saves = %d)",
                logs ? "are copied to" : "are not sent to", int(logs), saves ? "are kept" : "are not kept", int(saves)); }
        return;
    }
    if (!peer || !waiting || served != connection) return;
    auto& link = SteamTransport::Get(); const auto state = link.QuerySessionState(peer);
    if (pace.Busy(state.valid ? state.bytesQueued : 0, rttMs, leastRttMs, now)) { ++held; return; }
    Packet p;
    if (!TryAcquireSRWLockExclusive(&lock)) { ++missed; return; }
    const bool take = !outbox.empty() && pace.Take(outbox.front().size, now);
    if (take) { p = outbox.front(); outbox.pop_front(); waiting = uint32_t(outbox.size()); }
    ReleaseSRWLockExclusive(&lock);
    if (!take) return;
    if (link.Send(peer, p.bytes, p.size, P2PSend::Unreliable)) { ++sent; sentBytes += p.size; }
    if (!waiting) SetEvent(wake);
}
bool ShareReceive(uint64_t sender, const uint8_t* data, size_t size) {
    if (!Is(data, size)) return false;
    if (!worker || !partner || sender != partner || size > MaxPacket) return true;
    Timed timed; Packet p; p.size = uint16_t(size); std::memcpy(p.bytes, data, size);
    if (!TryAcquireSRWLockExclusive(&lock)) { ++missed; return true; }
    if (inbox.size() < kInbox) inbox.push_back(p); else ++inboxFull;
    ReleaseSRWLockExclusive(&lock); ++received; SetEvent(wake); return true;
}
void ShareStop() { if (partner.exchange(0)) { ++connection; SetEvent(wake); } hosts = false; }
void ShareNoteSaveRequest(bool manual) { manualAt = manual ? GetTickCount64() : 0; }
void ShareSaveWritten(const char* file, const void* data, int32_t size) {
    // CHSVnn: a station or a checkpoint. MSSVnn: a mission's start, followed by a CHSV. PROGRESSION is no save.
    if (!hosts || !file || size <= 0) return;
    const bool running = !_strnicmp(file, "CHSV", 4), mission = !_strnicmp(file, "MSSV", 4); if (!running && !mission) return;
    const auto at = running ? manualAt.exchange(0) : 0;   // the player may take its time over "Overwrite save data?"
    HandOver(static_cast<const uint8_t*>(data), size_t(size), at && GetTickCount64() - at < 120000 ? SaveKind::Station : SaveKind::Checkpoint, true);
}
void ShareJoinImage(const uint8_t* bytes, size_t size, bool host) { HandOver(bytes, size, SaveKind::Join, host); }
bool ShareNotice() { return noticeUntil && GetTickCount64() < noticeUntil; }
std::string ShareJson() {
    static std::string engine = "null";
    if (TryAcquireSRWLockShared(&lock)) { engine = engineJson; ReleaseSRWLockShared(&lock); }
    char out[700];
    _snprintf_s(out, sizeof(out), _TRUNCATE,
        "{\"logs\":%s,\"saves\":%s,\"worker\":%s,\"hosts\":%s,\"packetsSent\":%u,\"bytesSent\":%llu,\"packetsReceived\":%u,\"held\":%u,\"heldByQueue\":%u,\"heldByRtt\":%u,\"missed\":%u,\"inboxFull\":%u,"
        "\"tickCalls\":%llu,\"tickUs\":%.2f,\"tickWorstUs\":%u,\"tickSlow\":%u,\"tickWorstCycles\":%llu,\"handOvers\":%u,\"handOversLost\":%u,\"handOverUs\":%u,\"engine\":",
        Config::Get().shareLogs ? "true" : "false", Config::Get().shareSaves ? "true" : "false", worker ? "true" : "false", hosts ? "true" : "false", sent,
        static_cast<unsigned long long>(sentBytes), received.load(), held, pace.byQueue, pace.byRtt, missed, inboxFull, static_cast<unsigned long long>(cost.calls),
        cost.calls ? double(cost.us) / double(cost.calls) : 0.0, cost.worstUs, cost.slow, static_cast<unsigned long long>(cost.worstCycles), handOvers.load(), handOversLost.load(), handOverUs.load());
    return out + engine + "}";
}
}  // namespace aimp
