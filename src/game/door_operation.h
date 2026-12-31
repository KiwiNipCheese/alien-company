#pragma once
#include <cstdint>
namespace aimp {
// Order matches the four already-signature-checked native Door request handlers.
// ForceOpen (force_open E8F20) is only a friend's request the host decides
// (a brace, a floor vent): never part of the replicated desired state.
// OpenNow is the aperture helper itself (538F60), what the door's update calls once the zone behind the
// door is there: the last resort for a door that was asked and stays shut (net/door_apply.h).
enum class DoorOperation : unsigned {Open=0,Close=1,Lock=2,Unlock=3,ForceOpen=4,OpenNow=5};
// An automatic door with a ZoneLink does not open on request_open: E8B00 -> E6C10 asks for the zone behind it and
// sets 4 and 40000 (539DC0); the door's own update E6D20 opens it when the zone is there, or after 200 updates anyway.
inline bool DoorWaitsForZone(uint32_t flags){return (flags&0x40)&&!(flags&0x30000)&&(flags&0x40004)==0x40004;}
inline bool DoorDesiredState(uint32_t flags,bool& open,bool& locked){
    const auto phase=flags&0x30000,aperture=flags&0x60;
    // Original538F60 clears closed then sets10000 while opening;539330
    // clears open then sets20000 while closing. This is native intent, not
    // a completed aperture receipt. Contradictory/intermediate flag tuples
    // are not promoted into a desired state.
    if(phase){if(aperture||(phase!=0x10000&&phase!=0x20000))return false;open=phase==0x10000;}
    else {if(aperture!=0x20&&aperture!=0x40)return false;open=aperture==0x20;}
    locked=(flags&0x200)!=0;return true;
}
inline bool DoorOperationNeeded(DoorOperation operation,uint32_t flags){
    if(flags&0x30000)return false;
    switch(operation){
    case DoorOperation::Open:return !(flags&0x200)&&(flags&0x40);
    case DoorOperation::Close:return !(flags&0x200)&&(flags&0x20);
    case DoorOperation::Lock:return !(flags&0x200);
    case DoorOperation::Unlock:return (flags&0x200)!=0;
    case DoorOperation::ForceOpen:case DoorOperation::OpenNow:return (flags&0x40)!=0;
    }return false;
}
}
