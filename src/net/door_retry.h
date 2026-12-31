#pragma once
#include <cstdint>
// Client: a friend's refused open of an occupant-less door (flag 80000: TECH_HUB package doors, the Array
// low vents) is re-sent while the friend stays at it and the host's door is still shut.
//
// The friend's own sensor fires request_open once or twice as it walks in (door_trace.cpp CaptureLocalOpen).
// The host refuses a request its copy of the friend cannot back yet (right after a teleport the copy is still
// where the friend was: a door 29 m away was sent once and never opened). Nothing on the friend's machine sends it again while it
// stands there, and the host's own sensor never sees the copy. One slot per catalogued door:
// - armed by the friend's own sensor open (not by a retry, not by a forced open),
// - a retry at most every IntervalMs, at most MaxAttempts per arming, none after WindowMs,
// - only while no request of the client is in flight (one at a time, door_channel.cpp TickRequests),
// - disarmed when the host's door opens (or locks) or the friend leaves the door's capture reach.
// The host still decides every retry exactly like the first request (door_channel.cpp ReceiveRequest).
namespace aimp::door_retry {
constexpr uint32_t IntervalMs=500,WindowMs=6000;
constexpr unsigned MaxAttempts=8;
struct Slot {bool active=false;uint8_t attempts=0;uint32_t armedAt=0,nextAt=0;};
// Idempotent while armed: a native re-fire does not extend the bound.
inline bool Arm(Slot& s,uint32_t now){if(s.active)return false;s={true,0,now,now+IntervalMs};return true;}
struct Inputs {bool busy=false,hostOpen=false,hostLocked=false,inReach=false;};
enum class Step {Idle,Wait,Retry,Done};
inline Step Tick(Slot& s,uint32_t now,const Inputs& in){
    if(!s.active)return Step::Idle;
    if(in.hostOpen||in.hostLocked||!in.inReach||s.attempts>=MaxAttempts||now-s.armedAt>=WindowMs){s={};return Step::Done;}
    if(in.busy||int32_t(now-s.nextAt)<0)return Step::Wait;
    ++s.attempts;s.nextAt=now+IntervalMs;return Step::Retry;
}
}
