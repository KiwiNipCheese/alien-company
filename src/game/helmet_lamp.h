#pragma once
#include <cmath>
// The lamp on the helmet of LV-426's space suits (copy_overlap.h Level). Each of Marlow's crew has one hung on by the script, a copy has
// none: in the derelict the partner was a black shape four metres away (film). The partner's torch spot
// (full_player_torch.cpp) does it: always on there, on top of the helmet, a little down from where its owner looks, as the crew's.
// Pure; tools/test_helmet_lamp.cpp.
namespace aimp::helmet_lamp {
constexpr float kForward=0.34f,kUp=0.24f;      // from the eyes: outside the helmet, whose rim would shadow it
constexpr float kTilt=0.26f,kLowest=-1.2f;     // radians
inline bool Place(const float eye[3],const float look[3],float at[3],float dir[3]){
    const float flat=std::sqrt(look[0]*look[0]+look[2]*look[2]),size=std::sqrt(flat*flat+look[1]*look[1]);
    if(!(size>0.5f)||!std::isfinite(size))return false;
    if(flat<1e-3f*size){at[0]=eye[0];at[1]=eye[1]+kUp;at[2]=eye[2];for(unsigned i=0;i<3;++i)dir[i]=look[i]/size;return true;}
    const float x=look[0]/flat,z=look[2]/flat;float pitch=std::atan2(look[1],flat)-kTilt;if(pitch<kLowest)pitch=kLowest;
    dir[0]=x*std::cos(pitch);dir[1]=std::sin(pitch);dir[2]=z*std::cos(pitch);
    at[0]=eye[0]+x*kForward;at[1]=eye[1]+kUp;at[2]=eye[2]+z*kForward;return true;
}
}
