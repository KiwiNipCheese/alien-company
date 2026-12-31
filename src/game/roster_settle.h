#pragma once
#include <cstdint>

// When a freshly loaded level's authored NPC list counts as complete (CheckpointWorldReady, CheckpointWorldSettled). Pure.
//
// Full: unchanged for a second, as since the first two-player builds.
// Quick, at a level change by image: 500 ms and 30 frames. Measured in play (TECH_COMMS, mission 7): the
// level's own creates came within 464 ms on the host and 232 ms on the client, in one burst while the level was still catching up;
// the frames keep the rule on a slow PC. An NPC a mission makes later still (MSSV04: 6.6 s) was never covered by the full second
// either: the admission waits for a still list once more (session.cpp, kWorldSettleMs), and that wait stays the full second.
// Passing: the friend's own load of a level the host's image replaces a moment later: its list decides nothing.
namespace aimp::roster_settle {
enum class Rule : uint8_t { Full, Quick, Passing };
constexpr uint32_t kFullMs = 1000, kQuickMs = 500, kPassingMs = 250;
constexpr uint64_t kQuickFrames = 30, kPassingFrames = 8;
struct Tracker {
    uint64_t signature = 0, sinceFrame = 0;
    uint32_t generation = 0, since = 0;
    bool seen = false;
    bool Settled(uint64_t sig, uint32_t gen, uint32_t now, uint64_t frame, Rule rule) {
        if (!seen || sig != signature || gen != generation) {
            seen = true; signature = sig; generation = gen; since = now; sinceFrame = frame;
            return false;
        }
        const uint32_t still = now - since;
        const uint64_t frames = frame - sinceFrame;
        if (still >= kFullMs) return true;
        return rule == Rule::Quick ? still >= kQuickMs && frames >= kQuickFrames
             : rule == Rule::Passing && still >= kPassingMs && frames >= kPassingFrames;
    }
};
}  // namespace aimp::roster_settle