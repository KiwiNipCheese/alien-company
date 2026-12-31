#pragma once
#include "net/own_acts_policy.h"
#include <cstdint>
#include <string>

// The partner's copy is hidden because its owner's own screen says so ([net] friend_hidden_bit): one byte and the place's number in every movement
// sample (full_player_input.h Frame::hidden), used only while the hiding channel is down or has not said it (net/own_acts_policy.h Hidden). It has been seen
// that this channel was gone for 70 s, and the host's NPCs saw a friend who sat in a cupboard on its own screen.
// The game's own four flags and the invisibility, by the game's own setters (385B10, 38B100), exactly as they stand on the owner. No door, no animation.
namespace aimp {
// 52CE20 (door_trace.cpp), right behind PlayerHidingNativePhase.
void CopyHiddenPhase(uintptr_t base, void* manager, unsigned mode);
// The hiding search point of a copy hidden this way: where it stood when it was hidden, on its owner's way in. False: it is not.
bool CopyHiddenNearest(uintptr_t body, float out[3]);
// The own player's bits for its sample.
uint8_t CopyHiddenCapture(uintptr_t body);
std::string CopyHiddenJson();
}
