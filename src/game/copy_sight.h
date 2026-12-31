#pragma once
#include "game/full_player_aim.h"
#include <cmath>
#include <cstdint>
#include <string>

// Where an NPC of the host looks for the friend. The visibility manager (325330) asks 3CAEF0 for the target's sight points and
// casts its rays at them. For a player they are made from the anchor 3B8590, the root, the yaw (+174), the crouch (+2AF, or the
// deep crouch +2B0 under a low table) and the lean (+293). The anchor is the player's own head bone, and the camera while it
// leans (CameraPeek: view source +157). For the partner's copy that bone belongs to a full body playing the first-person clips:
// it ducks under no table (27A920, the deep crouch, runs for players[0] alone: 3905D9) and leans nowhere. So the anchor of the
// copy is its owner's own eye, which travels with every sample ([ownership] npc_sight_owner, default 1): same formula, same rays.
namespace aimp {
namespace copy_sight {
constexpr uint32_t kFreshMs=1000;        // a posture older than this is not used (a hitch: the copy stands still that long too)
constexpr float kApartM=1.5f;            // the copy this far from its owner stands somewhere else: its own body then
constexpr float kReachM=1.3f;            // an eye farther than this from its feet, level, is no eye of a body standing there
// The head bone 3B8590 reads off a player's own body, from its camera, in the frame of its look: above it and ahead (measured
// standing, crouched, ducked, in a vent, looking level and 76 degrees up; the head nods with the look).
constexpr float kBoneUpM=0.0435f,kBoneAheadM=0.175f;
struct Owner {bool valid=false;uint32_t ageMs=0;float root[3]{},eye[3]{},look[3]{};bool leans=false,held=false;};   // eye: from the root, world axes; held: grabbed, scripted
inline bool Anchor(const Owner& o,const float copyRoot[3],float out[3]){
    if(!o.valid||o.held||o.ageMs>kFreshMs)return false;
    float apart=0;for(unsigned i=0;i<3;++i){if(!std::isfinite(o.eye[i])||!std::isfinite(o.root[i])||!std::isfinite(copyRoot[i]))return false;
        const float d=o.root[i]-copyRoot[i];apart+=d*d;}
    if(apart>kApartM*kApartM||o.eye[0]*o.eye[0]+o.eye[2]*o.eye[2]>kReachM*kReachM||o.eye[1]<0.05f||o.eye[1]>2.3f)return false;
    for(unsigned i=0;i<3;++i)out[i]=copyRoot[i]+o.eye[i];
    if(!o.leans){
        const float* d=o.look;const float level=std::sqrt(d[0]*d[0]+d[2]*d[2]);if(!(level>0.01f)||!std::isfinite(d[1])||level>1.01f||std::fabs(d[1])>1.01f)return false;
        const float up[3]={-d[1]*d[0]/level,level,-d[1]*d[2]/level};for(unsigned i=0;i<3;++i)out[i]+=kBoneUpM*up[i]+kBoneAheadM*d[i];}
    return true;
}
}
// 3B8590 for the exact copy without its "native only" argument: the owner's eye. False: the native anchor of the copy's own body.
bool CopySightAnchor(uintptr_t body,float out[3]);
// Game thread, after a player's own update (twin only): the points its own game makes for it now.
void CopySightMeasure(uintptr_t base,uintptr_t body,bool copy,const float* ownEye=nullptr);   // ownEye: from the root, world axes
std::string CopySightJson();
// Twin only: twin-sight-rays:<own|copy|body>:<x0>,<x1>,<z0>,<z1>,<y> casts the rays an NPC would cast now at this machine's own player, at
// the copy, or at the copy by its own body's points, from 3 x 6 eyes between those corners: "sight_rays:" and how many of four get through, per eye.
const char* CopySightRays(const std::string& command);
}
