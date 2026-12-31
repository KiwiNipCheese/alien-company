#pragma once
#include "net/npc_position_wire.h"
#include "net/avatar_wire.h"

namespace aimp::alien_source {
// A completed pose may be published after a newer raw actor capture. Keep
// independent serial clocks: its original pose still belongs in presentation,
// but cannot move the motion timeline backwards or renew a cached pose.
struct Cursor {
    bool haveMotion=false,havePose=false;
    uint32_t motionMs=0,poseMs=0;
};
struct Selection {
    npc_position::State motion;
    uint32_t mode=0;
    bool motionReady=false,poseFresh=false,poseReady=false,motionFromPose=false;
};
inline Selection Select(Cursor& cursor,const npc_position::State& raw,uint32_t rawMode,
    bool captured,const avatar::Frame& pose,uint32_t sampled,const float physical[3],uint32_t now,bool motionPoseCompatible=true){
    Selection out;out.motion=raw;out.mode=rawMode;
    out.poseFresh=captured&&physical&&uint32_t(now-sampled)<=250;
    out.poseReady=out.poseFresh&&(!cursor.havePose||npc_position::Newer(sampled,cursor.poseMs));
    out.motionFromPose=motionPoseCompatible&&out.poseReady&&(!cursor.haveMotion||npc_position::Newer(sampled,cursor.motionMs));
    if(out.motionFromPose){
        std::memcpy(out.motion.root,pose.root,12);std::memcpy(out.motion.physics,physical,12);
        out.motion.yaw=std::remainder(pose.yaw,6.283185307f);out.motion.yawValid=true;
        out.motion.sampleTimeMs=sampled;out.mode=pose.mode;
    }
    out.motionReady=uint32_t(now-out.motion.sampleTimeMs)<=250&&
        (!cursor.haveMotion||npc_position::Newer(out.motion.sampleTimeMs,cursor.motionMs));
    if(out.motionReady){cursor.haveMotion=true;cursor.motionMs=out.motion.sampleTimeMs;}
    if(out.poseReady){cursor.havePose=true;cursor.poseMs=sampled;}
    return out;
}
}
