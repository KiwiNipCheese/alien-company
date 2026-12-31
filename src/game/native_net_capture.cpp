#include "game/native_net_capture.h"

#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "core/version.h"
#include "game/native_event_relay.h"
#include "net/native_net_stream.h"

#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#pragma intrinsic(_ReturnAddress)

// Twin-only recording transport for the retail native message layer. See the
// header for the contract this relies on:
//
//   request owner [17E1BC8] (0x40 bytes): +0 transport, +8/+C handler table,
//     +14 CRITICAL_SECTION, +2C buffer vector {alloc, data, size, cap}.
//     62A3F0 (START_NEXT_FRAME): if the buffer is non-empty and
//     (no transport || transport->vt[+4](&buffer)) dispatch it locally; clear.
//   apply owner [17E1BD4] (0x30 bytes): +0 transport, +8/+C handler table,
//     +14 buffer vector, +24 applied count, +28 session phase (0 reset, 1 level
//     reload, 2 running), +2C applying, +2D apply-directly (set while the world
//     is built: senders call the apply receive instead of NetSend).
//     IsHost (62A4A0/62A4F0/62A4C0/62A760/62A5C0) = !transport || vt[+4]().
//     62A5C0 (START_NEXT_FRAME): a client dispatches the buffer locally; a host
//     with a transport calls vt[+8](&buffer), vt[+10](count); both clear it.
//
// Nothing else in AI.exe reads either owner's +0 (every reference to both
// globals and to world+50/+54 was checked). So a transport whose vt[+4]
// answers "host" (apply) / "dispatch locally" (request) leaves every engine
// branch exactly where the retail no-transport path puts it, and only adds
// the two send/commit calls, which here record and return.

