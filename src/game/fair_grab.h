#pragma once
#include <atomic>
#include <cstdint>
#include <string>

// [net] fair_grab (host, default 0): net/fair_grab.h has the rule. Where it is applied: 2D5C60 (thiscall attack selector) writes, out of the selector's
// entries, which kinds of attack are within reach now (+8..+0C by kind, +0D any). The behaviour tree's condition (2EFB20) and the attack node (317D90)
// both ask those bytes and nothing else (virtual +1C, 2D5BC0). Cleared, the Alien (selector ECC330) is where it was the frame before: on its way to its
// victim. No action has begun, so none is broken off. An attack that goes on does not ask them (2EFB20: action+30 bit 4).
namespace aimp {
void FairGrabInstall();
void FairGrabReset();
std::string FairGrabJson();
// Host: the friend sits in a vent and this Alien stands outside: retail has nobody there within reach ([net] friend_in_vent, net/grab_shown.h). The friend's
// copy does not carry that mark (body+2B4) itself: it would give it a wider shape and jam it.
bool FriendOutOfReachInVent(uintptr_t alien,uintptr_t copy);
inline std::atomic<bool> twinFriendInVent{false};   // twin-paired-forget:12 (host): the friend counts as one in a vent wherever it stands
}
