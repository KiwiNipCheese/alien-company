#pragma once
#include "net/arrival_cover_policy.h"
#include <string>

// The friend's screen while its game joins the host's world ([net] arrival_cover; policy net/arrival_cover_policy.h). The picture is
// covered by the mod (render/hud_notice.h HudCoverRender: the finished frame made black, the notice on it), the world nobody is in
// stands still through the game's own halt (PauseNativeHalt, as the host's wait for its friend). Session thread (Present).
namespace aimp {
// Session::Tick, every Present, before any early return.
void ArrivalCoverTick(const arrival_cover::Want& want);
// The load channel, right before it asks the game for the image's load: that load runs in a world that is not halted, as always.
void ArrivalCoverLoadStarts();
// Present: whether this frame is covered. False while the pause menu is open, so that it can always be reached.
bool ArrivalCoverShown();
uint32_t ArrivalCoverMs();      // how long this cover has been up (0: not up)
std::string ArrivalCoverJson();
}