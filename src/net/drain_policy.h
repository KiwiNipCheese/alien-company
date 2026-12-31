#pragma once
#include <cstdint>
#include <cstring>
#include <initializer_list>

// The drain before a level change: everything of the partner is put away, then the world is unloaded. The rule: no
// holder keeps both in the dark. Each one has about two seconds; then its records are forgotten (game/partner_leftovers.cpp), then the
// copy's body goes although a feature says it is not done, and what is left after that is left behind with the world that goes
// (LoadChannelDrainAbandon). Ordinary drains took 0.03 to 0.3 s. Pure policy, tested in tools/test_drain_policy.cpp.
namespace aimp::drain_policy {
constexpr uint32_t kForgetMs = 2000;    // one holder
constexpr uint32_t kLetGoMs = 3000;
constexpr uint32_t kAbandonMs = 5000;
constexpr uint32_t kMostMs = 12000;     // holders that take turns
// A grab is not left behind like that: a level unloaded with the copy still in the Alien's hands hung both games for good. It is cut
// short within a second by itself, and forced to its end after three (npc_paired_leftover.h Leaves). One that stands all the same may be left behind only where the
// world is loaded anew in place; a level is never unloaded under it, the change is put off until the grab is gone (LoadChannelDrainAbandon). Below the 20 s a
// ready host waits for its friend (ChangeReadyMs).
constexpr uint32_t kGrabMs = 12000;
inline bool Grab(const char* holder) {
    for (const char* g : {"attacker_action_current", "victim_action_current", "row_in_native_phase", "npc_grab"}) if (!std::strcmp(g, holder)) return true;
    return false;
}
constexpr uint32_t kFrameMs = 250;      // a frame counts for this much at most: a PC that stands still for five seconds has not waited for anybody
enum class Act : uint8_t { Wait, Forget, LetGo, Abandon };
struct Drain {
    char holder[64]{};
    uint32_t held = 0, total = 0, last = 0;
    bool running = false, letGo = false, abandoned = false;
    uint8_t done = 0;                   // of this holder: 1 forgotten, 2 let go
    // holder: "" when nothing holds. One act a call, each once per holder; Abandon once per drain.
    Act Step(const char* now_, uint32_t now) {
        const char* name = now_ ? now_ : "";
        const uint32_t frame = running ? now - last : 0;
        const uint32_t ms = frame > kFrameMs ? kFrameMs : frame;
        running = true; last = now; if (!Grab(name)) total += ms;      // a grab's time is its own: what comes after it still gets its two seconds
        if (!*name) { holder[0] = 0; held = 0; done = 0; return Act::Wait; }
        if (std::strncmp(name, holder, sizeof(holder) - 1)) {
            size_t n = 0;
            for (; name[n] && n + 1 < sizeof(holder); ++n) holder[n] = name[n];
            holder[n] = 0; held = 0; done = 0;
        }
        else held += ms;
        if (abandoned) return Act::Wait;
        if (Grab(name)) { if (held >= kGrabMs) { held = 0; return Act::Abandon; } }      // may be refused (LoadChannelDrainAbandon): asked again
        else if (held >= kAbandonMs || total >= kMostMs) { abandoned = true; return Act::Abandon; }
        if (held >= kLetGoMs && done < 2) { done = 2; if (!letGo) { letGo = true; return Act::LetGo; } }
        if (held >= kForgetMs && done < 1) { done = 1; return Act::Forget; }
        return Act::Wait;
    }
};
}  // namespace aimp::drain_policy
