#pragma once
#include "game/full_player_remote_policy.h"
#include <cstdint>
#include <string>

// Eases what is drawn of the partner's body over a correction ([spawn] remote_smooth, default 1); the body itself is where the
// native reset put it. copy_smooth_policy.h has the rules.
//
// Where it is applied: 2A5040 (one character's render pose, once per frame on a worker of 2A55F0) gives the drawn object the
// animator's world matrix (body+400, 5CC880) and then the bones in model space (7BA260 -> 28E9A0). 28E9A0 makes the skinning
// matrices and the bounds for culling and shadows out of those bones, so a shift of every bone is a shift of the whole drawn body.
// Bones for hits, sight and items are other queries (2A2FB0) and stay; the held item follows the drawn weapon bone (CopyPoseItem).
namespace aimp {
// Physics phase, right before the native reset of the copy from `from` to `to`. way: its owner's walk, may be empty. first: its first
// place in this world, or any other that is no correction (an arrival, a revive, a lift ride): drawn at once. relocated: after a ladder, a
// vent or a teleport of its owner: only a last step on the level glides. actions: its owner's input slots (it aims or fires: drawn at once).
void CopySmoothPlaced(uintptr_t body,const float from[3],const float to[3],const full_player_remote::Trail& way,bool first,bool relocated,const uint8_t* actions);
// Every physics tick of a walking copy: a glide ends when its owner starts to aim or fire.
void CopySmoothInput(const uint8_t* actions);
// The body is no longer walking by itself (an authored animation, a grab, death) or gone: drawn where it is from now on.
void CopySmoothStop();
// Render pose of `body`, once per frame: the offset in its model space. False: none. held: where the bone its item hangs on is, bone: which,
// hand: the weapon bone of the hand that holds now (all three measured only).
bool CopySmoothDraw(uintptr_t body,float model[3],const float* held=nullptr,int bone=-1,int hand=-1);
// The offset the body has now that it is at `root`, in the world: for what goes with it but is placed by itself (its light, its item,
// both asked for before the frame's pose is made). False: none.
bool CopySmoothOffset(uintptr_t body,const float root[3],float world[3]);
void CopySmoothItem(uintptr_t body,const float world[3],bool shaped);         // where its item was put (measured only)
std::string CopySmoothJson();
const char* CopySmoothTwinCommand(const std::string& command);     // twin-smooth:reset | :dump (the frames to the log) | :on | :off | :aim (a glide with the gun up too, to measure) | :noaim
}
