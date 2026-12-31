#include "game/read_watch.h"

#include "core/log.h"

#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {

constexpr int kMaxSites = 96;
struct Site { uintptr_t eip; DWORD thread; volatile long hits, phaseHits; };

PVOID          g_handler = nullptr;
uintptr_t      g_address = 0;
unsigned       g_length = 1;
volatile long* g_phase = nullptr;
bool           g_active = false;
char           g_label[64] = {};
Site           g_sites[kMaxSites] = {};
volatile long  g_recorded = 0;
volatile long  g_recordLock = 0;
volatile long  g_hits = 0;
volatile long  g_overflow = 0;
volatile long  g_generation = 0;
int            g_reported = 0;
DWORD          g_armedAt = 0;
DWORD          g_stoppedAt = 0;
uintptr_t      g_lastAddress = 0;   // kept after disarm for ReadWatchSites()

// DR7 fields for breakpoint 1: L1 is bit 2; R/W1 bits 20-21 (11 = read or
// write); LEN1 bits 22-23 (00 = 1 byte, 01 = 2, 11 = 4).
constexpr DWORD kDr7Mask = (1u << 2) | (0xFu << 20);
DWORD Dr7Enable(unsigned length)
{
    const DWORD len = length == 4 ? 3u : length == 2 ? 1u : 0u;
    return (1u << 2) | (0x3u << 20) | (len << 22);
}

void ForEachThread(void (*fn)(HANDLE, uintptr_t), uintptr_t arg)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te = {};
    te.dwSize = sizeof(te);
    const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
            HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
            if (!h) continue;
            fn(h, arg);
            CloseHandle(h);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
}

void ArmThread(HANDLE h, uintptr_t address)
{
    if (SuspendThread(h) == (DWORD)-1) return;
    CONTEXT ctx = {};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(h, &ctx)) {
        ctx.Dr1 = address;
        ctx.Dr7 = (ctx.Dr7 & ~kDr7Mask) | Dr7Enable(g_length);
        ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        SetThreadContext(h, &ctx);
    }
    ResumeThread(h);
}

void DisarmThread(HANDLE h, uintptr_t)
{
    if (SuspendThread(h) == (DWORD)-1) return;
    CONTEXT ctx = {};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(h, &ctx)) {
        ctx.Dr1 = 0;
        ctx.Dr7 &= ~static_cast<DWORD_PTR>(kDr7Mask);
        ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        SetThreadContext(h, &ctx);
    }
    ResumeThread(h);
}

struct CurrentThreadOp { DWORD threadId; uintptr_t address; bool arm; long generation; };

// A thread cannot change its own debug registers through GetThreadContext;
// a short-lived helper does it after the caller returns (as write_watch does).
DWORD WINAPI ApplyToCurrentThread(LPVOID opaque)
{
    CurrentThreadOp* op = static_cast<CurrentThreadOp*>(opaque);
    if (op->generation == g_generation) {
        HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, op->threadId);
        if (h) {
            if (op->arm) ArmThread(h, op->address); else DisarmThread(h, 0);
            CloseHandle(h);
        }
    }
    delete op;
    return 0;
}

void ApplyToCallingThreadAsync(bool arm, uintptr_t address, long generation)
{
    CurrentThreadOp* op = new CurrentThreadOp{GetCurrentThreadId(), address, arm, generation};
    HANDLE helper = CreateThread(nullptr, 0, ApplyToCurrentThread, op, 0, nullptr);
    if (helper) CloseHandle(helper); else delete op;
}

LONG CALLBACK Handler(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    // Bit 1 of DR6 says breakpoint 1 fired. Everything else belongs to others.
    if ((ep->ContextRecord->Dr6 & 0x2) == 0) return EXCEPTION_CONTINUE_SEARCH;
    ep->ContextRecord->Dr6 &= ~static_cast<DWORD_PTR>(0x2);
    // Data breakpoints trap after the access completes: EIP is the resume
    // address, one instruction past the read or write. No logging here; a
    // vectored handler runs on an arbitrary thread in an arbitrary state.
    const uintptr_t eip = static_cast<uintptr_t>(ep->ContextRecord->Eip);
    const bool inPhase = g_phase && *g_phase > 0;
    InterlockedIncrement(&g_hits);
    bool known = false;
    const long n = g_recorded;
    for (long i = 0; i < n; ++i) {
        if (g_sites[i].eip == eip) {
            InterlockedIncrement(&g_sites[i].hits);
            if (inPhase) InterlockedIncrement(&g_sites[i].phaseHits);
            known = true;
            break;
        }
    }
    if (!known) {
        if (InterlockedCompareExchange(&g_recordLock, 1, 0) == 0) {
            bool dup = false;
            for (long i = 0; i < g_recorded; ++i) if (g_sites[i].eip == eip) { dup = true; InterlockedIncrement(&g_sites[i].hits); break; }
            if (!dup) {
                if (g_recorded < kMaxSites) {
                    const long index = g_recorded;
                    g_sites[index].eip = eip;
                    g_sites[index].thread = GetCurrentThreadId();
                    g_sites[index].hits = 1;
                    g_sites[index].phaseHits = inPhase ? 1 : 0;
                    MemoryBarrier();
                    g_recorded = index + 1;
                } else InterlockedIncrement(&g_overflow);
            }
            InterlockedExchange(&g_recordLock, 0);
        } else InterlockedIncrement(&g_overflow);
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

void Describe(char* out, size_t size, uintptr_t address)
{
    const uintptr_t game = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    MEMORY_BASIC_INFORMATION region = {};
    if (VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof(region))) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(region.AllocationBase);
        char module[MAX_PATH] = {};
        if (base == game) { _snprintf_s(out, size, _TRUNCATE, "AI.exe+%06X", static_cast<unsigned>(address - base)); return; }
        if (base && GetModuleFileNameA(reinterpret_cast<HMODULE>(base), module, sizeof(module))) {
            const char* name = strrchr(module, '\\');
            name = name ? name + 1 : module;
            _snprintf_s(out, size, _TRUNCATE, "%s+%06X", name, static_cast<unsigned>(address - base));
            return;
        }
    }
    _snprintf_s(out, size, _TRUNCATE, "absolute %08X", static_cast<unsigned>(address));
}

} // namespace

