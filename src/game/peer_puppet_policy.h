#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace aimp {
inline bool ValidNetworkPose(float x,float y,float z,float yaw,float pitch) {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
        std::isfinite(yaw) && std::isfinite(pitch) &&
        std::fabs(x)<=100000 && std::fabs(y)<=100000 && std::fabs(z)<=100000 &&
        std::fabs(yaw)<=3.142f && std::fabs(pitch)<=1.571f;
}
inline bool NewerPoseTick(uint32_t next,uint32_t previous) {
    const uint32_t distance=next-previous;
    return distance && distance<0x80000000u;
}
struct PeerPuppetPolicy {
    bool active=false;
    float sourceX=0,sourceZ=0,anchorX=0,anchorZ=0;
    double lastStep=0;
    // Anchor-relative X/Z keeps the first packet from teleporting the clone.
    // This is a horizontal root prototype, NOT authoritative world placement.
    bool Arm(float sx,float sz,float x,float z,double now) {
        active=false;
        if(!ValidNetworkPose(sx,0,sz,0,0) || !ValidNetworkPose(x,0,z,0,0) || !std::isfinite(now))return false;
        sourceX=sx;sourceZ=sz;anchorX=x;anchorZ=z;lastStep=now;active=true;return true;
    }
    bool Step(float sx,float sz,double received,double now,float x,float z,float& outX,float& outZ) {
        if(!active || !ValidNetworkPose(sx,0,sz,0,0) || !ValidNetworkPose(x,0,z,0,0) ||
           !std::isfinite(now) || !std::isfinite(received) || received>now || now-received>0.75 || now<lastStep) {
            active=false;return false;
        }
        const float tx=anchorX+sx-sourceX,tz=anchorZ+sz-sourceZ;
        const float ax=tx-anchorX,az=tz-anchorZ,dx=tx-x,dz=tz-z;
        const float distance=std::sqrt(dx*dx+dz*dz);
        // Out-of-range source or native displacement ends ownership, never snap.
        if(ax*ax+az*az>64 || distance>3) {active=false;return false;}
        const float maxStep=4.0f*static_cast<float>(std::min(now-lastStep,0.05));
        lastStep=now;
        const float scale=distance>maxStep && distance>0 ? maxStep/distance : 1.0f;
        outX=x+dx*scale;outZ=z+dz*scale;return true;
    }
};
}
