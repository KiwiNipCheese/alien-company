#pragma once
#include <cstdint>

// The engine's one lock for all its scripts (AI.exe+134EF48) after a fault that somebody caught. Pure (tools/test_script_lock.cpp); script_lock_guard.cpp runs it.
//
// A fault inside the engine is caught further up, and the work goes on there, but what the broken-off functions had locked stays locked: 32 bit C++ code gives nothing
// back on that way. The host's main thread stood at its next frame with that lock held three times, once per fault, and waited for a worker that waited for the lock. At the frame boundary a thread holds it exactly as often as it always does there; what is more, after a fault of its own, is left over.
namespace aimp::script_lock {
struct Thread { uint32_t tid = 0, usual = 0, faults = 0; };
struct Guard {
    static constexpr unsigned kThreads = 8;
    Thread threads[kThreads]; unsigned count = 0, given = 0, times = 0;
    // The calling thread `tid` is at the boundary, holds the lock `held` times itself (0: it does not own it) and has had `faults` faults so far.
    // How many of them it has to give back.
    unsigned Boundary(uint32_t tid, unsigned held, uint32_t faults) {
        Thread* t = nullptr;
        for (unsigned i = 0; i < count; ++i) if (threads[i].tid == tid) t = &threads[i];
        if (!t) {      // seen for the first time: nobody knows what is usual here, so nothing is taken from it
            if (count < kThreads) threads[count++] = {tid, held, faults};
            return 0; }
        const bool faulted = faults != t->faults; t->faults = faults;
        if (!faulted) { t->usual = held; return 0; }
        if (held <= t->usual) return 0;
        const unsigned over = held - t->usual; given += over; ++times; return over; }
};
}  // namespace aimp::script_lock
