#pragma once
#include <cstdint>
namespace aimp {
struct NpcStepSnapshot {
    bool available=false,active=false;const char* state="idle";
    uintptr_t body=0;uint32_t id=0,generation=0;
    uint32_t creates=0,submits=0,stops=0,releases=0,visits=0,requestState=0;
    float horizontal=0,yaw=0,distance=0;
};
const char* NpcStepQueue(uint32_t id,uintptr_t body,uint32_t generation,bool directed=false,float yaw=0,float distance=0.8f);
void NpcStepCancel();
NpcStepSnapshot NpcStepRead();
const char* NpcDriveBegin(uint32_t id,uintptr_t body,uint32_t generation);
bool NpcDriveUpdate(uint32_t id,uintptr_t body,uint32_t generation,float yaw);
void CloneWalkInstall(); // Independent regular request-update hook.
bool CloneWalkQueue(uint32_t id,uintptr_t body);
bool CloneDriveArm(uint32_t id,uintptr_t body);
void CloneDriveInput(int forward,int right,bool allowed);
bool CloneWalkBusy();
void CloneWalkCancel(); // Queue cancellation, never call the engine on Present.
void CloneWalkTick(uintptr_t actor); // Before the native request-list iteration only.
void CloneWalkPoll();
}
