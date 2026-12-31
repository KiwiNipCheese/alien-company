#pragma once
#include <cstdint>
#include <cmath>

namespace aimp {
// Native camera/accessor outputs, captured as one source input sample. Angles
// retain the engine's conventions; headPitch/headYaw are pre-multiply getter
// results from 029F10(true)/028940(false), not inferred from movement heading.
struct FullPlayerAimState {
    uint8_t valid=0;
    float bodyYaw=0,cameraOffset[3]{},direction[3]{},distance=0;
    float headPitch=0,headYaw=0,look[2]{},recoil[2]{};
    // Native39C910 camera clearance:029410 direction times the negative
    // FollowBehavior22C minus124138C distance, captured with this input sample.
    float throwOffset[3]{};
};
inline bool FullPlayerAimValid(const FullPlayerAimState& a){
    if(a.valid>1)return false;
    const float scalars[]={a.bodyYaw,a.headPitch,a.headYaw,a.look[0],a.look[1],a.recoil[0],a.recoil[1],a.distance};
    for(float v:scalars)if(!std::isfinite(v)||std::abs(v)>100000.f)return false;
    float norm=0;
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(a.cameraOffset[i])||std::abs(a.cameraOffset[i])>20.f||
           !std::isfinite(a.throwOffset[i])||std::abs(a.throwOffset[i])>20.f||
           !std::isfinite(a.direction[i])||std::abs(a.direction[i])>1.01f)return false;
        norm+=a.direction[i]*a.direction[i];
    }
    return !a.valid||(norm>0.98f&&norm<1.02f&&a.distance>0&&a.distance<=100000.f&&
        std::abs(a.bodyYaw)<1000&&std::abs(a.headPitch)<1000&&std::abs(a.headYaw)<1000);
}
bool FullPlayerAimInstall(uintptr_t base);
// Game thread: the partner's pose is published although its head phase is not run (inside an authored animation; full_player_aim.cpp).
void FullPlayerAimKeepPose(uintptr_t body);
bool FullPlayerAimCapture(uintptr_t body,uintptr_t input,FullPlayerAimState& out);
void FullPlayerAimEnterActor(uintptr_t body);
void FullPlayerAimLeaveActor(uintptr_t body);
struct FullPlayerAimIdentity {
    uintptr_t body=0;
    uint32_t id=0,generation=0,lease=0;
    bool operator==(const FullPlayerAimIdentity&)const=default;
    bool Matches(uintptr_t currentBody,uint32_t currentId,uint32_t currentGeneration,uint32_t currentLease)const{
        return body&&id&&generation&&lease&&body==currentBody&&id==currentId&&generation==currentGeneration&&lease==currentLease;
    }
};
struct FullPlayerRetirementReceipt;
struct FullPlayerAimRetirementTargets {
    uintptr_t body=0,controller=0,heads[12]{};
    uint32_t id=0,generation=0;
    bool operator==(const FullPlayerAimRetirementTargets&)const=default;
};
// Caller holds CATHODE. Never waits for a native aim phase; failure leaves the
// exact native destruction/retirement operation pending for its next visit.
// Live destruction supplies/revalidates all six persistent look-at pairs at
// body+370. Consume omits targets and uses retained scalars without body reads.
bool FullPlayerAimTryRetirementDrain(const FullPlayerAimRetirementTargets* targets=nullptr);
void FullPlayerAimEndRetirementDrain();
void FullPlayerAimRetirementRefused(const char* reason);
void FullPlayerAimStartOver();   // the copy whose aim failed is abandoned (FullPlayerCopyStartOver, inside a retirement drain)
// Only the successful core retirement bookkeeping callback may complete this
// receipt. These functions inspect retained identities, never a destroyed body.
bool FullPlayerAimRetirementReady(const FullPlayerRetirementReceipt&);
void FullPlayerAimRetirementComplete(const FullPlayerRetirementReceipt&);
struct FullPlayerAimSnapshot {
    bool installed=false,failed=false,installationFailed=false,hasFailureHistory=false;
    uint32_t captured=0,rayApplied=0,headApplied=0,neutral=0,generation=0,sequence=0;
    float rayError=0,headError=0;
    FullPlayerAimIdentity failureOwner{};
    uint32_t failures=0,rejectedFailures=0,failureSequence=0,failureAt=0;
    float failureError=0;
    uint32_t failureOperands=0;
    uint64_t retiredSerial=0;
    const char* failurePhase="none";
    uintptr_t retirementBody=0,retirementController=0;
    uint32_t retirementId=0,retirementGeneration=0,retirementHeads=0,phaseRefused=0,blockedCallbacks=0;
    const char* retirementReason="none";
};
FullPlayerAimSnapshot FullPlayerAimRead();
}
