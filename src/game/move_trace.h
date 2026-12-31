#pragma once
#include <string>

// Twin testbed only: what a person sees of both players, one row per rendered frame, on the PC's own performance counter, so the
// rows of both games lie on one clock (scenario move_seen; tools/move_seen.py judges them).
//   twin-move-trace:start            clears and records (kMoveTraceRows rows: about four minutes at 60 fps, then it stops by itself)
//   twin-move-trace:stop:<label>     writes aimp-agent\move-trace-<label>.csv, and npc-trace-<label>.csv: where every NPC stands in every frame
namespace aimp {
void MoveTraceFrame();                                       // Present thread, once per frame; nothing unless started
const char* MoveTraceCommand(const std::string& command);    // the mailbox, Present thread as well
}
