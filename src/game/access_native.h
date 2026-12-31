#pragma once
#include "net/access_wire.h"
#include <cstdint>
#include <string>
namespace aimp {
// Native side of host-owned door access.
// - Door_Package switches (access_catalog.h) resolved per load; on the client
//   (door gate closed) every local write to one is refused and its value comes
//   from the host; a friend's own unlock/power-on becomes a request.
// - Party progression (keycards, gating tools) read from and granted to the
//   local inventory ([[base+12F0C88]+44]; 37FFA0 AddKeycard, 37FF10 grant
//   tool, 37FF30 set tool level), only ever added.
// All native calls run in the 52CE20 frame pass (trigger_phase.h) under the
// CATHODE critical section; the channel only fills the mailbox.
struct AccessNativeSnapshot {
    bool installed=false,gateClosed=false,partyValid=false;uint32_t generation=0;
    unsigned resolved=0,applied=0,applyFailed=0,blocked=0,captured=0,grants=0,desiredDiff=0,hostWrites=0,echoes=0;
    access_wire::Bitmap known{},values{};access_wire::Party party;access_wire::Gear gear;
    const char* reason="idle";
};
bool AccessNativeInstall(uintptr_t base);
void AccessNativePhase(uintptr_t base,void* manager,unsigned mode);
// Called by the set_false detour (tool_native.cpp) and our set_true detour for a
// write the tool channel does not own. true = refused (the detour returns true
// without the native write).
bool AccessNativeSwitchGate(void* self,void* handle,void* trigger,bool value);
AccessNativeSnapshot AccessNativeRead();
// Client: follow the host's values (cleared = stop applying).
void AccessNativeSetDesired(const access_wire::Bitmap& known,const access_wire::Bitmap& values);
void AccessNativeClearDesired();
// Host: one validated client write to apply natively.
bool AccessNativeQueueWrite(unsigned index,bool value);
// Both: grant whatever of `wanted` the local player lacks (never removes).
void AccessNativeSetPartyTarget(const access_wire::Party& wanted,const access_wire::Gear& gear);
void AccessNativeClearPartyTarget();
struct AccessLocalRequest {unsigned index=0;bool value=false;uint32_t capturedMs=0;};
bool AccessNativePopRequest(AccessLocalRequest& out);
// Distance from a body root to the root of door `door` (catalog index); <0 unknown.
float AccessNativeDoorDistance(unsigned door,uintptr_t body);
float AccessNativeLocalDoorDistance(unsigned door);
// Twin-only commands (twin.cpp): twin-access-keycard:<uid>, twin-access-tool:<t>:<level>,
// twin-access-switch:<index>:<0|1> (a local write through the hooked native path),
// twin-access-use:<door> (a local request_open through the hooked native path).
// twin-access-weapon:<slot>, twin-access-unweapon:<slot>, twin-access-recipe:<i>:<level>: the own
// player gains (or loses) a piece of shared equipment, through the same native calls the grants use.
const char* AccessTwinCommand(const std::string& command);
// Twin status: {weapons,recipes,party:{...},granted,late}.
std::string AccessNativeGearJson();
// Twin status: every resolved catalog door {i,kind,flags,pos} (scenarios pick doors from it).
std::string AccessNativeDoorsJson();
}
