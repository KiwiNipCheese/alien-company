#pragma once
#include <cstdint>
#include <string>
namespace aimp {
struct HidingKillChannelSnapshot {bool prepared=false,ready=false,failed=false;uint32_t sent=0,received=0,rejected=0,applied=0,notShown=0;const char* reason="idle";};   // notShown: drag-outs of the partner that could not be shown here
bool HidingKillChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count);
void HidingKillChannelTick(uint64_t host,const uint64_t* admitted,unsigned count);
bool HidingKillChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void HidingKillChannelReset(bool live=false);   // live: the feature starts again in a running session
bool HidingKillChannelRetireReady();
// Retain only the already admitted action through the fixed native death lease.
// True means its native terminal receipt/peer acknowledgment is still pending.
bool HidingKillChannelDrainTerminal();
void HidingKillChannelCollectSource();
// The friend's machine: the start of a drag-out of the host is here and has not begun yet (its Alien is not free, the state it names is not shown yet). It begins only
// from that state, so every later one waits for it, "he is out" and those from inside (one from inside went past it, and the drag-out was
// never shown), no longer than the start itself may. revision: the state that is due.
bool HidingKillChannelStartWaits(uint32_t revision);
bool HidingKillChannelSourceRetired();
HidingKillChannelSnapshot HidingKillChannelRead();
std::string HidingKillChannelJson();
const char* HidingKillChannelRecordStartAt(uint32_t sourceStartMs);
const char* HidingKillChannelRecordStop();
bool HidingKillChannelRecordingSource(uint32_t& sourceStartMs);
const char* HidingKillChannelReplayPrepare();
const char* HidingKillChannelReplayRunAt(uint32_t timelineStartMs);
void HidingKillChannelReplayStop();
void HidingKillChannelLocalTick();
struct HidingKillReplaySnapshot {bool recording=false,prepared=false,replaying=false,finished=false,failed=false;uint32_t sourceStartMs=0,startedMs=0,durationMs=0;const char* reason="idle";};
HidingKillReplaySnapshot HidingKillChannelReplayRead();
}
