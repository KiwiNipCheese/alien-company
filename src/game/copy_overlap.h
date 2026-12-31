#pragma once
#include <cmath>
// Whether the partner's body is drawn while it stands inside this player's own (copy_pose.cpp). LV-426's winch lets both players down on
// one cable: the camera would look out from inside the partner's suit. Only in the flashback levels so far (Level): nowhere else tried.
// Only the picture: place, collision, hits and what NPCs see stay. Pure; tools/test_copy_overlap.cpp.
namespace aimp::copy_overlap {
constexpr float kIn=0.30f,kOut=0.45f;      // two walking bodies keep about 0.6 m apart by their own collision
constexpr float kHeight=1.0f;              // on another floor, a ladder: not inside
constexpr float kDrop=-40.f;               // where the drawn body goes: under the floor
// `was`: the last answer. ownHidden: this player's own body is out of the picture (spectating): then the partner is what it looks at.
inline bool Level(const char* level){static constexpr char kFlashback[]="BSP_LV426_PT0";if(!level)return false;for(unsigned i=0;kFlashback[i];++i)if(level[i]!=kFlashback[i])return false;return true;}
inline bool Inside(bool was,const float own[3],const float copy[3],bool ownHidden){
    const float x=own[0]-copy[0],y=own[1]-copy[1],z=own[2]-copy[2],apart=std::sqrt(x*x+z*z);
    if(ownHidden||!(std::fabs(y)<kHeight)||!(apart<kOut))return false;
    return was||apart<kIn;
}
}