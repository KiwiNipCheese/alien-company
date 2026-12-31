#pragma once
#include <cstdint>
#include <string>
#include "game/entity_path.h"
namespace aimp {
// Verified TECH_COMMS authored doors; explicit per-load enable required.
const char* DoorChannelEnable(bool enabled);
void DoorChannelTick(uint64_t host,const uint64_t* admitted,unsigned count);
bool DoorChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void DoorChannelReset();
void DoorChannelBootstrapBegin(uint32_t expectedGeneration,bool client);
void DoorChannelBootstrapClear();
// Explicit offline native exercise. Session must call LocalTick even when its
// networking loop is disabled. Stop requests restoration within the same 15s
// deadline; a reset/load change aborts without touching a replacement object.
const char* DoorChannelReplayStart();
const char* DoorChannelReplayStop();
// Captured authored-world stream for the combined offline replay. Recording
// scans the catalog but coverage counts only settled native instances observed.
// Prepare validates the entire sealed file before native admission; the caller
// must also call RecordingSource before reserving the one-shot player context.
const char* DoorChannelRecordStartAt(uint32_t sourceStartMs);
const char* DoorChannelRecordStop();
bool DoorChannelRecordingSource(uint32_t& sourceStartMs);
const char* DoorChannelReplayPrepare();
const char* DoorChannelReplayRunAt(uint32_t timelineStartMs);
struct DoorChannelReplaySnapshot {
    bool recording=false,prepared=false,replaying=false,baselineReady=false,finished=false,failed=false;
    uint32_t sourceStartMs=0,startedMs=0,durationMs=0;
    unsigned paths=0,rows=0,applied=0,coalesced=0,observedChanges=0,nativeQueued=0;
    const char* reason="idle";
    std::string nativeReceipts="[]";
};
DoorChannelReplaySnapshot DoorChannelReplayRead();
bool DoorChannelReplayRetireReady();
void DoorChannelLocalTick();
struct DoorChannelSnapshot {
    bool enabled=false;uint64_t host=0;unsigned sent=0,received=0,applied=0,rejected=0,observed=0,pending=0;
    bool replayActive=false,replayOppositeObserved=false,replayRestored=false;
    unsigned requestsCaptured=0,requestsSent=0,requestsReceived=0,requestsApplied=0,requestsDenied=0;
    // Client: retries of a friend's refused open (net/door_retry.h) and the arming opens. Host: friend
    // requests refused by the twin fault [debug] door_request_refusals.
    unsigned requestRetries=0,retriesArmed=0,twinRefused=0;
    // Client: native slots released while the applied door was still animating (door_apply.h).
    unsigned animatingReleased=0;
    // Client: doors opened by their aperture helper because the ordinary request never moved them (door_apply.h OpenNow).
    unsigned openedByForce=0;
    // Host: friend requests that waited for the friend's copy or the door, and those opened on the friend's own
    // position because the copy could not back them. Both: the last answer's reason (door_request.h).
    unsigned requestsWaited=0,requestsByPosition=0;
    unsigned keptOpen=0;   // client: irises the host shut while this player was in their way
    unsigned predicted=0,predictionsLost=0;   // client: doors it opened at once; those the host did not open
    const char* lastReason="none";
    bool requestPending=false;const char* requestState="idle";
    const char* replayState="idle";
    uint32_t replayGeneration=0,replayEntity=0,replayAllocation=0,replayOriginalFlags=0,replayCurrentFlags=0,replayElapsedMs=0;
};
DoorChannelSnapshot DoorChannelRead();
bool DoorChannelAllowsLocalControl();
// Native trigger thread reads only an atomic load-generation gate. Caller must
// have resolved one of the approved authored Door paths before consulting it.
bool DoorChannelAllowsNativeRequest(uint32_t generation);
// Called only by a Door_Package open whose retained native TriggerInfo ancestry
// reaches its exact UI_Icon start (actual enabled native use event).
// Copies full path/op/time into a bounded inbox; never sends or invokes native code.
// Also a friend's other local open of a requestable door near it (access_catalog.h;
// force = its force_open, e.g. a brace or a floor vent).
// retry = the friend's own open of an occupant-less (flag 80000) door: arms its bounded client retry.
// predicted = the door opens here at the same time (DoorChannelMayPredict): kept open until the host has answered.
bool DoorChannelCaptureRequest(uint32_t generation,const entity_path::Path&,bool close,uint32_t capturedMs,bool force=false,bool retry=false,bool predicted=false);
// Client, any thread ([net] door_predict): the host's door is shut and unlocked, so the friend's own open need not wait for it.
bool DoorChannelMayPredict(uint32_t generation,unsigned index);
// Twin testbed fault ([debug] door_request_refusals = N, AIMP_TWIN only): the host refuses each door's first
// N friend open requests of a load as if its copy had not arrived yet (exercises the client retry live).
void DoorChannelTwinRefusals(unsigned perDoor);
// Client, any thread: the host's state for this catalogued door is open, so it may open here by its own logic too.
bool DoorChannelHostWantsOpen(uint32_t generation,unsigned index);
bool DoorChannelPeerRequestActive(uint64_t lease,uint32_t generation);
// Native world-result lease; separate from a player's range-validated intent.
bool DoorChannelWorldApplyActive(uint64_t lease,uint32_t generation);
}
