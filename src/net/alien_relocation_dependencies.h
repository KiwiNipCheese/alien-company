#pragma once
#include "net/alien_relocation.h"
#include <deque>

namespace aimp::alien_relocation {
struct Pending {
    Event event;uint32_t receivedAt=0,sentAt=0;
    bool sent=false,clockValidated=false,submitted=false;
};
// The channel's actual dependency state. Clock authentication, actor identity
// and native dispatch remain in AlienChannel; this owns the immutable sample
// ages and the event/receipt barrier shared by all dependent consumers.
struct Dependencies {
    std::deque<Pending> relocations;
    Event appliedRelocation;
    uint64_t motionRelocation=0,driveRelocation=0;
    uint32_t motionReceived=0,driveReceived=0,motionSampleMs=0,driveSampleMs=0;
    bool motionObserved=false,driveObserved=false;

    void ResetDependencies(){relocations.clear();appliedRelocation={};
        motionRelocation=driveRelocation=0;motionReceived=driveReceived=motionSampleMs=driveSampleMs=0;
        motionObserved=driveObserved=false;}
    void ObserveMotion(uint64_t revision,uint32_t sampled,uint32_t received){
        motionRelocation=revision;motionSampleMs=sampled;motionReceived=received;motionObserved=true;}
    void ObserveDrive(uint64_t revision,uint32_t sampled,uint32_t received){
        driveRelocation=revision;driveSampleMs=sampled;driveReceived=received;driveObserved=true;}
    bool SampleReady(uint64_t revision,uint32_t sampled)const{
        if(revision>appliedRelocation.revision)return false;
        // Earlier in-flight samples, including conservative source labels on
        // pre-reset captures, cannot cross an already completed transform.
        return !appliedRelocation.revision||(revision==appliedRelocation.revision&&
            int32_t(sampled-appliedRelocation.sourceMs)>=0);
    }
    bool MotionReady(uint32_t now)const{return motionObserved&&uint32_t(now-motionReceived)<=250&&SampleReady(motionRelocation,motionSampleMs);}
    bool DriveReady(uint32_t now)const{return driveObserved&&uint32_t(now-driveReceived)<=250&&SampleReady(driveRelocation,driveSampleMs);}
    bool NativeReceiptReady(const Event& readback)const{return Valid(readback)&&!relocations.empty()&&relocations.front().submitted&&
        Same(relocations.front().event,readback);}
    // Called only after an exact native readback and successful ACK enqueue.
    // Neither condition alone can release dependent kinematics or teardown.
    bool CommitNativeReceipt(const Event& readback){if(!NativeReceiptReady(readback))return false;
        appliedRelocation=readback;relocations.pop_front();return true;}
    bool LifecycleBlocked(uint64_t current,uint64_t next)const{return current!=next&&!relocations.empty();}
};
}
