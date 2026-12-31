#pragma once
#include <cstdint>

// A player whom its level holds still in the middle of a session (full_player_copy.cpp FullPlayerSourceHiddenRefresh).
//
// While a level holds its player (the opening of a mission, a scene, a lock nobody opens) the engine does not run that player's input phase (282830), and our
// capture hangs on it: nothing is refused, nothing is asked. Until 0.10.38 only a friend that was just coming in got such a player's place from its body. From
// the admission on both games fell silent until the level let go: 6 s live (HAB_SHOPPINGCENTRE), for good in a test game whose
// level never let go (236 s on both sides at once, each held by its own game). Now its place goes out of the body then too:
// neutral, where it stands. It is its own player that is held, so nothing here lets go of it; only the partner keeps it.
namespace aimp::held_source {
constexpr uint32_t kSilentMs = 700;            // longer than any frame of a game that plays; a hitch does not run the phase that asks here either
constexpr uint32_t kWalks = 0xEADC18, kAuthored = 0xEADB58;      // body+36C: on its feet, in an animation of the level. A grab, a fall, a death have senders of their own
struct Look {
    bool playing = false;                      // the friend is in and has a body here
    bool hiding = false;                       // in a cupboard or on the way: the hiding channel's
    uint32_t action = 0, native = 0, since = 0;       // since: gameplay opened; native: the last sample the input phase gave (0: none)
};
inline bool Sends(const Look& l, uint32_t now) {
    if (!l.playing || l.hiding || (l.action != kWalks && l.action != kAuthored) || !l.since) return false;
    const uint32_t open = now - l.since, native = now - l.native;
    return open >= kSilentMs && (!l.native || native >= kSilentMs);
}
}  // namespace aimp::held_source
