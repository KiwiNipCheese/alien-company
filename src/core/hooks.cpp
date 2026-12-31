#include "core/hooks.h"
#include "core/log.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "MinHook.h"

namespace aimp {
namespace {
// Every MinHook enable/apply suspends every other thread of the game and waits
// until each one has really stopped (GetThreadContext). One slow thread holds
// the caller for that long; on the game thread that is a frozen frame.
FreezeTotals g_freeze;
SRWLOCK g_freezeLock = SRWLOCK_INIT;
void NoteFreeze(const void* target, const char* what)
{
    MH_FREEZE_STATS s{};
    MH_GetFreezeStats(&s);
    const unsigned ms = static_cast<unsigned>(s.totalUs / 1000);
    static unsigned lastSeen = 0;
    AcquireSRWLockExclusive(&g_freezeLock);
    if (s.freezes == lastSeen) { ReleaseSRWLockExclusive(&g_freezeLock); return; }  // nothing was frozen
    lastSeen = s.freezes;
    ++g_freeze.count;
    g_freeze.totalMs += ms;
    if (ms > g_freeze.maxMs) g_freeze.maxMs = ms;
    if (ms >= 1000) ++g_freeze.overOneSecond;
    ReleaseSRWLockExclusive(&g_freezeLock);
    if (ms < 50) return;
    HMODULE module = nullptr;
    char name[MAX_PATH] = "?";
    if (s.slowestStart && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                             reinterpret_cast<LPCSTR>(s.slowestStart), &module) && module)
    {
        char path[MAX_PATH] = {};
        if (GetModuleFileNameA(module, path, MAX_PATH))
        {
            const char* slash = strrchr(path, '\\');
            strncpy_s(name, slash ? slash + 1 : path, _TRUNCATE);
        }
    }
    const uintptr_t startRva = module ? s.slowestStart - reinterpret_cast<uintptr_t>(module) : s.slowestStart;
    AIMP_WARN("hooks: %s %p froze the process %u ms on thread %lu (%u threads, %u boosted, enumeration %llu us); slowest thread %lu "
              "suspend %llu us + stop %llu us, priority %d, start %s+%X, ip %08X",
              what, target, ms, GetCurrentThreadId(), s.threads, s.boosted, s.snapshotUs, s.slowestTid,
              s.slowestSuspendUs, s.slowestContextUs, s.slowestPriority, name, unsigned(startRva), unsigned(s.slowestIp));
}
// The open HookActivationBatch scopes of this thread: one queue, shared by
// nested scopes (depth), deleted when the outermost scope closes.
// `failed`: hooks of this queue whose activation failed (Commit() of a scope
// that saw one returns false).
struct OpenBatch { std::vector<void*> pending; unsigned depth = 0, failed = 0; };
thread_local OpenBatch* t_batch = nullptr;
volatile LONG g_batchFailures = 0;

// Activate every hook this thread queued: one MH_ApplyQueued (one freeze). The
// MinHook queue is process-wide, so this may also activate hooks another
// thread queued (they only go live earlier; that thread's own flush then finds
// them enabled). ApplyQueued stops at the first entry it cannot patch: every
// HookFunction that returned true promised its hook, so enable the rest one
// by one (MH_ERROR_ENABLED = already live). A hook that still fails leaves the
// MinHook queue, so no later activation trips over it again.
bool Flush(OpenBatch& batch)
{
    if (batch.pending.empty()) return true;
    std::vector<void*> targets;
    targets.swap(batch.pending);
    const MH_STATUS applied = MH_ApplyQueued();
    char what[48];
    _snprintf_s(what, sizeof(what), _TRUNCATE, "batch of %u from", unsigned(targets.size()));
    NoteFreeze(targets.front(), what);
    if (applied == MH_OK) return true;
    AIMP_ERR("hooks: activation of %u batched hooks failed: %d; enabling them one by one", unsigned(targets.size()), applied);
    unsigned failed = 0;
    for (void* target : targets)
    {
        const MH_STATUS st = MH_EnableHook(target);
        NoteFreeze(target, "retry");
        if (st == MH_OK || st == MH_ERROR_ENABLED) continue;
        MH_QueueDisableHook(target);
        ++failed;
        AIMP_ERR("hooks: MH_EnableHook(%p) failed after a failed batch: %d; hook stays inactive", target, st);
    }
    if (!failed) return true;
    batch.failed += failed;
    InterlockedIncrement(&g_batchFailures);
    return false;
}
} // namespace

FreezeTotals HookFreezeTotals()
{
    AcquireSRWLockShared(&g_freezeLock);
    const FreezeTotals out = g_freeze;
    ReleaseSRWLockShared(&g_freezeLock);
    return out;
}