bool ReadWatchArm(uintptr_t address, unsigned lengthBytes, const char* label, volatile long* phaseFlag)
{
    ReadWatchDisarm();
    if (!address || (lengthBytes != 1 && lengthBytes != 2 && lengthBytes != 4) || (address % lengthBytes)) return false;
    if (!g_handler) {
        g_handler = AddVectoredExceptionHandler(1, Handler);
        if (!g_handler) { AIMP_ERR("read watch: could not install exception handler"); return false; }
    }
    g_address = address; g_lastAddress = address; g_length = lengthBytes; g_phase = phaseFlag;
    g_hits = 0; g_recorded = 0; g_recordLock = 0; g_overflow = 0; g_reported = 0; g_stoppedAt = 0;
    memset(g_sites, 0, sizeof(g_sites));
    _snprintf_s(g_label, sizeof(g_label), _TRUNCATE, "%s", label ? label : "?");
    g_active = true;
    g_armedAt = GetTickCount();
    const long generation = InterlockedIncrement(&g_generation);
    ForEachThread(ArmThread, address);
    ApplyToCallingThreadAsync(true, address, generation);
    AIMP_INFO("read watch [%s]: census of %u-byte reads/writes at %08X (DR1); sites are logged once, summary on stop",
              g_label, lengthBytes, static_cast<unsigned>(address));
    return true;
}

void ReadWatchDisarm()
{
    if (!g_active) return;
    g_active = false;
    g_stoppedAt = GetTickCount();
    const long generation = InterlockedIncrement(&g_generation);
    ForEachThread(DisarmThread, 0);
    ApplyToCallingThreadAsync(false, 0, generation);
    ReadWatchPoll();
    const long n = g_recorded;
    AIMP_INFO("read watch [%s]: STOP after %lums: %ld hit(s), %ld distinct site(s), %ld unrecorded; summary sorted by hits:",
              g_label, GetTickCount() - g_armedAt, g_hits, n, g_overflow);
    Site copy[kMaxSites];
    memcpy(copy, g_sites, sizeof(Site) * n);
    for (long i = 0; i < n; ++i) {
        long best = i;
        for (long j = i + 1; j < n; ++j) if (copy[j].hits > copy[best].hits) best = j;
        Site t = copy[i]; copy[i] = copy[best]; copy[best] = t;
        char where[96]; Describe(where, sizeof(where), copy[i].eip);
        AIMP_INFO("  %-22s hits=%ld inPhase=%ld thread=%lu", where, copy[i].hits, copy[i].phaseHits, copy[i].thread);
    }
    g_address = 0;
}

bool ReadWatchActive() { return g_active; }

size_t ReadWatchSites(ReadWatchSite* out, size_t max, ReadWatchSummary* summary)
{
    const long n = g_recorded;
    size_t copied = 0;
    for (long i = 0; i < n && copied < max; ++i, ++copied)
        out[copied] = ReadWatchSite{g_sites[i].eip, g_sites[i].thread, g_sites[i].hits};
    if (summary) {
        summary->address = g_lastAddress; summary->hits = g_hits; summary->sites = n; summary->overflow = g_overflow;
        summary->elapsedMs = g_armedAt ? (g_active ? GetTickCount() : g_stoppedAt) - g_armedAt : 0;
    }
    return copied;
}

void ReadWatchPoll()
{
    while (g_reported < g_recorded) {
        const Site& s = g_sites[g_reported];
        char where[96]; Describe(where, sizeof(where), s.eip);
        AIMP_INFO("read watch [%s]: access completed before %s (thread %lu, phase=%s)",
                  g_label, where, s.thread, s.phaseHits ? "open" : "closed");
        ++g_reported;
    }
    if (g_active && GetTickCount() - g_armedAt > 90000) {
        AIMP_INFO("read watch [%s]: 90 s limit reached", g_label);
        ReadWatchDisarm();
    }
}

} // namespace aimp
