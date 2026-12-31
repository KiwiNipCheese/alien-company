#pragma once
#include <cstdint>
#include <cstring>

// Host: co-op ends at a level exit (a level the mod does not cover, a change that was refused), and this game takes the exit alone. Pure (tools/test_exit_alone.cpp).
//
// The partner's copy goes first, then the level. Until 0.10.29 the switch was queued in the very frame the session ended: the level took the copy apart itself,
// in an order of its own, its script object was asked for a body that was gone (AI.exe+4C359C) and the host's game stood still for good. Every change the session carries has always waited like this; 0.3 s as a rule.
namespace aimp::exit_alone {
struct Pending {
    enum class Do : uint8_t { Nothing, Wait, Go, GoLate, Forget };
    bool active = false; char level[72]{}; uint32_t since = 0, generation = 0;
    bool Begin(const char* name, uint32_t world, uint32_t now) {
        if (!name || !*name || std::strlen(name) >= sizeof(level)) return false;
        active = true; std::memcpy(level, name, std::strlen(name) + 1); since = now; generation = world; return true; }
    // `gone`: nothing of the partner's is left in this world. A copy that does not go holds nobody back longer than `limitMs`.
    Do Step(bool gone, uint32_t world, uint32_t now, uint32_t limitMs) {
        if (!active) return Do::Nothing;
        if (world != generation) { active = false; return Do::Forget; }      // another world by itself (a save loaded meanwhile)
        if (gone) { active = false; return Do::Go; }
        if (now - since >= limitMs) { active = false; return Do::GoLate; }
        return Do::Wait; }
};
}  // namespace aimp::exit_alone
