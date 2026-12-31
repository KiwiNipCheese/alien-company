#pragma once
#include <cmath>
#include <cstdint>
#include <limits>
#include <initializer_list>
namespace aimp::sight {
struct Vec {float x=0,y=0,z=0;};
struct Root {Vec position;float yaw=0;};
struct Points {Vec point[4];};
// First two native type-0 endpoints, expressed in the actor's root frame.
// No controller pointers, posture guesses or client visibility decisions.
struct Basis {uint32_t valid=0;Vec upper,lower;};
inline bool Valid(Vec v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z)&&
    std::fabs(v.x)<100000 && std::fabs(v.y)<100000 && std::fabs(v.z)<100000;}
inline bool Valid(Root r){return Valid(r.position)&&std::isfinite(r.yaw)&&std::fabs(r.yaw)<10000;}
// Same observer, expressed in the other actor's rigid root frame. Inverse by
// exchanging from/to. The native query remains observer-dependent.
inline Vec Map(Vec p,Root from,Root to){
    const float c=std::cos(to.yaw-from.yaw),s=std::sin(to.yaw-from.yaw);
    const float x=p.x-from.position.x,z=p.z-from.position.z;
    return {to.position.x+c*x+s*z,to.position.y+p.y-from.position.y,to.position.z-s*x+c*z};
}
inline bool Valid(Basis b){
    if(b.valid>1)return false;
    for(Vec p:{b.upper,b.lower}){
        if(!Valid(p)||std::fabs(p.x)>10||std::fabs(p.y)>10||std::fabs(p.z)>10)return false;
        if(!b.valid&&(p.x!=0||p.y!=0||p.z!=0))return false;
    }return true;
}
// Retail RVA 3CB1A1..3CB364: midpoint, exact XZ degeneracy, otherwise
// normalize the full 3D direction before crossing with world-up. Normalizing
// XZ alone incorrectly widens the points for observers above/below the target.
inline bool Complete(Vec upper,Vec lower,Vec observer,Points& out){
    if(!Valid(upper)||!Valid(lower)||!Valid(observer))return false;
    Vec middle{(upper.x-lower.x)*.5f+lower.x,(upper.y-lower.y)*.5f+lower.y,
               (upper.z-lower.z)*.5f+lower.z};
    Vec offset;
    if(observer.x==middle.x && observer.z==middle.z)offset.x=.25f;
    else {
        const float x=middle.x-observer.x,y=middle.y-observer.y,z=middle.z-observer.z;
        const float length=std::sqrt(x*x+y*y+z*z);
        const float inverse=length>std::numeric_limits<float>::min()?1.f/length:0.f;
        offset={-z*inverse*.2f,0,x*inverse*.2f};
    }
    Points staged{{upper,lower,{middle.x+offset.x,middle.y,middle.z+offset.z},
                              {middle.x-offset.x,middle.y,middle.z-offset.z}}};
    for(auto p:staged.point)if(!Valid(p))return false;
    out=staged;return true;
}
inline bool Generate(Basis basis,Root target,Vec observer,Points& out){
    return basis.valid && Valid(basis) && Valid(target) &&
        Complete(Map(basis.upper,{},target),Map(basis.lower,{},target),observer,out);
}
inline bool Capture(const Points& native,Root root,Vec observer,Basis& out){
    if(!Valid(root))return false;
    // Verify our reconstruction against every actual native query before
    // publishing it. A changed layout/formula yields unavailable sight data.
    Points expected;
    if(!Complete(native.point[0],native.point[1],observer,expected))return false;
    for(unsigned i=0;i<4;++i){const auto a=native.point[i],b=expected.point[i];
        if(!Valid(a)||std::fabs(a.x-b.x)>.001f||std::fabs(a.y-b.y)>.001f||std::fabs(a.z-b.z)>.001f)return false;
    }
    Basis staged{1,Map(native.point[0],root,{}),Map(native.point[1],root,{})};
    if(!Valid(staged))return false;out=staged;return true;
}
inline bool Remap(const Points& in,Root from,Root to,Points& out){
    if(!Valid(from)||!Valid(to))return false;
    Points staged;
    for(unsigned i=0;i<4;++i){
        if(!Valid(in.point[i]))return false;
        const Vec p=in.point[i];const Vec r=from.position;
        // Bound corrupt anchors without assuming standing/crouching height.
        if(std::fabs(p.x-r.x)>10||std::fabs(p.y-r.y)>10||std::fabs(p.z-r.z)>10)return false;
        staged.point[i]=Map(p,from,to);if(!Valid(staged.point[i]))return false;
    }out=staged;return true;
}
}
