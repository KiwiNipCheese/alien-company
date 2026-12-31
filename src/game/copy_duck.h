#pragma once
#include "game/full_player_input.h"
#include <cmath>
#include <cstdint>
#include <string>

// Under a low table. A crouched player who walks onto navigation polygons of the kind "deep crouch" (dtPoly +20, bits 20..21 = 2:
// the space under desks and tables) is ducked lower by its own game: 27A920 pulls hips and head down by up to 0.8 m, the camera goes
// from 0.84 m to 0.29 m above the floor and body+2B0 is set. That update runs from CAMERA_PRE_UPDATE (390580 -> 27BD50) for
// players[0] alone, so the partner's copy crouched on with its head through the table top, and the NPCs saw it, reached for it and
// bumped into it as into a crouched player beside the table. The copy ducks as far as its owner's eye is below a crouched one's
// (nothing new on the wire): its body+2B0 as its owner's (no grapple, ConditionIsInCrawlSpace, the reach 2E3DB0), +2B1, the same for
// a body of another machine (3ECA30: the collision shape 0.41 m high instead of 0.75 m), and its drawn body goes down (copy_pose.h
// Duck). The game has no such pose for a full body: 27A920 on the copy moves two bones of a first-person rig, on a full skeleton
// they take the feet through the floor and pull the neck half a metre long (twin partner_low).
namespace aimp {
namespace copy_duck {
constexpr float kCrouchEyeM=0.84f,kDeepEyeM=0.29f;   // the owner's camera above its feet: crouched, ducked all the way
constexpr float kOnM=0.08f,kOffM=0.04f;              // this much below a crouched eye: ducked (a crouched one that looks up or down is 0.03 m lower)
constexpr uint32_t kFreshMs=1000;
struct Duck {
    bool on=false;float drop=0;                      // drop: metres its owner's eye is below a crouched one's
    // copyLow: the copy itself crouches. Without a fresh sample (a hitch) it stays as it is: getting up for that second put its head
    // through the table again (twin partner_low, frames of up to 3 s).
    bool Step(const full_player_input::Frame& f,bool fresh,bool held,bool copyLow){
        using full_player_input::Frame;using full_player_input::TraversalCue;
        if(!fresh&&!held&&copyLow)return on;
        if(held||!copyLow||!f.aim.valid||!(f.peek&Frame::kCrouched)||f.peek&Frame::kInVent||f.traversal.kind==TraversalCue::World){on=false;drop=0;return false;}
        if(f.peek&Frame::kLeans)return on;           // the camera is out over the edge: as low as before
        const float d=kCrouchEyeM-f.aim.cameraOffset[1];if(!std::isfinite(d)){on=false;drop=0;return false;}
        on=d>(on?kOffM:kOnM);const float most=kCrouchEyeM-kDeepEyeM;drop=on?(d<most?d:most):0;
        return on;
    }
};
}
// Game thread, before every update of the copy's action service. held: something else has the copy (a grab, a script).
void CopyDuckStep(uintptr_t body,const full_player_input::Frame& owner,bool fresh,bool held);
float CopyDuckDrop(uintptr_t body);                   // game thread: metres below a crouched head, 0 when up
std::string CopyDuckJson();
}
