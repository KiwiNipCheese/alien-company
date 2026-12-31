#pragma once

namespace aimp {

// ---------------------------------------------------------------------------
// Runtime debug levers.
//
// Render layering is trial and error from outside an engine: we cannot know
// whether the game uses a reversed depth range, or whether its depth buffer is
// even still bound by the time Present runs, without looking. Rebuilding and
// relaunching for each guess is far too slow, so the relevant switches are
// toggleable live from the keyboard and reported in the status console.
//
//   F7   reload aimp.ini from disk
//   F8   cycle depth compare: less -> greater -> always (draw over everything)
//   F9   occlusion on / off
//   F10 debug dummy and tracked NPC markers on / off (not engine NPCs)
//   F11 orbiting ghost on / off
//
// Polled once per presented frame from the render thread.
// ---------------------------------------------------------------------------
void PollDebugHotkeys();

// Short description of the current render-debug state, for the console.
const char* DepthModeName();

} // namespace aimp
