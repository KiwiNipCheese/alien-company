#pragma once
#include <cstdint>
#include <string>
namespace aimp {
// early: peer packets that arrived before this endpoint prepared (dropped; the
// peer's Hello repeats and its baseline waits for our Hello).
// hellos: Hellos sent. refused: peer baselines we could not admit in time and
// asked to be re-captured. refusedByPeer/reoffered: the same for our baseline.
struct HidingChannelSnapshot {bool prepared=false,ready=false,failed=false;
    uint32_t sent=0,received=0,rejected=0,applied=0,early=0,hellos=0,refused=0,refusedByPeer=0,reoffered=0,late=0;const char* reason="idle";};
bool HidingChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count);
bool HidingChannelGameplayOpen();
void HidingChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady);
bool HidingChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void HidingChannelReset();
// A failed channel starts again within the admitted session (net/feature_recovery.h): the copy is let go, its identity and the
// private graph stay, and the next Prepare goes through Hello and a fresh baseline as the first one did.
void HidingChannelRestart();
bool HidingChannelRetireReady();
HidingChannelSnapshot HidingChannelRead();
bool HidingChannelTold();   // the partner has confirmed all that this channel had to say of the own player
std::string HidingChannelJson();
// Explicit local native replay shares source/timeline clocks with the player
// stream and enters the same decoder/admission/native consumer as real peers.
const char* HidingChannelRecordStartAt(uint32_t sourceStartMs);
const char* HidingChannelRecordStop();
bool HidingChannelRecordingSource(uint32_t& sourceStartMs);
const char* HidingChannelReplayPrepare();
const char* HidingChannelReplayRunAt(uint32_t timelineStartMs);
const char* HidingChannelReplayStop();
void HidingChannelLocalTick();
struct HidingReplaySnapshot {bool recording=false,prepared=false,replaying=false,baselineReady=false,finished=false,failed=false;
    uint32_t sourceStartMs=0,startedMs=0,durationMs=0;const char* reason="idle";};
HidingReplaySnapshot HidingChannelReplayRead();
}
