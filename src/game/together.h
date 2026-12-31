#pragma once
#include <cstdint>
#include <string>
#include "game/beat_catalog.h"

// Scenes that go one way only (tools/trigger-manifest/together.py; [net] scene_together): the falling lift and the airlock of the last mission, the
// lift shaft of the android lab, the hospital's reception, the film with Axel. Either player may set one off. Its output is a beat of class Shared
// (beat_relay.h); on the machine of the player who did nothing it waits here until that player stands at the scene, so that nobody is
// left behind a door that never opens again. Who cannot come (dead, down, hiding, grabbed) is left out of the scene and set down behind it as
// soon as it is free, whether the partner is still there or not. Policy: together_policy.h. Frame pass, but for TogetherCoverShown and the status.
namespace aimp {
enum class TogetherSay : uint8_t { Nothing, Run, RunWithout };
void TogetherNewLoad();
// The partner set off `row`: this machine's player is to come. A scene begun earlier that still waits is given up (its caller runs it).
void TogetherBegin(const beat_catalog::Together& row);
// `row` was set off before this player came (bw::CatchUp): it is never played for it again. It is set down behind it, unless it is with its partner.
// True: its script may run at once. False: this player stands in the middle of it and is set down first, TogetherStep says when (RunWithout).
bool TogetherMissed(const beat_catalog::Together& row);
// This machine's player did it itself: it is there.
void TogetherOwn();
TogetherSay TogetherStep();
// Which scenes have been in this world, in the order of the story: a player who stands before what they shut is set down behind the last one.
// Asked for every frame; it looks twice a second.
void TogetherShutOut(const beat_catalog::Together* const* been,unsigned count);
// `row` runs here now, whoever set it off: a platform of it begins to move (together_policy.h Ride).
void TogetherRideBegins(const beat_catalog::Together& row);
// The physics step of the partner's body: it is on that platform and is left to it. along: the platform goes sideways too.
bool TogetherRides(const float (&copy)[3],const float (&owner)[3],bool& along);
bool TogetherPlatformMoves();    // one of them is on its way here
bool TogetherRidesAlong();       // the same a moment ago, for its stick
// Present: the picture is dark while this player is carried there (render/hud_notice.h HudCoverRender).
bool TogetherCoverShown();
// One of these scenes was set off, or a player set down for one, in the last `ms` (the second Alien keeps out of it).
bool TogetherLately(uint32_t ms);
std::string TogetherJson();
}
