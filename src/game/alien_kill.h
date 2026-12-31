#pragma once
#include <cstdint>

// The Alien's kill of a player that goes down in it instead of dying ([net] spectate), as its partner sees it. Pure (tools/test_alien_kill.cpp).
//
// Retail, the victim's action EAE690. Its animation sends two words (2658E0): Start_Death, and CHARACTER_KILLED at its last frame. The own player (the recognised
// one, body+31C -> +48) hears the first: the picture fades out, and it stays in the action until the game loads. Any other victim plays on, dies at the second
// and is finished with (+8 |= 6). The partner's copy is such a victim, but it does not die here: its action was over 3.0 to 3.4 s after the Alien had begun, and it
// stood up in the Alien's claws, idle, until its own game had shown its player the kill, 0.6 to 3.4 s later. The machine that
// looked on took the missing half for a grab that had never held anybody and cut it off ("down_victim_never_attached").
// Here the copy of a player that is down keeps the last frame. Its action ends with the Alien's: 255D24 finishes a victim whose pair is no longer registered.
namespace aimp::alien_kill {
constexpr uint8_t kOver = 6;
struct Victim { bool copy = false, down = false, alive = false; };
// CHARACTER_KILLED has come for this victim: is it kept from it? flags: the action's +8.
// attacker: the +8 of the Alien's action. Told to leave (16E0) it can still wait for its victim, which must not wait for it in turn
// (both stood there for good).
inline bool Keeps(bool on, const Victim& v, uint8_t flags, uint8_t attacker) { return on && v.copy && v.down && v.alive && !(flags & kOver) && !(attacker & kOver); }
// What a running encounter is on the machine that only shows it, when its victim's half does not answer (npc_paired_native.cpp).
enum class Half : uint8_t { Waits, KillOver, NeverHeld };
// attached: both halves held each other once. down: the victim is down. The kill is over then, its attacker plays on until the host ends the grab: no fault.
// Not attached: nothing has been shown, and after `neverMs` nothing will be.
inline Half Judge(bool attached, bool down, uint32_t sinceBegin, uint32_t neverMs) {
    if (attached) return down ? Half::KillOver : Half::Waits;
    return down && sinceBegin > neverMs ? Half::NeverHeld : Half::Waits;
}
}