#pragma once
#include <cstdint>
#include <string>
namespace aimp {
// Reuse the existing trigger hook; never install a competing phase detour.
using AuthoredAssignFn=void* (__thiscall*)(void*,const void*);
using AuthoredCallbackFn=void* (__thiscall*)(void*,unsigned*,const unsigned*,unsigned,unsigned,const void*);
const char* AuthoredAlienRequest(uint32_t generation,uintptr_t player);
// Dedicated offline recording lease. The coordinator calls this only after
// all five same-clock recorders committed their initial absent lifecycle.
const char* AuthoredAlienRequestRecording(uint32_t process,uint32_t generation,uint32_t sourceStartMs);
void AuthoredAlienCancelRecording(uint32_t process,uint32_t generation,uint32_t sourceStartMs);
struct AuthoredAlienRecordingSnapshot {
    bool matching=false,pending=false,observing=false,observed=false,failed=false;
    uint32_t calls=0;
    const char* state="idle";
};
AuthoredAlienRecordingSnapshot AuthoredAlienRecordingRead(uint32_t process,uint32_t generation,uint32_t sourceStartMs);
bool AuthoredAlienBusy();
bool AuthoredAlienCancelObservation(); // No native despawn; checkpoint recovery only.
void AuthoredAlienTriggerPhase(void* manager,unsigned mode,uintptr_t base,
    AuthoredAssignFn handle,AuthoredAssignFn trigger,AuthoredCallbackFn callback);
std::string AuthoredAlienJson();
}
