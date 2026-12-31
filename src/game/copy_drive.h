#pragma once
#include "game/full_player_remote_policy.h"
#include <cstdint>
#include <string>

// The partner's walking body follows its owner's positions ([net] copy_drive = position; copy_drive_policy.h). Nothing here is fatal:
// whatever is unexpected leaves the native velocity as it is, which is copy_drive = input.
namespace aimp {
// The physics phase of the copy (FullPlayerRemotePhysicsTick), once per step on its stack: without a Grant until its end the drive stands
// aside until the next step.
class CopyDrivePermit {
    bool granted_=false;
public:
    CopyDrivePermit()=default;CopyDrivePermit(const CopyDrivePermit&)=delete;CopyDrivePermit& operator=(const CopyDrivePermit&)=delete;
    ~CopyDrivePermit();
    // The copy stands where it belongs, walks freely and its owner's samples are fresh.
    void Grant(uintptr_t body,uintptr_t wrapper,uint32_t lease,const float root[3],const full_player_remote::Trail& way,const full_player_input::Frame& owner);
};
// A sample of its owner was accepted (any thread).
void CopyDriveSample(uint32_t lease,const float root[3],uint32_t capturedMs,const full_player_input::Frame& owner,bool jumped);
// 785160's hook (clone_physics.cpp): true with `out` set when this body's X/Z is replaced.
bool CopyDriveVelocity(uintptr_t base,uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt,float out[4]);
// The drive moved the body within the last moment and it is near its owner: its stick then needs no steering of its own.
bool CopyDriveHolds(uint32_t now);
// The drive brings the copy back over a distance to an owner that stands: the stick its legs need for it (WalkIn is for a last step). False: nothing to do.
bool CopyDriveWalks(float& lateral,float& forward,float& magnitude,float heading,const full_player_remote::Trail& way,const float copy[3],uint32_t now);
// The copy is `left` metres late and would be placed (`late`): true while the drive brings it back itself.
bool CopyDriveReturns(bool late,float left,uint32_t now);
struct CopyDriveSnapshot {
    uint32_t calls=0,drives=0,denied=0,refused=0,blocked=0,thread=0,permits=0,returning=0,leaps=0,carries=0;   // carries: steps of a fall that went with its owner (Carry); leaps: steps that took it to its owner after this machine stood still
    float in[3]{},out[2]{},target[2]{},dt=0,wallMs=0,capsuleM=0;bool drove=false;
    uint32_t action=0,mode=0,delayMs=0;    // delayMs: shown this long after its owner was there
};
CopyDriveSnapshot CopyDriveRead();
const char* CopyDriveCommand(const char* text);   // twin only: twin-copy-drive:<input|position|replace>:<delay ms>:<ahead ms>, instead of the ini
std::string CopyDriveJson();
}