HookActivationBatch::HookActivationBatch()
{
    if (!t_batch) t_batch = new OpenBatch;
    ++t_batch->depth;
    m_failedAtOpen = t_batch->failed;
}

HookActivationBatch::~HookActivationBatch() { Close(false); }

bool HookActivationBatch::Commit() { return Close(true); }

// Scopes close in reverse order of opening (RAII on one thread). A nested scope
// that closes without Commit() leaves its hooks queued for the enclosing one;
// the last scope to close always activates.
bool HookActivationBatch::Close(bool flush)
{
    if (!m_open) return m_ok;
    m_open = false;
    OpenBatch* batch = t_batch;
    if (!batch) return m_ok;  // unreachable: an open scope always has the thread's queue
    const bool last = --batch->depth == 0;
    // Honest for nested scopes too: false when any hook of this thread failed
    // to activate since this scope opened (in this flush or an inner one).
    if (flush || last) m_ok = Flush(*batch) && batch->failed == m_failedAtOpen;
    if (last)
    {
        t_batch = nullptr;
        delete batch;
    }
    return m_ok;
}

bool HookActivationFlush() { return t_batch ? Flush(*t_batch) : true; }

unsigned HookActivationPending() { return t_batch ? unsigned(t_batch->pending.size()) : 0u; }

unsigned HookActivationBatchFailures() { return static_cast<unsigned>(g_batchFailures); }

bool HooksInit()
{
    const MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED)
    {
        AIMP_ERR("MH_Initialize failed: %d", st);
        return false;
    }
    return true;
}

void HooksShutdown()
{
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
}

bool HookFunction(void* target, void* detour, void** outOriginal)
{
    MH_STATUS st = MH_CreateHook(target, detour, outOriginal);
    if (st != MH_OK) { AIMP_ERR("MH_CreateHook(%p) failed: %d", target, st); return false; }
    if (t_batch)
    {
        st = MH_QueueEnableHook(target);
        if (st != MH_OK)
        {
            MH_RemoveHook(target);
            AIMP_ERR("MH_QueueEnableHook(%p) failed: %d", target, st);
            return false;
        }
        t_batch->pending.push_back(target);
        return true;
    }
    st = MH_EnableHook(target);
    NoteFreeze(target, "enable");
    if (st != MH_OK) { AIMP_ERR("MH_EnableHook(%p) failed: %d", target, st); return false; }
    return true;
}

bool HookVTable(void** vtable, int index, void* detour, void** outOriginal)
{
    if (!vtable) { AIMP_ERR("HookVTable: null vtable (index %d)", index); return false; }
    return HookFunction(vtable[index], detour, outOriginal);
}

bool HookFunctionBatch(const FunctionHook* hooks, std::size_t count)
{
    if (!hooks || !count) return false;
    std::size_t created = 0;
    for (; created < count; ++created)
    {
        const auto& h = hooks[created];
        if (!h.target || !h.detour || !h.original ||
            MH_CreateHook(h.target, h.detour, h.original) != MH_OK) break;
    }
    if (created != count)
    {
        // No hook in this batch has been enabled, so its trampolines are not
        // in flight. Do not remove an existing hook which caused the failure.
        for (std::size_t n = 0; n < created; ++n) MH_RemoveHook(hooks[n].target);
        AIMP_ERR("HookFunctionBatch create failed at %u", unsigned(created));
        return false;
    }
    for (std::size_t n = 0; n < count; ++n)
        if (MH_QueueEnableHook(hooks[n].target) != MH_OK)
        {
            for (std::size_t j = 0; j < count; ++j)
            { MH_QueueDisableHook(hooks[j].target); MH_RemoveHook(hooks[j].target); }
            AIMP_ERR("HookFunctionBatch queue failed at %u", unsigned(n));
            return false;
        }
    if (t_batch)
    {
        // Join the open batch: its next Commit() activates these with the rest.
        for (std::size_t n = 0; n < count; ++n) t_batch->pending.push_back(hooks[n].target);
        return true;
    }
    const MH_STATUS applied = MH_ApplyQueued();
    NoteFreeze(hooks[0].target, "batch");
    if (applied == MH_OK) return true;
    // Activation can fail after a subset was patched. Disable only this batch
    // and retain trampolines: an original may already be executing through one.
    for (std::size_t n = 0; n < count; ++n) MH_QueueDisableHook(hooks[n].target);
    MH_ApplyQueued();
    AIMP_ERR("HookFunctionBatch activation failed");
    return false;
}

} // namespace aimp
