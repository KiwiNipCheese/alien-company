#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include "net/npc_position_wire.h"

namespace aimp {
struct NativeMotionClock {
    float engineDelta=0,rate=0,readStep=0,ratio=0;
    uint32_t presentationMs=0,presentationElapsedMs=0;
    double exactMs=0;       // set by a caller whose interval is finer than whole milliseconds (copy_drive.cpp); 0: presentationElapsedMs
    bool intervalValid=false;
    bool valid=false,limited=false;
};
// Velocity is measured in metres per authority presentation second. This
// cursor belongs to one exact native actor, never to the process/frame clock.
// The selected packet timestamp may freeze at an extrapolation endpoint; use
// the clock passed into timeline selection, not that selected timestamp.
struct NativeMotionClockCursor {
    npc_position::Epoch epoch;
    uint32_t incarnation=0,generation=0,previousMs=0;
    bool primed=false;
    void Reset(){*this={};}
    bool Step(const npc_position::Epoch& nextEpoch,uint32_t nextIncarnation,
        uint32_t nextGeneration,uint32_t presentationMs,NativeMotionClock& clock){
        clock={};clock.presentationMs=presentationMs;
        if(!nextEpoch.Valid()||!nextIncarnation||!nextGeneration){Reset();return false;}
        const bool same=primed&&epoch==nextEpoch&&incarnation==nextIncarnation&&generation==nextGeneration;
        const auto elapsed=uint32_t(presentationMs-previousMs);
        // Clock remapping may move the authority clock backwards. Keep the
        // spent interval's high-water mark; re-anchoring behind it would spend
        // that same interval again when the clock catches up. Unsigned wrap
        // still advances normally for the bounded native callback cadence.
        if(same&&elapsed>0x7fffffffu)return false;
        epoch=nextEpoch;incarnation=nextIncarnation;generation=nextGeneration;previousMs=presentationMs;primed=true;
        // A duplicate never spends the same interval twice; a first/changed
        // lifetime or gap only establishes a new anchor, never catch-up motion.
        if(!same||!elapsed||elapsed>250)return false;
        clock.presentationElapsedMs=elapsed;clock.intervalValid=true;return true;
    }
};
// Caller owns the exact actor and CATHODE phase. Read only the pinned retail
// image's clock; this helper never changes an actor, clock, or native timestep.
template<class Read>
bool NativeMotionClockVelocity(uintptr_t base,Read read,float dt,float nativeY,float& x,float& z,NativeMotionClock& clock,bool limitFinalOutput=true){
    clock.engineDelta=clock.rate=clock.readStep=clock.ratio=0;clock.valid=clock.limited=false;
    // Native3F6890 scales its own engine-time input before3FFB7C. Our input
    // instead comes from the authority's GetTickCount presentation timeline.
    // The late global engine delta can be1/360
    // while exact actor callbacks are43ms apart; it is not this velocity's
    // elapsed clock. Keep it as evidence/pause admission, never the numerator.
    double engine=0;float rate=0;
    if(!base||!read(base+0x12410C0,&engine,sizeof(engine))||
       !read(base+0x1308850,&rate,sizeof(rate)))return false;
    if(std::isfinite(engine)&&std::fabs(engine)<=std::numeric_limits<float>::max())clock.engineDelta=static_cast<float>(engine);
    if(std::isfinite(rate))clock.rate=rate;
    // A frame older than the existing250ms motion lease is not catch-up time.
    // 3FFB55 substitutes .005 only for dt<=.001; that acceleration fallback
    // must not be mistaken for the real simulation step. The current rate is
    // diagnostic, not an equality assertion:3EB030 may slew it after input
    // construction. Conservatively decline the >=1000Hz fallback domain;
    // legitimate .005 steps at200Hz remain valid. A rate-configuration change
    // across this boundary during the native phase is unsupported.
    if(!clock.intervalValid||!clock.presentationElapsedMs||clock.presentationElapsedMs>250||
       !std::isfinite(engine)||engine<=0||engine>.25||clock.engineDelta<=0||rate<=0||
       !std::isfinite(rate)||!std::isfinite(dt)||dt<=.001f||dt>.1f||
       !std::isfinite(nativeY)||!std::isfinite(x)||!std::isfinite(z))return false;
    const float nativeStep=static_cast<float>(1.0/static_cast<double>(rate));
    if(std::isfinite(nativeStep))clock.readStep=nativeStep;
    if(!std::isfinite(nativeStep)||nativeStep<=.001f)return false;
    const double ratio=((clock.exactMs>0?clock.exactMs:static_cast<double>(clock.presentationElapsedMs))*.001)/dt;
    if(!std::isfinite(ratio)||ratio<=0)return false;
    clock.ratio=static_cast<float>(ratio);clock.valid=true;
    double vx=static_cast<double>(x)*ratio,vz=static_cast<double>(z)*ratio;
    // Original3FFA43..3FFB37 limits XYZ native velocity norm to100. The
    // replacement is later. Preserve Y/W and reserve Y's share of that bound.
    // Pre-collision callers only convert the interval. Their original solver
    // and coupled norm cap must see the whole intended vector, including Y
    // larger than100 before limiting; reserving that raw Y here would erase X/Z.
    if(limitFinalOutput){
        const double budget=std::sqrt((std::max)(0.0,10000.0-static_cast<double>(nativeY)*nativeY));
        const double speed=std::hypot(vx,vz);
        if(speed>budget){const double scale=budget/speed;vx*=scale;vz*=scale;clock.limited=true;}
    }
    x=static_cast<float>(vx);z=static_cast<float>(vz);return true;
}
}