namespace aimp {
namespace {
namespace nn = native_net;

// --- retail AI.exe (sha256 DDE66521...), RVAs --------------------------------
constexpr uintptr_t kNetSendRva = 0x62A290;            // NetSend(id, payload, size) -> request buffer
constexpr uintptr_t kRelayRva = 0x62A810;              // relay(id, payload, size) -> apply buffer (+ local apply on a host)
constexpr uintptr_t kRequestOwnerRva = 0x17E1BC8;      // VA 01BE1BC8
constexpr uintptr_t kApplyOwnerRva = 0x17E1BD4;        // VA 01BE1BD4
constexpr uintptr_t kFrameIsHostReturnRva = 0x62A5D0;  // 62A5C0 asks the apply transport once per frame
constexpr uint32_t kOwnerTableData = 0x08, kOwnerTableCount = 0x0C;
constexpr uint32_t kApplyCount = 0x24, kApplyPhase = 0x28, kApplyApplying = 0x2C;   // +2D apply-directly is the byte after +2C

// Position-independent code the contract above was read from. All must match.
struct Signature { uintptr_t rva; uint8_t size; uint8_t bytes[32]; };
const Signature kSignatures[] = {
    {0x62A290, 12, {0x55,0x8B,0xEC,0x8B,0x45,0x10,0x8B,0x4D,0x0C,0x8B,0x55,0x08}},                    // NetSend entry
    {0x62A810, 12, {0x55,0x8B,0xEC,0x8B,0x45,0x10,0x8B,0x4D,0x0C,0x8B,0x55,0x08}},                    // relay entry
    {0x62A435, 18, {0x8B,0x0F,0x85,0xC9,0x74,0x0C,0x8B,0x01,0x8B,0x50,0x04,0x56,0xFF,0xD2,0x84,0xC0,
                    0x74,0x08}},                                                                        // request flush: vt[+4](&buffer)
    {0x62A4A0, 16, {0x8B,0x09,0x85,0xC9,0x75,0x03,0xB0,0x01,0xC3,0x8B,0x01,0x8B,0x50,0x04,0xFF,0xE2}},// IsHost(owner)
    {0x62A4C5, 27, {0x85,0xC0,0x74,0x1D,0x80,0x78,0x2C,0x00,0x74,0x17,0x8B,0x08,0x85,0xC9,0x74,0x11,
                    0x8B,0x01,0x8B,0x50,0x04,0xFF,0xD2,0x84,0xC0,0x75,0x06}},                          // applying-remote: needs !IsHost
    {0x62A5C0, 24, {0x56,0x8B,0xF1,0x8B,0x0E,0x85,0xC9,0x74,0x13,0x8B,0x01,0x8B,0x50,0x04,0xFF,0xD2,
                    0x84,0xC0,0x75,0x08,0x8B,0xCE,0x5E,0xE9}},                                          // apply update: IsHost
    {0x62A5E2, 30, {0x8B,0x0E,0x85,0xC9,0x74,0x18,0x8B,0x11,0x8D,0x46,0x14,0x50,0x8B,0x42,0x08,0xFF,
                    0xD0,0x8B,0x0E,0x8B,0x11,0x8B,0x46,0x24,0x8B,0x52,0x10,0x50,0xFF,0xD2}},            // vt[+8](&buffer), vt[+10](count)
    {0x62A7CB, 17, {0x8B,0x0E,0x85,0xC9,0x74,0x0B,0x8B,0x11,0x8B,0x42,0x04,0xFF,0xD0,0x84,0xC0,0x74,
                    0x20}},                                                                             // relay: apply locally when IsHost
};

struct NativeVector { uint32_t allocator; const uint8_t* data; uint32_t size; uint32_t capacity; };
struct FakeTransport { const void* const* vtable; };

struct Event { uint32_t ms, sender; uint16_t id, size; uint8_t list; uint8_t bytes[nn::kMaxPayload]; };
struct Transition { uint32_t ms; const char* field; uint32_t from, to; };
struct CallerTally { uint32_t rva, count; };

constexpr unsigned kMaxPendingEvents = 8192, kLogFirstPerId = 150, kLogEveryPerId = 50, kMaxLogLines = 250000;
constexpr unsigned kScratchBytes = 1 << 20;

uintptr_t g_base = 0;
ULONGLONG g_startTick = 0;
uint64_t g_startUtcMs = 0;
std::atomic<bool> g_active{false};
bool g_hooksInstalled = false;

using Send_t = void(__cdecl*)(uint32_t, const void*, uint32_t);
Send_t g_netSendOriginal = nullptr, g_relayOriginal = nullptr;

// Everything below is guarded by g_lock. No engine code runs while it is held.
SRWLOCK g_lock = SRWLOCK_INIT;
nn::Recorder* g_rec = nullptr;
nn::IdMap g_maps[2];
uint32_t g_mapTable[2] = {};
std::vector<Event> g_events;
uint64_t g_eventsQueued = 0, g_eventsDropped = 0;
CallerTally g_isHostCallers[24] = {};
uint32_t g_isHostOtherCallers = 0;
CallerTally g_unexpected[16] = {};   // rva field = list << 8 | slot
uint32_t g_unexpectedCalls = 0;
Transition g_transitions[64] = {};
uint32_t g_transitionCount = 0;
uint8_t* g_scratch = nullptr;
uint32_t g_wireTruncated = 0, g_wireUnreadable = 0;

// Lock-free counters.
std::atomic<uint32_t> g_frames{0}, g_isHostCalls{0}, g_flushes{0}, g_sends{0}, g_commits{0}, g_lastCommit{0};

// Poller state (capture thread only, published under g_lock for the status writers).
struct OwnerState
{
    uintptr_t owner = 0;
    uint32_t installedMs = 0;
    bool installed = false;
    uint32_t foreign = 0, reinstalls = 0;
    uintptr_t foreignValue = 0;
};
OwnerState g_owner[2];
uint32_t g_applyDirect = 0xFFFFFFFF, g_phase = 0xFFFFFFFF, g_applied = 0;
uint32_t g_jsonWrites = 0, g_logLines = 0;
FILE* g_eventLog = nullptr;

uint32_t NowMs() { return uint32_t(GetTickCount64() - g_startTick); }
uint32_t Rva(uintptr_t address) { return address >= g_base && address - g_base < 0x02000000 ? uint32_t(address - g_base) : uint32_t(address) | 0x80000000u; }

bool SafeCopy(void* destination, const void* source, size_t size)
{
    __try { memcpy(destination, source, size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeRead32(uintptr_t address, uint32_t& value) { return address && SafeCopy(&value, reinterpret_cast<const void*>(address), 4); }
bool SafeCas(uintptr_t address, uint32_t expected, uint32_t desired, uint32_t& previous)
{
    __try { previous = uint32_t(InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(address), LONG(desired), LONG(expected))); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void TallyCaller(CallerTally* table, unsigned size, uint32_t rva, uint32_t* other)
{
    for (unsigned i = 0; i < size; ++i)
        if (table[i].count && table[i].rva == rva) { ++table[i].count; return; }
    for (unsigned i = 0; i < size; ++i)
        if (!table[i].count) { table[i].rva = rva; table[i].count = 1; return; }
    if (other) ++*other;
}

// Caller holds g_lock exclusively.
void RefreshMap(uint8_t list)
{
    uint32_t owner = 0, data = 0, count = 0;
    if (!SafeRead32(g_base + (list == nn::Request ? kRequestOwnerRva : kApplyOwnerRva), owner) || !owner ||
        !SafeRead32(owner + kOwnerTableData, data) || !SafeRead32(owner + kOwnerTableCount, count)) return;
    if (g_maps[list].ready && g_mapTable[list] == data) return;
    uint32_t entries[nn::kMaxIds] = {};
    if (!data || count > nn::kMaxIds || !SafeCopy(entries, reinterpret_cast<const void*>(uintptr_t(data)), count * 4)) return;
    const nn::IdMap map = nn::BuildIdMap(list, entries, count, uint32_t(g_base));
    if (!map.ready) return;
    const bool changed = g_mapTable[list] && g_mapTable[list] != data;
    g_maps[list] = map;
    g_mapTable[list] = data;
    AIMP_INFO("native net: %s id map ready (%u ids, table %08X)%s", nn::ListName(list), count, data, changed ? " [table moved]" : "");
}

// --- the observed entry points ------------------------------------------------
void OnHooked(uint8_t list, uint32_t id, const void* payload, uint32_t size, uintptr_t caller)
{
    if (!g_active.load(std::memory_order_acquire)) return;
    uint8_t copy[nn::kMaxPayload];
    const uint32_t kept = size < nn::kMaxPayload ? size : nn::kMaxPayload;
    const bool readable = !kept || (payload && SafeCopy(copy, payload, kept));
    const uint32_t ms = NowMs(), sender = Rva(caller);
    AcquireSRWLockExclusive(&g_lock);
    g_rec->Hooked(list, id & 0xFFFF, readable ? copy : nullptr, readable ? kept : 0, sender, ms);
    const uint32_t seen = (id & 0xFFFF) < nn::kMaxIds ? uint32_t(g_rec->lists[list].ids[id & 0xFFFF].hooked) : 0;
    if (seen && (seen <= kLogFirstPerId || seen % kLogEveryPerId == 0))
    {
        if (g_events.size() < kMaxPendingEvents)
        {
            Event e{};
            e.ms = ms; e.sender = sender; e.id = uint16_t(id); e.size = uint16_t(size > 0xFFFF ? 0xFFFF : size); e.list = list;
            if (readable && kept) memcpy(e.bytes, copy, kept);
            g_events.push_back(e);
            ++g_eventsQueued;
        }
        else ++g_eventsDropped;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void __cdecl NetSendDetour(uint32_t id, const void* payload, uint32_t size)
{
    OnHooked(nn::Request, id, payload, size, reinterpret_cast<uintptr_t>(_ReturnAddress()));
    g_netSendOriginal(id, payload, size);
}

void __cdecl RelayDetour(uint32_t id, const void* payload, uint32_t size)
{
    OnHooked(nn::Apply, id, payload, size, reinterpret_cast<uintptr_t>(_ReturnAddress()));
    g_relayOriginal(id, payload, size);
}

void OnWire(uint8_t list, const NativeVector* buffer)
{
    if (!g_active.load(std::memory_order_acquire) || !buffer) return;
    NativeVector v{};
    const bool readable = SafeCopy(&v, buffer, sizeof(v));
    AcquireSRWLockExclusive(&g_lock);
    if (!readable) ++g_wireUnreadable;
    else
    {
        uint32_t size = v.size;
        if (size > kScratchBytes) { size = kScratchBytes; ++g_wireTruncated; }
        if (size && (!v.data || !SafeCopy(g_scratch, v.data, size))) ++g_wireUnreadable;
        else
        {
            if (!g_maps[list].ready) RefreshMap(list);
            g_rec->Wire(list, g_scratch, size, g_maps[list], NowMs());
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void Unexpected(uint8_t list, unsigned slot, uintptr_t caller)
{
    AcquireSRWLockExclusive(&g_lock);
    ++g_unexpectedCalls;
    TallyCaller(g_unexpected, 16, (uint32_t(list) << 8) | slot, nullptr);
    ReleaseSRWLockExclusive(&g_lock);
    AIMP_WARN("native net: unexpected %s transport slot +%X called from %06X", nn::ListName(list), slot * 4, Rva(caller));
}

// thiscall through __fastcall(self, edx, stack args...). Slot 0 takes one
// argument, as an MSVC scalar deleting destructor would; never destroys.
template <uint8_t List>
void* __fastcall TransportSlot0(FakeTransport* self, void*, uint32_t)
{ Unexpected(List, 0, reinterpret_cast<uintptr_t>(_ReturnAddress())); return self; }

template <uint8_t List, unsigned Slot>
uint32_t __fastcall TransportUnknown(FakeTransport*, void*)
{ Unexpected(List, Slot, reinterpret_cast<uintptr_t>(_ReturnAddress())); return 0; }

// Request transport vt[+4](&buffer): record, then answer "dispatch locally",
// which is the host path 62A3F0 takes without any transport. The production
// event relay filters the buffer first (a client drops its copy's hit requests).
uint32_t __fastcall RequestFlush(FakeTransport*, void*, const NativeVector* buffer)
{
    g_flushes.fetch_add(1, std::memory_order_relaxed);
    NativeEventRelayRequestBuffer(const_cast<NativeVector*>(buffer));
    OnWire(nn::Request, buffer);
    return 1;
}

// --- [twin] native_net_inject: one recorded apply message, natively ----------
// A queued apply message runs through its own receive function on the
// START_NEXT_FRAME thread at the moment 62A5C0 asks IsHost: the thread and
// frame position where a host applies relayed messages (62A3F0 -> 62A220 ->
// receive -> 62A810 -> 62A760) and a client applies received ones (62A520).
// It mirrors 62A520: owner+2C set around the call, owner+24 incremented.
// Logged only; never on without the knob.
struct Injection { uint16_t id = 0, size = 0; uint8_t bytes[nn::kMaxPayload] = {}; };
struct InjectLog { uint32_t ms = 0, id = 0, size = 0, returned = 0, code = 0, firstWord = 0; bool faulted = false, refused = false; };
constexpr unsigned kMaxInjections = 4;
SRWLOCK g_injectLock = SRWLOCK_INIT;
Injection g_injectQueue[kMaxInjections];
unsigned g_injectQueued = 0;
InjectLog g_injectLast;
bool g_injectEnabled = false, g_injecting = false;   // g_injecting: START_NEXT_FRAME thread only
std::atomic<bool> g_injectPending{false};
std::atomic<uint32_t> g_injectApplied{0}, g_injectFaults{0}, g_injectRefused{0};

using Receive_t = uint32_t(__cdecl*)(void* ctx, const void* payload);
bool CallReceive(Receive_t receive, void* ctx, const void* payload, uint32_t& returned, uint32_t& code)
{
    __try { returned = receive(ctx, payload); return true; }
    __except (code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void RunInjections()
{
    if (!g_injectPending.load(std::memory_order_acquire) || g_injecting) return;
    Injection batch[kMaxInjections];
    AcquireSRWLockExclusive(&g_injectLock);
    const unsigned count = g_injectQueued;
    for (unsigned i = 0; i < count; ++i) batch[i] = g_injectQueue[i];
    g_injectQueued = 0;
    g_injectPending.store(false, std::memory_order_release);
    ReleaseSRWLockExclusive(&g_injectLock);
    g_injecting = true;
    for (unsigned i = 0; i < count; ++i)
    {
        const Injection& j = batch[i];
        InjectLog log;
        log.ms = NowMs(); log.id = j.id; log.size = j.size;
        if (j.size >= 4) memcpy(&log.firstWord, j.bytes, 4);
        AcquireSRWLockShared(&g_lock);
        const nn::Descriptor* d = g_maps[nn::Apply].Find(j.id);
        ReleaseSRWLockShared(&g_lock);
        uint32_t owner = 0, table = 0, entry = 0, receive = 0, ctx = 0, applied = 0;
        // The engine's own table entry for this id, exactly what 62A520 would call.
        if (!d || nn::RecordPayload(*d, j.bytes, j.size) != int(j.size) || !SafeRead32(g_base + kApplyOwnerRva, owner) || !owner ||
            !SafeRead32(owner + kOwnerTableData, table) || !SafeRead32(table + j.id * 4u, entry) ||
            entry != g_base + d->rva + 4 || !SafeRead32(entry, receive) || !SafeRead32(entry + 4, ctx) ||
            receive != g_base + d->receive || !SafeRead32(owner + kApplyCount, applied))
        {
            log.refused = true;
            g_injectRefused.fetch_add(1, std::memory_order_relaxed);
            AIMP_WARN("native net inject: B%u refused (descriptor/table mismatch)", j.id);
        }
        else
        {
            uint8_t payload[nn::kMaxPayload];   // a private copy, as the receive loop's buffer would be
            memcpy(payload, j.bytes, j.size);
            auto* applying = reinterpret_cast<volatile uint8_t*>(owner + kApplyApplying);
            *applying = 1;
            const bool ok = CallReceive(reinterpret_cast<Receive_t>(uintptr_t(receive)), reinterpret_cast<void*>(uintptr_t(ctx)),
                                        payload, log.returned, log.code);
            *applying = 0;
            *reinterpret_cast<volatile uint32_t*>(owner + kApplyCount) = applied + 1;
            log.faulted = !ok;
            (ok ? g_injectApplied : g_injectFaults).fetch_add(1, std::memory_order_relaxed);
            AIMP_INFO("native net inject: B%u (%u bytes, first word %u) through receive RVA%06X ctx %08X: %s %u (code %08X)",
                      j.id, j.size, log.firstWord, d->receive, ctx, ok ? "returned" : "FAULTED", log.returned, log.code);
        }
        AcquireSRWLockExclusive(&g_injectLock);
        g_injectLast = log;
        ReleaseSRWLockExclusive(&g_injectLock);
    }
    g_injecting = false;
}

// Apply transport vt[+4](): "I am the host", as a null transport says. While
// owning the apply transport it also carries the production event relay
// (game/native_event_relay.h): its frame point and its in-apply client answer.
uint32_t __fastcall ApplyIsHost(FakeTransport*, void*)
{
    g_isHostCalls.fetch_add(1, std::memory_order_relaxed);
    const uintptr_t returnAddress = reinterpret_cast<uintptr_t>(_ReturnAddress());
    if (NativeEventRelayAnswersClient(returnAddress)) return 0;
    const uint32_t caller = Rva(returnAddress);
    if (caller == kFrameIsHostReturnRva)
    {
        g_frames.fetch_add(1, std::memory_order_relaxed);
        if (g_injectEnabled) RunInjections();
        NativeEventRelayFrame();
    }
    else if (g_active.load(std::memory_order_acquire))
    {
        AcquireSRWLockExclusive(&g_lock);
        TallyCaller(g_isHostCallers, 24, caller, &g_isHostOtherCallers);
        ReleaseSRWLockExclusive(&g_lock);
    }
    return 1;
}

// Apply transport vt[+8](&buffer): what a host would put on the wire this frame.
void __fastcall ApplySend(FakeTransport*, void*, const NativeVector* buffer)
{
    g_sends.fetch_add(1, std::memory_order_relaxed);
    OnWire(nn::Apply, buffer);
    NativeEventRelayApplyBuffer(buffer);
}

// Apply transport vt[+10](count): the owner's running applied-message count.
void __fastcall ApplyCommit(FakeTransport*, void*, uint32_t count)
{
    g_commits.fetch_add(1, std::memory_order_relaxed);
    g_lastCommit.store(count, std::memory_order_relaxed);
}

const void* const kRequestVtable[8] = {
    reinterpret_cast<const void*>(&TransportSlot0<nn::Request>), reinterpret_cast<const void*>(&RequestFlush),
    reinterpret_cast<const void*>(&TransportUnknown<nn::Request, 2>), reinterpret_cast<const void*>(&TransportUnknown<nn::Request, 3>),
    reinterpret_cast<const void*>(&TransportUnknown<nn::Request, 4>), reinterpret_cast<const void*>(&TransportUnknown<nn::Request, 5>),
    reinterpret_cast<const void*>(&TransportUnknown<nn::Request, 6>), reinterpret_cast<const void*>(&TransportUnknown<nn::Request, 7>),
};
const void* const kApplyVtable[8] = {
    reinterpret_cast<const void*>(&TransportSlot0<nn::Apply>), reinterpret_cast<const void*>(&ApplyIsHost),
    reinterpret_cast<const void*>(&ApplySend), reinterpret_cast<const void*>(&TransportUnknown<nn::Apply, 3>),
    reinterpret_cast<const void*>(&ApplyCommit), reinterpret_cast<const void*>(&TransportUnknown<nn::Apply, 5>),
    reinterpret_cast<const void*>(&TransportUnknown<nn::Apply, 6>), reinterpret_cast<const void*>(&TransportUnknown<nn::Apply, 7>),
};
// Static storage: never freed, so a stale pointer read by any thread stays valid.
FakeTransport g_transports[2] = {{kRequestVtable}, {kApplyVtable}};

// --- capture thread -------------------------------------------------------------
void NoteTransition(const char* field, uint32_t from, uint32_t to)
{
    if (g_transitionCount < 64) g_transitions[g_transitionCount++] = {NowMs(), field, from, to};
}

void PollOwners()
{
    // Exclusive for the whole poll: the status writers read g_owner under the lock.
    AcquireSRWLockExclusive(&g_lock);
    for (uint8_t list = 0; list < 2; ++list)
    {
        OwnerState& o = g_owner[list];
        uint32_t owner = 0;
        if (!SafeRead32(g_base + (list == nn::Request ? kRequestOwnerRva : kApplyOwnerRva), owner) || !owner) continue;
        if (o.owner && o.owner != owner)
        {
            AIMP_WARN("native net: %s owner moved %08X -> %08X", nn::ListName(list), unsigned(o.owner), owner);
            o.installed = false;
            ++o.reinstalls;
        }
        o.owner = owner;
        const uint32_t ours = uint32_t(reinterpret_cast<uintptr_t>(&g_transports[list]));
        uint32_t previous = 0;
        if (!SafeCas(owner, 0, ours, previous)) continue;
        if (previous == 0 || previous == ours)
        {
            if (!o.installed)
            {
                o.installed = true;
                o.installedMs = NowMs();
                AIMP_INFO("native net: %s transport attached to owner %08X (engine stays host)", nn::ListName(list), owner);
            }
        }
        else if (o.foreignValue != previous)
        {
            o.foreignValue = previous;
            ++o.foreign;
            o.installed = false;
            AIMP_WARN("native net: %s owner %08X already has transport %08X; left untouched", nn::ListName(list), owner, previous);
        }
    }
    uint32_t owner = 0, applied = 0, phase = 0, flags = 0;
    if (SafeRead32(g_base + kApplyOwnerRva, owner) && owner && SafeRead32(owner + kApplyCount, applied) &&
        SafeRead32(owner + kApplyPhase, phase) && SafeRead32(owner + kApplyApplying, flags))
    {
        const uint32_t direct = (flags >> 8) & 0xFF;   // +2D
        if (direct != g_applyDirect) { NoteTransition("applyDirect", g_applyDirect, direct); g_applyDirect = direct; }
        if (phase != g_phase) { NoteTransition("phase", g_phase, phase); g_phase = phase; }
        g_applied = applied;
        RefreshMap(nn::Request);
        RefreshMap(nn::Apply);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

std::string AgentPath(const char* name) { return ModuleDir() + "\\aimp-agent\\" + name; }

void DrainEvents()
{
    std::vector<Event> batch;
    AcquireSRWLockExclusive(&g_lock);
    batch.swap(g_events);
    ReleaseSRWLockExclusive(&g_lock);
    if (batch.empty()) return;
    if (!g_eventLog)
    {
        CreateDirectoryA((ModuleDir() + "\\aimp-agent").c_str(), nullptr);
        g_eventLog = fopen(AgentPath("native-net-events.log").c_str(), "w");
        if (!g_eventLog) return;
        fprintf(g_eventLog, "# ms list+id size sender(rva) payload-hex; first %u per id, then every %u-th\n", kLogFirstPerId, kLogEveryPerId);
    }
    std::string line;
    for (const Event& e : batch)
    {
        if (g_logLines >= kMaxLogLines) break;
        char head[96];
        snprintf(head, sizeof(head), "%u %s%u size=%u from=%06X ", e.ms, nn::ListName(e.list), e.id, e.size, e.sender);
        line = head;
        nn::AppendHex(line, e.bytes, e.size < nn::kMaxPayload ? e.size : nn::kMaxPayload);
        line += '\n';
        fwrite(line.data(), 1, line.size(), g_eventLog);
        ++g_logLines;
    }
    fflush(g_eventLog);
}

std::string MetaJson(uint32_t now)
{
    // Caller holds g_lock (shared is enough).
    char head[2048];
    snprintf(head, sizeof(head),
        "\"version\":1,\"build\":\"%s\",\"instance\":\"%s\",\"pid\":%lu,\"image\":\"%08X\",\"startUtcMs\":%llu,\"nowMs\":%u,"
        "\"hooks\":%s,\"frames\":%u,\"isHostCalls\":%u,\"flushes\":%u,\"sends\":%u,\"commits\":%u,\"lastCommit\":%u,"
        "\"transport\":{\"A\":{\"owner\":\"%08X\",\"installed\":%s,\"installedMs\":%u,\"foreign\":%u,\"foreignValue\":\"%08X\",\"reinstalls\":%u},"
        "\"B\":{\"owner\":\"%08X\",\"installed\":%s,\"installedMs\":%u,\"foreign\":%u,\"foreignValue\":\"%08X\",\"reinstalls\":%u}},"
        "\"applyOwner\":{\"applyDirect\":%d,\"phase\":%d,\"applied\":%u},\"mapsReady\":[%s,%s],"
        "\"wireTruncated\":%u,\"wireUnreadable\":%u,\"unexpectedCalls\":%u,"
        "\"events\":{\"queued\":%llu,\"dropped\":%llu,\"logged\":%u}",
        AIMP_VERSION_STRING, twin::Instance(), GetCurrentProcessId(), unsigned(g_base), static_cast<unsigned long long>(g_startUtcMs), now,
        g_hooksInstalled ? "true" : "false", g_frames.load(), g_isHostCalls.load(), g_flushes.load(), g_sends.load(), g_commits.load(), g_lastCommit.load(),
        unsigned(g_owner[0].owner), g_owner[0].installed ? "true" : "false", g_owner[0].installedMs, g_owner[0].foreign, unsigned(g_owner[0].foreignValue), g_owner[0].reinstalls,
        unsigned(g_owner[1].owner), g_owner[1].installed ? "true" : "false", g_owner[1].installedMs, g_owner[1].foreign, unsigned(g_owner[1].foreignValue), g_owner[1].reinstalls,
        g_applyDirect == 0xFFFFFFFF ? -1 : int(g_applyDirect), g_phase == 0xFFFFFFFF ? -1 : int(g_phase), g_applied,
        g_maps[0].ready ? "true" : "false", g_maps[1].ready ? "true" : "false",
        g_wireTruncated, g_wireUnreadable, g_unexpectedCalls,
        static_cast<unsigned long long>(g_eventsQueued), static_cast<unsigned long long>(g_eventsDropped), g_logLines);
    std::string out = head;
    out += ",\"isHostCallers\":[";
    for (unsigned i = 0; i < 24; ++i)
    {
        if (!g_isHostCallers[i].count) continue;
        char item[40];
        snprintf(item, sizeof(item), "%s[\"%06X\",%u]", out.back() == '[' ? "" : ",", g_isHostCallers[i].rva, g_isHostCallers[i].count);
        out += item;
    }
    char other[48];
    snprintf(other, sizeof(other), "],\"isHostOtherCallers\":%u,\"unexpected\":[", g_isHostOtherCallers);
    out += other;
    for (unsigned i = 0; i < 16; ++i)
    {
        if (!g_unexpected[i].count) continue;
        char item[48];
        snprintf(item, sizeof(item), "%s[\"%s+%X\",%u]", out.back() == '[' ? "" : ",", nn::ListName(uint8_t(g_unexpected[i].rva >> 8)),
                 (g_unexpected[i].rva & 0xFF) * 4, g_unexpected[i].count);
        out += item;
    }
    out += "],\"transitions\":[";
    for (uint32_t i = 0; i < g_transitionCount; ++i)
    {
        const Transition& t = g_transitions[i];
        char item[96];
        snprintf(item, sizeof(item), "%s[%u,\"%s\",%d,%d]", i ? "," : "", t.ms, t.field, t.from == 0xFFFFFFFF ? -1 : int(t.from), int(t.to));
        out += item;
    }
    return out + "]";
}

void WriteJson()
{
    static nn::Recorder snapshot;   // ~0.7 MB; copied under the lock, formatted outside it
    nn::IdMap maps[2];
    const uint32_t now = NowMs();
    std::string meta;
    AcquireSRWLockShared(&g_lock);
    snapshot = *g_rec;
    maps[0] = g_maps[0];
    maps[1] = g_maps[1];
    meta = MetaJson(now);
    ReleaseSRWLockShared(&g_lock);
    std::string body = "{" + meta + ",\"lists\":" + snapshot.Json(maps, now) + "}\n";
    CreateDirectoryA((ModuleDir() + "\\aimp-agent").c_str(), nullptr);
    const std::string dest = AgentPath("native-net.json"), temp = dest + ".tmp";
    if (FILE* f = fopen(temp.c_str(), "wb"))
    {
        const bool ok = fwrite(body.data(), 1, body.size(), f) == body.size();
        fclose(f);
        if (ok && MoveFileExA(temp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) ++g_jsonWrites;
    }
}

DWORD WINAPI CaptureThread(LPVOID)
{
    ULONGLONG lastJson = 0, lastDrain = 0;
    for (;;)
    {
        Sleep(250);
        PollOwners();
        const ULONGLONG now = GetTickCount64();
        if (now - lastDrain >= 1000) { DrainEvents(); lastDrain = now; }
        if (now - lastJson >= 2000) { WriteJson(); lastJson = now; }
    }
}

bool SignaturesMatch()
{
    for (const Signature& s : kSignatures)
    {
        uint8_t actual[32] = {};
        if (!SafeCopy(actual, reinterpret_cast<const void*>(g_base + s.rva), s.size) || memcmp(actual, s.bytes, s.size))
        {
            AIMP_ERR("native net: code at %06X differs from the analysed retail contract; capture stays off", unsigned(s.rva));
            return false;
        }
    }
    return true;
}

} // namespace

void NativeNetCaptureInstall()
{
    // native_net_inject needs the same neutral transports for its per-frame call point.
    if (!twin::NativeNetCapture() && !twin::NativeNetInject()) return;
    g_injectEnabled = twin::NativeNetInject();
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!SignaturesMatch()) return;
    g_rec = new (std::nothrow) nn::Recorder();
    g_scratch = static_cast<uint8_t*>(VirtualAlloc(nullptr, kScratchBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!g_rec || !g_scratch) { AIMP_ERR("native net: capture allocation failed"); return; }
    g_events.reserve(1024);
    g_startTick = GetTickCount64();
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    g_startUtcMs = ((uint64_t(ft.dwHighDateTime) << 32 | ft.dwLowDateTime) - 116444736000000000ULL) / 10000ULL;
    g_active.store(true, std::memory_order_release);
    const FunctionHook hooks[] = {
        {reinterpret_cast<void*>(g_base + kNetSendRva), reinterpret_cast<void*>(&NetSendDetour), reinterpret_cast<void**>(&g_netSendOriginal)},
        {reinterpret_cast<void*>(g_base + kRelayRva), reinterpret_cast<void*>(&RelayDetour), reinterpret_cast<void**>(&g_relayOriginal)},
    };
    g_hooksInstalled = HookFunctionBatch(hooks, 2);
    if (HANDLE t = CreateThread(nullptr, 0, &CaptureThread, nullptr, 0, nullptr)) CloseHandle(t);
    AIMP_INFO("native net capture ON (twin %s): hooks NetSend RVA%06X + relay RVA%06X %s; recording transports attach to owners "
              "[RVA%07X]/[RVA%07X] when they exist; output aimp-agent\\native-net.json, native-net-events.log",
              twin::Instance(), unsigned(kNetSendRva), unsigned(kRelayRva), g_hooksInstalled ? "installed" : "FAILED",
              unsigned(kRequestOwnerRva), unsigned(kApplyOwnerRva));
    if (g_injectEnabled) AIMP_INFO("native net inject ON (twin %s): twin-native-apply:B<id>:<hex> applies one apply message natively", twin::Instance());
}

const char* NativeNetCaptureCommand(const std::string& command)
{
    // twin-native-apply:B<id>:<hex payload>          (mailbox commands stop at 64 characters)
    // twin-native-apply-file:<label>                 aimp-agent\native-apply-<label>.txt holds "B<id>:<hex>"
    // Apply messages only: what a host sends to a client.
    static const char kPrefix[] = "twin-native-apply:", kFilePrefix[] = "twin-native-apply-file:";
    std::string text;
    if (command.rfind(kPrefix, 0) == 0) text = command.substr(sizeof(kPrefix) - 1);
    else if (command.rfind(kFilePrefix, 0) == 0)
    {
        const std::string label = command.substr(sizeof(kFilePrefix) - 1);
        if (label.empty() || label.size() > 40) return "native_apply_bad_label";
        for (char c : label)
            if (!isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return "native_apply_bad_label";
        FILE* f = fopen(AgentPath(("native-apply-" + label + ".txt").c_str()).c_str(), "rb");
        if (!f) return "native_apply_no_file";
        char buffer[1024] = {};
        const size_t n = fread(buffer, 1, sizeof(buffer) - 1, f);
        fclose(f);
        text.assign(buffer, n);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    }
    else return "unknown_twin_command";
    if (!g_injectEnabled || !g_active.load(std::memory_order_acquire)) return "native_apply_disabled";
    nn::IdMap map;
    AcquireSRWLockShared(&g_lock);
    map = g_maps[nn::Apply];
    ReleaseSRWLockShared(&g_lock);
    nn::ApplyRequest r;
    if (const char* refused = nn::ParseApplyRequest(text, map, r)) return refused;
    Injection j;
    j.id = r.id;
    j.size = r.size;
    memcpy(j.bytes, r.bytes, r.size);
    AcquireSRWLockExclusive(&g_injectLock);
    const bool queued = g_injectQueued < kMaxInjections;
    if (queued) g_injectQueue[g_injectQueued++] = j;
    g_injectPending.store(g_injectQueued != 0, std::memory_order_release);
    ReleaseSRWLockExclusive(&g_injectLock);
    if (!queued) return "native_apply_busy";
    AIMP_INFO("native net inject: B%u queued (%u bytes) for the next frame", unsigned(j.id), unsigned(j.size));
    return "native_apply_queued";
}

bool NativeNetCaptureOwnsTransport(int list, uintptr_t owner)
{
    uint32_t current = 0;
    return (list == nn::Request || list == nn::Apply) && g_active.load(std::memory_order_acquire) && owner &&
           SafeRead32(owner, current) && current == uint32_t(reinterpret_cast<uintptr_t>(&g_transports[list]));
}

std::string NativeNetCaptureStatusJson()
{
    if (!g_active.load(std::memory_order_acquire) || !g_rec) return "null";
    AcquireSRWLockShared(&g_lock);
    char head[512];
    snprintf(head, sizeof(head),
        "{\"hooks\":%s,\"transportA\":%s,\"transportB\":%s,\"foreign\":%u,\"frames\":%u,\"isHostCalls\":%u,\"flushes\":%u,\"sends\":%u,"
        "\"commits\":%u,\"lastCommit\":%u,\"applyDirect\":%d,\"phase\":%d,\"applied\":%u,\"mapsReady\":%s,\"unexpectedCalls\":%u,"
        "\"eventsDropped\":%llu,\"jsonWrites\":%u,\"lists\":",
        g_hooksInstalled ? "true" : "false", g_owner[0].installed ? "true" : "false", g_owner[1].installed ? "true" : "false",
        g_owner[0].foreign + g_owner[1].foreign, g_frames.load(), g_isHostCalls.load(), g_flushes.load(), g_sends.load(),
        g_commits.load(), g_lastCommit.load(), g_applyDirect == 0xFFFFFFFF ? -1 : int(g_applyDirect), g_phase == 0xFFFFFFFF ? -1 : int(g_phase),
        g_applied, g_maps[0].ready && g_maps[1].ready ? "true" : "false", g_unexpectedCalls,
        static_cast<unsigned long long>(g_eventsDropped), g_jsonWrites);
    std::string out = head + g_rec->Brief();
    ReleaseSRWLockShared(&g_lock);
    if (g_injectEnabled)
    {
        AcquireSRWLockShared(&g_injectLock);
        const InjectLog last = g_injectLast;
        const unsigned queued = g_injectQueued;
        ReleaseSRWLockShared(&g_injectLock);
        char inject[384];
        snprintf(inject, sizeof(inject),
            ",\"inject\":{\"queued\":%u,\"applied\":%u,\"faults\":%u,\"refused\":%u,\"last\":{\"ms\":%u,\"id\":%u,\"size\":%u,"
            "\"firstWord\":%u,\"returned\":%u,\"faulted\":%s,\"refused\":%s,\"code\":\"%08X\"}}",
            queued, g_injectApplied.load(), g_injectFaults.load(), g_injectRefused.load(), last.ms, last.id, last.size, last.firstWord,
            last.returned, last.faulted ? "true" : "false", last.refused ? "true" : "false", last.code);
        out += inject;
    }
    return out + "}";
}

} // namespace aimp
