#pragma once
#include <cmath>
#include <cstdint>

namespace aimp {
// Pure, bounded horizontal velocity experiment, not a teleport or animation
// request. Preserve the native vertical component and SIMD padding verbatim.
enum class VelocityDecision { Observe, Drive, Stop };
inline VelocityDecision CloneVelocity(uint32_t elapsed, float dt, const float origin[3],
    const float position[3], const float native[4], const float axis[2], float output[4]) {
    if (elapsed >= 10000 || !std::isfinite(dt) || dt <= 0 || dt > 0.1f)
        return VelocityDecision::Stop;
    for (int i=0;i<3;++i) {
        if (!std::isfinite(origin[i]) || !std::isfinite(position[i]) ||
            !std::isfinite(native[i]) || std::fabs(position[i])>100000 ||
            std::fabs(origin[i])>100000 || std::fabs(native[i])>50)
            return VelocityDecision::Stop;
    }
    if (!std::isfinite(axis[0]) || !std::isfinite(axis[1]) ||
        std::fabs(axis[0]*axis[0]+axis[1]*axis[1]-1.0f)>0.01f)
        return VelocityDecision::Stop;
    const float dx=position[0]-origin[0], dz=position[2]-origin[2];
    if (dx*dx+dz*dz>1.25f*1.25f || std::fabs(position[1]-origin[1])>0.5f)
        return VelocityDecision::Stop;
    if (elapsed<2000) return VelocityDecision::Observe;
    // One smooth out-and-back excursion, maximum desired displacement0.6m.
    // Starts/ends with zero desired velocity. Never chase a distant target.
    const float phase=(elapsed-2000)*0.001f*0.7853981634f;
    const float offset=0.3f*(1.0f-std::cos(phase));
    const float speed=0.235619449f*std::sin(phase);
    output[0]=axis[0]*speed+0.8f*(axis[0]*offset-dx);
    output[2]=axis[1]*speed+0.8f*(axis[1]*offset-dz);
    const float length=std::sqrt(output[0]*output[0]+output[2]*output[2]);
    if (length>0.4f) { output[0]*=0.4f/length; output[2]*=0.4f/length; }
    output[1]=native[1]; output[3]=native[3];
    return VelocityDecision::Drive;
}
}
