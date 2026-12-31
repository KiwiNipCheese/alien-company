#pragma once
#include <cstdint>

// The host waits for its friend at the start of a new level ([net] wait_for_friend; net/load_wait.h). Pure, real-time ms.
//
// A level carried by image: the host switches alone, serves an image of its new world and used to play on while the friend
// loaded it, about a minute. Mission 4's opening ran without the friend, who then arrived among people who had already left
// (the first session between two PCs). So once the image is taken the host's world stands still until the friend
// has loaded it. Ends at once when nobody asks for it any more (the friend is gone, the barrier failed, another image has to
// be made: it needs running frames), by the host player's key, or after the cap; it does not start again for the same load.
namespace aimp::load_wait {
constexpr uint64_t kAskedMs = 2000;     // the load channel asks again every tick; silent this long, nobody asks
enum class Phase : uint8_t { Idle = 0, Holding = 1, Spent = 2 };
inline const char* PhaseName(Phase p) { return p == Phase::Holding ? "holding" : p == Phase::Spent ? "spent" : "idle"; }
struct In {
    uint64_t now = 0;
    uint64_t askedAt = 0;               // when the load channel last said something (0: never)
    bool asked = false;                 // ... and whether it wants the wait
    bool cancel = false;                // the host player's key
    uint32_t capMs = 180000;
};
struct Policy {
    Phase phase = Phase::Idle;
    uint64_t since = 0;
    uint32_t holds = 0, lastMs = 0;
    const char* ended = "never_held";
    bool Holding() const { return phase == Phase::Holding; }
    // True while the world is to stand still.
    bool Step(const In& in) {
        const bool asked = in.asked && in.askedAt && in.now - in.askedAt < kAskedMs;
        const auto stop = [&](Phase next, const char* why) { lastMs = uint32_t(in.now - since); ended = why; phase = next; };
        switch (phase) {
        case Phase::Idle:
            if (asked && in.capMs) { phase = Phase::Holding; since = in.now; ++holds; ended = "holding"; }
            break;
        case Phase::Holding:
            if (!in.asked) stop(Phase::Idle, "friend_loaded_or_gone");
            else if (!asked) stop(Phase::Idle, "nobody_asks");
            else if (in.cancel) stop(Phase::Spent, "host_went_on");
            else if (in.now - since >= in.capMs) stop(Phase::Spent, "waited_long_enough");
            break;
        case Phase::Spent:
            if (!asked) phase = Phase::Idle;
            break;
        }
        return Holding();
    }
};
}  // namespace aimp::load_wait
