#pragma once
#include <cstdint>

// What the friend sees while its game joins the host's world (net/arrival_cover.h). Pure, real-time ms.
//
// At a level change by image the friend's game enters the level by itself first ([net] level_together): a world nobody else is in,
// thrown away as soon as the host's image is there. It used to be shown for about five seconds, could be walked in and had already
// begun to talk; then came a second loading screen, the level again from inside the host's place, a jump, and the partner. From the arrival in that world until the friend stands beside the host the picture is covered, and
// the world nobody is in stands still.
//
// The cover always ends: with the arrival, at once when the load channel no longer wants it (every failure, the host gone, the
// session over), kAdmitMs after the load if the partner's body does not come, and after capMs whatever happens. After the cap it
// does not come back for the same arrival.
namespace aimp::arrival_cover {
constexpr uint32_t kCapMs = 120000;     // the host's own level load, its image and the transfer took 15 s live, 60 s on a slow PC
constexpr uint32_t kAdmitMs = 3000;     // from "playing" to the partner's body: 1.3 s live
enum class Phase : uint8_t { Off = 0, On = 1, Spent = 2 };
inline const char* PhaseName(Phase p) { return p == Phase::On ? "on" : p == Phase::Spent ? "spent" : "off"; }
// What the load channel says every tick.
struct Want {
    bool arriving = false;              // this game's player is on its way into the host's world: nothing worth seeing
    bool halt = false;                  // ... in a world that will be thrown away, and nothing of the mod's waits for its frames
    bool admitting = false;             // loaded and placed; the partner's body is still being made
};
struct In {
    uint64_t now = 0;
    Want want;
    bool allowed = true;                // [net] arrival_cover
    uint32_t capMs = kCapMs;
};
struct Policy {
    Phase phase = Phase::Off;
    uint64_t since = 0, admittingSince = 0;
    uint32_t covers = 0, lastMs = 0;
    const char* ended = "never_covered";
    bool halting = false, haltSpent = false;
    bool Covering() const { return phase == Phase::On; }
    void Step(const In& in) {
        const auto stop = [&](Phase next, const char* why) { lastMs = uint32_t(in.now - since); ended = why; phase = next; };
        const bool wanted = in.allowed && in.want.arriving;
        if (!in.want.admitting) admittingSince = 0;
        else if (!admittingSince) admittingSince = in.now ? in.now : 1;
        switch (phase) {
        case Phase::Off:
            if (wanted && in.capMs) { phase = Phase::On; since = in.now; ++covers; ended = "covering"; haltSpent = false; }
            break;
        case Phase::On:
            if (in.now - since >= in.capMs) stop(Phase::Spent, "waited_long_enough");
            else if (wanted) break;
            else if (!in.allowed || !in.want.admitting) stop(Phase::Off, in.want.admitting ? "switched_off" : "arrived_or_given_up");
            else if (in.now - admittingSince >= kAdmitMs) stop(Phase::Spent, "the_partner_takes_too_long");
            break;
        case Phase::Spent:
            if (!in.want.arriving && !in.want.admitting) phase = Phase::Off;
            break;
        }
        // The halt never outlives the cover, and it is given up for good once something of the mod's needs a frame of that world.
        const bool halt = Covering() && in.want.halt && !haltSpent;
        if (halting && !halt && Covering() && in.want.arriving) haltSpent = true;
        halting = halt;
    }
};
}  // namespace aimp::arrival_cover