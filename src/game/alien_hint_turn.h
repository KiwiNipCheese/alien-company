#pragma once
#include <cstdint>
// Which player the Alien's own hints point at while it hunts nobody ([alien] director_turns, host only).
// Retail's search box, search objective and end-of-search hint ask for "the player"; with two of them the answer was the hunted one, and
// with no hunted one always the host. Now: the one it hunted last for kHoldMs, then each in turn for kTurnMs, the other one first.
// Before it has hunted anybody the host comes first, as in retail. The Alien's senses and its choice of a target are not touched.
namespace aimp::alien_hint {
enum class Who : uint8_t { None, Host, Copy };
constexpr uint32_t kHoldMs = 60000, kTurnMs = 90000;
inline Who Other(Who w) { return w == Who::Host ? Who::Copy : Who::Host; }
struct State { Who last = Who::None, turn = Who::None; uint32_t lastAt = 0, turnAt = 0; };
inline Who Subject(State& s, Who hunts, uint32_t now, uint32_t hold = kHoldMs, uint32_t turn = kTurnMs) {
    if (hunts != Who::None) { s.last = hunts; s.lastAt = now; s.turn = Who::None; return hunts; }
    if (s.turn == Who::None) {
        if (s.last != Who::None && now - s.lastAt < hold) return s.last;
        s.turn = s.last == Who::None ? Who::Host : Other(s.last); s.turnAt = now;
    } else if (now - s.turnAt >= turn) { s.turn = Other(s.turn); s.turnAt = now; }
    return s.turn;
}
}  // namespace aimp::alien_hint
