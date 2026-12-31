#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <atomic>
namespace aimp {
// Explicit, short unattended pose/sight trial. Manual controls keep their
// foreground requirements. Native actor/health/rig/lease guards still apply.
inline std::atomic<DWORD> testUntil{0};
inline uint32_t testGeneration=0; // AgentControlPoll's single owner only.
inline bool TestLeaseActive() {
    const auto until=testUntil.load(std::memory_order_relaxed);
    return until && static_cast<LONG>(until-GetTickCount())>0;
}
inline void TestLeaseEnd() {testUntil.store(0,std::memory_order_relaxed);}
inline void TestLeaseBegin(uint32_t generation) {
    testGeneration=generation;testUntil.store(GetTickCount()+30000,std::memory_order_relaxed);
}
inline bool TestLeasePoll(uint32_t generation) {
    if(testUntil.load(std::memory_order_relaxed) && (generation!=testGeneration || !TestLeaseActive())) {
        TestLeaseEnd();return true;
    }
    return false;
}
}
