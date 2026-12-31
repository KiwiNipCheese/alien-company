#pragma once
// [render] partner_marker: a small, see-through locator above the bound
// partner's eye position. The partner itself is the native copy (the overlay
// skips the bound peer's figure); this only helps find a friend who is far away
// or behind walls. The overlay ignores depth, so it shows through geometry.
//
// Kept minimal on purpose (Alien: Isolation is a horror game): nothing within
// partner_marker_min_m (default 8 m), a fade-in over the next 3 m, then dimming
// to half its opacity by 40 m; a small diamond whose size grows with distance so
// it stays a few pixels tall on screen. Pure decision, no D3D (offline tests).
#include <cmath>
#include <cstdint>
namespace aimp::partner_marker {
constexpr float FadeInM=3.0f,FarM=40.0f,FarAlphaShare=0.5f;
constexpr float LiftM=0.45f;                       // above the replicated eye position
constexpr float HalfPerM=0.012f,MinHalfM=0.05f,MaxHalfM=0.40f;

struct Settings {bool enabled=false;float minM=8.0f,alpha=0.35f;};
enum class Skip:uint8_t {None=0,Disabled,NoPartner,NoCamera,Near,Invalid,Unavailable};
inline const char* SkipName(Skip s){
    switch(s){case Skip::None:return "drawn";case Skip::Disabled:return "disabled";case Skip::NoPartner:return "no_bound_partner";
        case Skip::NoCamera:return "no_camera";case Skip::Near:return "within_min_distance";case Skip::Invalid:return "invalid_distance";
        case Skip::Unavailable:return "renderer_unavailable";}
    return "unknown";
}
struct Decision {bool draw=false;Skip skip=Skip::Disabled;float alpha=0,halfM=0;};

inline float Smooth(float x){x=x<0?0:x>1?1:x;return x*x*(3.0f-2.0f*x);}
// `distance`: local camera to the partner's replicated eye position, metres.
inline Decision Decide(const Settings& s,bool partner,bool camera,float distance){
    Decision d;
    if(!s.enabled){d.skip=Skip::Disabled;return d;}
    if(!partner){d.skip=Skip::NoPartner;return d;}
    if(!camera){d.skip=Skip::NoCamera;return d;}
    if(!std::isfinite(distance)||distance<0){d.skip=Skip::Invalid;return d;}
    const float minM=s.minM>0?s.minM:0.0f;
    if(distance<minM){d.skip=Skip::Near;return d;}
    // With no minimum there is nothing to fade in from.
    const float in=minM>0?Smooth((distance-minM)/FadeInM):1.0f;
    const float far=FarM>minM?Smooth((distance-minM)/(FarM-minM)):1.0f;
    const float share=1.0f-(1.0f-FarAlphaShare)*far;
    const float alpha=s.alpha*in*share;
    if(!(alpha>0.004f)){d.skip=Skip::Near;return d;}  // exactly at the threshold: invisible
    float half=distance*HalfPerM;half=half<MinHalfM?MinHalfM:half>MaxHalfM?MaxHalfM:half;
    d.draw=true;d.skip=Skip::None;d.alpha=alpha;d.halfM=half;return d;
}
}
