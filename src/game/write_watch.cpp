#include "game/write_watch.h"

#include "core/log.h"

#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>

namespace aimp {
namespace {

PVOID     g_handler = nullptr;
uintptr_t g_addr    = 0;
bool      g_active  = false;
char      g_label[64] = {};

// Distinct writing instructions seen so far. A field written from several
// places is itself informative -- physics and animation may both touch it --
// so they are all reported, but each only once.
uintptr_t g_seen[16] = {};
DWORD     g_seenThread[16] = {};
struct WriterContext { DWORD eax, ecx, edx, esi, edi, esp, returnCandidate; };
WriterContext g_context[16] = {};
volatile long g_recorded = 0;
volatile long g_recordLock = 0;
volatile long g_hits = 0;
volatile bool g_wantDisarm = false;
volatile long g_generation = 0;
int       g_reported = 0;

constexpr int kMaxDistinct = 8;
constexpr long kMaxHits    = 400;

// DR7 bits for breakpoint 0: L0 enables it, then a 4-bit field selects the
// R/W0=01 means WRITE; 11 means READ OR WRITE. LEN0=11 means four bytes.
constexpr DWORD kDr7Mask = 0x3u | (0xFu << 16);
constexpr DWORD kDr7Enable = (1u << 0) | (0x1u << 16) | (0x3u << 18);
static_assert(((kDr7Enable >> 16) & 3) == 1, "must be write-only");

DWORD StackTop(DWORD esp)
{
    __try { return *reinterpret_cast<const DWORD*>(esp); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

void ForEachThread(void (*fn)(HANDLE, uintptr_t), uintptr_t arg)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    THREADENTRY32 te = {};
    te.dwSize = sizeof(te);
    const DWORD self = GetCurrentThreadId();
    const DWORD pid  = GetCurrentProcessId();

    if (Thread32First(snap, &te))
    {
        do
        {
            if (te.th32OwnerProcessID != pid) continue;
            if (te.th32ThreadID == self) continue;   // not our own thread
            HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT |
                                  THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
            if (!h) continue;
            fn(h, arg);
            CloseHandle(h);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
}

void ArmThread(HANDLE h, uintptr_t addr)
{
    // The context has to be read and written with the thread stopped, or the
    // debug registers can be clobbered by the thread's own scheduling.
    if (SuspendThread(h) == (DWORD)-1) return;

    CONTEXT ctx = {};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(h, &ctx))
    {
        ctx.Dr0 = addr;
        ctx.Dr7 = (ctx.Dr7 & ~kDr7Mask) | kDr7Enable;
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
    if (GetThreadContext(h, &ctx))
    {
        ctx.Dr0 = 0;
        ctx.Dr7 &= ~static_cast<DWORD_PTR>(kDr7Mask);
        ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        SetThreadContext(h, &ctx);
    }
    ResumeThread(h);
}

struct CurrentThreadOp
{
    DWORD     threadId;
    uintptr_t addr;
    bool      arm;
    long      generation;
};

// GetThreadContext cannot be used to change the debug registers of the calling
// thread. The probes are armed from Present, which is commonly also the game's
// main thread, so simply skipping "self" can miss the most interesting writer.
// A short-lived helper is allowed to suspend that thread and update its context
// after this function returns. The same route is required when disarming or the
// breakpoint would remain live on the Present thread.
DWORD WINAPI ApplyToCurrentThread(LPVOID opaque)
{
    CurrentThreadOp* op = static_cast<CurrentThreadOp*>(opaque);
    if (op->generation != g_generation)
    {
        delete op;
        return 0;
    }
    HANDLE h = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT |
                          THREAD_SUSPEND_RESUME, FALSE, op->threadId);
    if (h)
    {
        if (op->arm) ArmThread(h, op->addr);
        else         DisarmThread(h, 0);
        CloseHandle(h);
    }
    delete op;
    return 0;
}

void ApplyToCallingThreadAsync(bool arm, uintptr_t addr, long generation)
{
    CurrentThreadOp* op = new CurrentThreadOp{GetCurrentThreadId(), addr, arm,
                                               generation};
    HANDLE helper = CreateThread(nullptr, 0, ApplyToCurrentThread, op, 0, nullptr);
    if (helper)
        CloseHandle(helper);
    else
        delete op;
}

LONG CALLBACK Handler(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP)
        return EXCEPTION_CONTINUE_SEARCH;
    // Bit 0 of DR6 says breakpoint 0 fired. Anything else belongs to the game
    // and must pass through untouched.
    if ((ep->ContextRecord->Dr6 & 0x1) == 0)
        return EXCEPTION_CONTINUE_SEARCH;

    ep->ContextRecord->Dr6 = 0;

    // CRITICAL: once the breakpoint is armed this handler must ALWAYS consume
    // the exception, even after we have stopped caring about it.
    //
    // The first version stopped at a hit cap by clearing a flag and then
    // declining the exception -- but the debug registers were still armed, so
    // the next write raised a single-step that nothing in the process handled,
    // and the game died instantly. Disarming means clearing DR7 on every
    // thread, which cannot be done from inside an exception handler; so the
    // handler keeps swallowing hits and asks the render thread to disarm.
    if (g_recorded < kMaxDistinct && g_hits < kMaxHits)
    {
        // x86 data breakpoints trap after the memory-writing instruction has
        // completed. EIP is therefore the resume address. It uniquely names a
        // write site, but the actual store is the instruction immediately
        // before it and may be a variable number of bytes long.
        const uintptr_t eip = static_cast<uintptr_t>(ep->ContextRecord->Eip);
        InterlockedIncrement(&g_hits);

        // No logging from here. A vectored handler runs on an arbitrary thread
        // in an arbitrary state, and the log does file I/O through the CRT --
        // re-entering that from an exception context is its own way to crash.
        // The addresses are buffered and printed from the render thread.
        // Several game threads can hit the same data breakpoint together. Do
        // not block inside the exception handler, but serialize this tiny
        // table update when the lock is immediately available. Publishing the
        // count last also prevents Poll from reading a half-written entry.
        if (InterlockedCompareExchange(&g_recordLock, 1, 0) == 0)
        {
            bool known = false;
            for (int i = 0; i < g_recorded; ++i)
                if (g_seen[i] == eip) { known = true; break; }

            if (!known && g_recorded < kMaxDistinct)
            {
                const long index = g_recorded;
                g_seen[index] = eip;
                g_seenThread[index] = GetCurrentThreadId();
                const CONTEXT& c = *ep->ContextRecord;
                g_context[index] = {c.Eax, c.Ecx, c.Edx, c.Esi, c.Edi, c.Esp, StackTop(c.Esp)};
                MemoryBarrier();
                g_recorded = index + 1;
            }
            InterlockedExchange(&g_recordLock, 0);
        }
    }
    else
    {
        g_wantDisarm = true;
    }

    return EXCEPTION_CONTINUE_EXECUTION;
}

} // namespace

bool WriteWatchArm(uintptr_t addr, const char* label)
{
    WriteWatchDisarm();

    g_addr = addr;
    g_hits = 0;
    g_recorded = 0;
    g_recordLock = 0;
    g_reported = 0;
    g_wantDisarm = false;
    _snprintf_s(g_label, sizeof(g_label), _TRUNCATE, "%s", label ? label : "?");

    if (!g_handler)
    {
        // First in the chain, so we see the exception before anything else can
        // claim it.
        g_handler = AddVectoredExceptionHandler(1, Handler);
        if (!g_handler)
        {
            AIMP_ERR("write watch: could not install exception handler");
            return false;
        }
    }

    g_active = true;
    const long generation = InterlockedIncrement(&g_generation);
    ForEachThread(ArmThread, addr);
    ApplyToCallingThreadAsync(true, addr, generation);
    AIMP_INFO("write watch [%s]: watching 4 bytes at %08X for writes",
              g_label, static_cast<unsigned>(addr));
    return true;
}

void WriteWatchDisarm()
{
    if (!g_addr) return;
    g_active = false;
    const long generation = InterlockedIncrement(&g_generation);
    ForEachThread(DisarmThread, 0);
    ApplyToCallingThreadAsync(false, 0, generation);
    g_addr = 0;
}

bool WriteWatchActive() { return g_active; }

void WriteWatchPoll()
{
    // Runs on the render thread, where logging and thread suspension are safe.
    while (g_reported < g_recorded)
    {
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        const uintptr_t address = g_seen[g_reported];
        MEMORY_BASIC_INFORMATION region = {};
        const bool inGame = VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof(region)) &&
            reinterpret_cast<uintptr_t>(region.AllocationBase) == base;
        AIMP_INFO("write watch [%s]: write completed before %s%08X (resume EIP, thread %lu)",
            g_label, inGame ? "AI.exe+" : "absolute ",
            static_cast<unsigned>(inGame ? address-base : address), g_seenThread[g_reported]);
        const WriterContext& c = g_context[g_reported];
        AIMP_INFO("  writer registers: eax=%08X ecx=%08X edx=%08X esi=%08X edi=%08X esp=%08X stackTop=%08X (return candidate only)",
            c.eax,c.ecx,c.edx,c.esi,c.edi,c.esp,c.returnCandidate);
        ++g_reported;
    }

    if (g_wantDisarm && g_addr)
    {
        AIMP_INFO("write watch [%s]: %ld hit(s), %ld distinct writer(s) -- disarming",
                  g_label, g_hits, g_recorded);
        WriteWatchDisarm();
        g_wantDisarm = false;
    }
}

} // namespace aimp
