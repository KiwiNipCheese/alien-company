#pragma once
#include <cstddef>

namespace aimp {

bool HooksInit();
void HooksShutdown();

// Hook one entry of a COM vtable. `index` is the slot number, `detour` the
// replacement, and `outOriginal` receives the trampoline to the real method.
bool HookVTable(void** vtable, int index, void* detour, void** outOriginal);

// Hook a plain exported function by address.
bool HookFunction(void* target, void* detour, void** outOriginal);

struct FunctionHook { void* target; void* detour; void** original; };
// Prepare every trampoline before one queued activation; all or nothing.
// Never enables unrelated disabled hooks. Outside a HookActivationBatch the
// hooks are active on return; inside one they join it (queued, active at its
// next Commit()), like HookFunction.
bool HookFunctionBatch(const FunctionHook* hooks, std::size_t count);

// Every hook activation (HookFunction, or one HookFunctionBatch) suspends all
// other threads of the process and waits until each has stopped. Running
// totals of those freezes; a freeze of >= 50 ms is logged with its slowest thread.
struct FreezeTotals { unsigned count = 0, totalMs = 0, maxMs = 0, overOneSecond = 0; };
FreezeTotals HookFreezeTotals();

// While one is open on a thread, HookFunction there only creates its hook (the
// trampoline in *original is callable at once) and queues the activation. The
// queue is per thread; nested batches share the outermost one's queue.
//
// Commit() activates EVERYTHING this thread has queued so far in ONE freeze
// (none when nothing is queued), nested or not, and returns true only when
// every one of those hooks is live. A caller that needs its hooks live before
// the outermost batch ends (it calls native code through them, or tells
// another thread to) must Commit() its own (nested) batch or call
// HookActivationFlush(). A nested batch that ends without Commit() leaves its
// hooks to the enclosing batch; the outermost one always activates on
// destruction. The Present tick and the boot thread each run inside one
// (d3d11_hooks.cpp, dllmain.cpp), so lazy installers there freeze the game
// once per frame instead of once per hook.
//
// A failed activation falls back to enabling each queued hook on its own;
// only hooks that still fail stay inactive (logged, their MinHook queue entry
// cleared, counted by HookActivationBatchFailures()).
class HookActivationBatch {
public:
    HookActivationBatch();
    ~HookActivationBatch();
    HookActivationBatch(const HookActivationBatch&) = delete;
    HookActivationBatch& operator=(const HookActivationBatch&) = delete;
    // True when every hook this thread queued so far is active and none failed
    // to activate since this scope opened.
    bool Commit();
private:
    bool Close(bool flush);
    bool m_open = true;
    bool m_ok = true;
    unsigned m_failedAtOpen = 0;
};
// Commit() without a batch object: activates whatever this thread has queued
// (true when nothing is queued or no batch is open).
bool HookActivationFlush();
// Hooks this thread has queued and not yet activated (0 outside a batch).
unsigned HookActivationPending();
// Activations in this process that left at least one queued hook inactive.
unsigned HookActivationBatchFailures();

} // namespace aimp
