#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Inline players[0] reads ([16F0C88]+8 -> +84 count -> +80[0]) that only consider
// the host's player, answered with the nearer of the host's player and the
// client's copy (host only, gameplay admitted
// items 6, 8, 12). Retail decides everything else; nothing is written but the one
// register the retail code reads the player from.
//
// - Sight-ray priority ([ownership] nearer_sight): 325330, the visibility manager's
//   request builder (from 32B1B0), loads players[0] into ecx at 325829..325865 and
//   gives each sight ray request byte +28 (Ghidra local_78) = 1 when observer or
//   target is within 20 m ([11EDCAC] = 400) of it, or they are within 20 m of each
//   other. That byte is the ray-pool PRIORITY: 3F98A0 files the request in pool
//   1708950 + byte*0xD010 (256 slots of 0xD0; write/read counters at +D000/+D004),
//   and the per-frame scheduler 3F3440 (from 3834F3) serves pools 3,2,1,0 in that
//   order with 25/20/15/10 rays (the unused budget carries down; pool 3 always
//   drains) before 3F2CB0 runs them. So rays near the friend alone queued behind
//   every host-near ray: latency under load, never a different answer. Gate at
//   325867 (mov edx,[esp+18]; mov eax,[ebp+8]): ecx becomes the copy when the copy
//   is nearer to the pair.
// - NPC prey relevance ([ownership] nearer_prey): 2D7040 (from 2EC3F0/3061B0, per
//   target record esi) measures the record's NPC target ([esi+42C]) to players[0]
//   (2D717B..2D7187) and keeps a non-player target with stale senses only within
//   10 m ([11C693C] = 100). Gate at 2D718C (push ecx; lea ecx,[ebp-50]; push ecx):
//   eax becomes the copy when it is nearer to that target.
// - Idle fallback ([ownership] nearer_idle): 00C1C0 (the body+34F0 state machine,
//   from 3216A0) asks 0A3D0 for the selected target, else 38BAF0 at 00C291 (return
//   00C296), then 00A980/00BBF0/00BF30 on that player. alien_perception.cpp's
//   38BAF0 detour asks NearerPlayerIdle at that return: the NPC (esi's +0) gets the
//   nearer player, with 2 m hysteresis.
void NearerPlayerInstall();
// alien_perception.cpp SelectedPlayer, caller 00C296: `machine` = esi (00C1C0's this).
uintptr_t NearerPlayerIdle(uintptr_t machine,uintptr_t player);
// gameplayAdmission.nearerPlayer
std::string NearerPlayerJson();
}
