#pragma once
#include <cstdint>
#include <string>
namespace aimp {
struct NpcPositionActor;
struct AlienChannelSnapshot {
    bool prepared=false,ready=false,failed=false,present=false,peerApplied=false;
    uint32_t incarnation=0,sent=0,received=0,rejected=0,motionSubmitted=0,poseSubmitted=0;
    uint64_t revision=0;const char* reason="idle";
};
bool AlienChannelPrime(uint64_t host,uint64_t self,uint32_t expectedGeneration);
bool AlienChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count);
bool AlienChannelGameplayOpen();
void AlienChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady);
bool AlienChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
// Retain only the pinned terminal encounter under the existing native player
// death lease; true means original action/health receipts still need draining.
bool AlienChannelDrainTerminal(uint64_t host);
void AlienChannelReset();
bool AlienChannelRetireReady();
AlienChannelSnapshot AlienChannelRead();
// Session-thread source identity; retained action receipts use the same
// exact source incarnation while its lifecycle transition waits for ACKs.
bool AlienChannelSourceIdentity(const NpcPositionActor&,uint32_t& incarnation);
bool AlienChannelSourceActionsEnded();
std::string AlienChannelJson();
// Explicit local recording/replay joins the combined native player/NPC runner.
// Prepare is asynchronous and does not choose a source clock. It holds only
// the exact authored source until every recorder is armed on the shared clock.
const char* AlienChannelRecordPrepare(bool requireAbsent=false);
// Session-thread proof of the initial absence packet actually written before
// the separate native authored-spawn recording lease may be queued.
bool AlienChannelRecordingSpawnReady(uint32_t process,uint32_t generation,uint32_t sourceStartMs);
bool AlienChannelRecordCommit();
void AlienChannelRecordCancel();
bool AlienChannelRecordAdmissionActive();
bool AlienChannelRecordAdmissionIdle();
const char* AlienChannelRecordStartAt(uint32_t sourceStartMs);
const char* AlienChannelRecordStop();
bool AlienChannelRecordingSource(uint32_t& sourceStartMs);
const char* AlienChannelReplayPrepare(bool faults);
const char* AlienChannelReplayRunAt(uint32_t startedMs);
void AlienChannelReplayStop();
void AlienChannelLocalTick();
struct AlienChannelReplaySnapshot {bool recording=false,prepared=false,replaying=false,finished=false,failed=false,lifecycleReady=false;std::string reason;};
AlienChannelReplaySnapshot AlienChannelReplayRead();
}
