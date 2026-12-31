#pragma once
#include <atomic>
#include <cstdint>
#include <windows.h>

// This process's own player looks at a screen that no longer halts the world (game/running_screens.h): its input is neutral. Renewed by every frame
// pass; a promise nobody renews is over after kMs, so nothing can leave a player behind that does not move.
namespace aimp::screen_gate {
constexpr uint32_t kMs=500;
inline std::atomic<uintptr_t> body{0};
inline std::atomic<uint32_t> at{0};
inline void Hold(uintptr_t b){at.store(uint32_t(GetTickCount64()),std::memory_order_relaxed);body.store(b,std::memory_order_release);}
inline void Free(){body.store(0,std::memory_order_release);}
inline bool InputHeld(uintptr_t b){return b&&body.load(std::memory_order_acquire)==b&&uint32_t(GetTickCount64())-at.load(std::memory_order_relaxed)<=kMs;}
}
