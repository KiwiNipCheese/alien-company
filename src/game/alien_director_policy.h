#pragma once
#include <cmath>
#include <cstdint>

// The remote player's exposure to a local Alien's menace manager
// (alien_perception.cpp MenaceUpdate). Retail fills
// the RETREAT gauge only while the Alien is within 8 m of its selected target
// and seen from the LOCAL camera (2CEC70 frustum, 2CEFA0 rays): dt*(1-k)/fill
// through 2F4720, k = d^2/64. A copy that faces the Alien and that the Alien
// sees (its record of the copy is visible) counts the same way, at most once
// per frame together with the local camera (the larger of the two).
namespace aimp::alien_director {
// Half-angle of the copy's view cone around its replicated camera direction.
constexpr float kViewCos=0.70710678f;  // 45 degrees
// The copy's eye above its root, and the Alien's chest above its root (the
// native rays test 0.1 / 0.75 / 1.5 m above the Alien's root).
constexpr float kEyeHeight=1.6f,kAlienHeight=0.75f;
inline bool Faces(const float direction[3],const float eye[3],const float point[3],float cosHalf=kViewCos){
    const float v[3]={point[0]-eye[0],point[1]-eye[1],point[2]-eye[2]};
    const float n=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]),d=std::sqrt(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);
    if(!(n>1e-3f)||!(d>0.5f)||!std::isfinite(n)||!std::isfinite(d))return false;
    return (v[0]*direction[0]+v[1]*direction[1]+v[2]*direction[2])/(n*d)>=cosHalf;
}
// What 2F4720 should add for the copy this frame, after the native update added
// `nativeAdded` for the local camera (NativeAdded below).
inline float TopUp(float dt,float k,float secondsToFill,float nativeAdded){
    if(!(dt>0)||dt>1.f||!(k>=0)||k>1.f||!(secondsToFill>0)||!std::isfinite(nativeAdded))return 0;
    const float add=dt*(1.f-k)/secondsToFill,own=nativeAdded>0?nativeAdded:0;
    return add>own?add-own:0;
}
// What the native update added this frame for the local camera. The gauge
// object (vtable EB4DE4, update vt+8 = 2D98E0) keeps the value at +68 and the
// adds of this frame at +6C, which its own update at the end of 2FBEB0 folds into
// +68 and clears, so neither shows the native add afterwards. 2FBEB0 stamps
// +1EC = now exactly when it calls 2F4720 (its "seen" branch, 2FBFD4), with
// dt*(1-k)/fill for k = d^2/64 to its selected target (kTarget).
inline float NativeAdded(float seenStamp,float now,bool targetInRange,float kTarget,float dt,float secondsToFill){
    if(seenStamp!=now||!targetInRange||!(dt>0)||dt>1.f||!(kTarget>=0)||kTarget>1.f||!(secondsToFill>0))return 0;
    return dt*(1.f-kTarget)/secondsToFill;
}
// Which view tops the gauge up for the copy. With the client's probe on and its
// DXP1 stream live, only its report counts (a live report that is stale or not
// "seen" adds nothing); without a live stream (an older client, probe off) the
// host's own approximation (the copy's aim cone and the Alien's sight of it).
enum class Source {Reported,Approx};
inline Source ExposureSource(bool probeEnabled,bool reportLive){return probeEnabled&&reportLive?Source::Reported:Source::Approx;}
// A gauge activation made by an add: 2F4720 counts a menace and switches the
// approach phase (+1E4 = 1) to back-off (0) when the gauge level is ACTIVATED.
inline bool Activated(uint32_t phaseBefore,uint32_t phaseAfter,uint8_t menacesBefore,uint8_t menacesAfter){
    return phaseBefore==1&&phaseAfter==0&&uint8_t(menacesAfter-menacesBefore)==1;
}
}
