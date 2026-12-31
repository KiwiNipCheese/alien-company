#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// "First Joe to notice the player" for the friend ([ownership] npc_notice_copy).
//
// Retail 30E700 (thiscall(director = [world+5C]), only caller 335E50, the
// director update) keeps one notice at a time in director +100 (the Joe),
// +104 (the previous one) and +108 (the time it began or ended):
// - none active: the first Android (kind 2/7) alive, not aggressive
//   ([+34CC]+8 != 2), whose director entry is within 5 m of its target
//   (+50 < 5.0), whose record of the player (2D57F0 on +34D4) passed its
//   attribute threshold (+74), the player facing it (2CADC0) and it facing the
//   player, unless it is the previous one within 8 s, becomes +100. It then
//   looks at the player's camera: 374220(body+1358, 4, 0) and 3B9870(body+1358,
//   kind 0, its own pair, camera position, 4, 0, 0, 0), the Joe's look IK; and,
//   8 s after the previous notice, says bark 0x1C (30D2A0 -> 2DF220).
// - active: while its target is the player, within 5.5 m, both still facing
//   (90 / 120 degrees) and its record above the threshold, for at most 5 s, the
//   look follows the camera (3741B0); else it ends (380A90, 374220(4, 1)).
// "The player" is 38BAF0 at 30E7E3, 30EA88, 30EADF, 30EB3E, 30ECFA, 30ED4B,
// 30ED73, 30ED9E and 30F0CD (return sites +5), and the camera is the local one.
//
// Host: after the retail pass, the pass runs once more for the client's copy
// with the copy's own +100/+104/+108 swapped in, those 38BAF0 sites answering
// the copy (alien_perception.cpp SelectedPlayer). The look calls of that pass
// (374220, 3B9870, 3741B0, 380A90 from 30E700) are dropped on the host: they
// would aim the Joe at the host's camera. Its begin and end travel on NVC1
// (npc_voice.cpp, wire version 2); its bark 0x1C goes through 2DF220 like any
// other host bark. Client: its own pass starts no notice while the relay is
// armed (the host decides); the host's begin starts the same look on the
// replica of that Joe (by script pair) at the client's own camera, the frame
// pass follows the camera, the host's end (or 6 s) ends it.
void NpcNoticeInstall();
// alien_perception.cpp's 38BAF0 detour: true with the copy's body at a notice
// site of the copy pass. Counts every notice site (both passes).
bool NpcNoticePlayerForCaller(uintptr_t callerRva,uintptr_t& body);
// Client, from the NVC1 frame pass: begin (true) or end the look of `body`
// (a held replica of the host's Joe) at the local camera. nullptr or a refusal.
const char* NpcNoticeApply(uintptr_t body,bool begin);
// Client frame pass (npc_voice.cpp): follow the local camera, end stale looks;
// armed=false ends every look.
void NpcNoticeClientFrame(bool armed);
std::string NpcNoticeJson();
}
