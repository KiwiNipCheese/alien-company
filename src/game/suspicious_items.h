#pragma once
#include <string>

namespace aimp {
// Which NPCs a suspicious item reaches, and from where: the partner's item draws them to the place where its owner's game
// has it (own_acts.h Rest, [net] friend_throws). A thrown noisemaker or flare does not
// use the hearing queue (npc_hearing.cpp): its graph starts an NPC_SuspiciousItem (entity vtable DE78D0) whose
// Sphere (noisemaker 25/30 m by tier, flare 20 m) lists the characters inside, and 31B770 sends each of them the
// suspicious-item message (2DB700 into body+3BA8) while the item is active. The hook changes at most that position.
//   31B770  thiscall(item object): +8/+C the listed characters' pairs, +14 the record (position +8, the starting
//           entity's pair +14, item enum +1C, backstage detectable +55)
// Status block "suspiciousItems": one row per notifying item with its position, role (who threw it on this process:
// local, copy; other = authored) and the characters told (an Alien in a vent is skipped unless the item is
// backstage detectable).
void SuspiciousItemsInstall();
std::string SuspiciousItemsJson();
}
