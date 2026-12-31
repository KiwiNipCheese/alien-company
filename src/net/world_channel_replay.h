#pragma once
#include <cstdint>
#include <string>
#include "game/entity_path.h"
namespace aimp {
constexpr unsigned WorldPickupReceiptHistory=8;
// Historical result of the exact equipment revision followed by the collector
// ledger result. This is private item-state readback, not another Add call.
// checkedAt is when World consumed that proof, not the native apply time.
struct WorldPickupReceiverReceipt {
    entity_path::Path path;
    uint64_t transaction=0,peer=0,remoteEpoch=0,localEpoch=0;
    uint32_t process=0,generation=0,sourceGeneration=0,sourceStartMs=0,startedMs=0,checkedAt=0;
    uint32_t sourceAt=0,recordAt=0,equipmentAt=0;
    uintptr_t body=0,inventory=0,localBody=0;
    uint32_t actorId=0,localActorId=0,itemKey=0,requested=0,granted=0,remaining=0;
    uint32_t equipmentRevision=0,equipmentCount=0;
    bool privateItemReadback=false,localItemUnchangedAtApply=false,ledgerCompleted=false;
};
struct WorldChannelReplaySnapshot {
    bool recording=false,prepared=false,replaying=false,baselineReady=false,finished=false,failed=false;
    uint32_t sourceStartMs=0,startedMs=0,durationMs=0;
    unsigned sourceTool=0,sourcePickup=0,toolApplied=0,pickupPrivateApplied=0;
    unsigned pickupReceiptCount=0,pickupReceiptEvicted=0;
    WorldPickupReceiverReceipt pickupReceipts[WorldPickupReceiptHistory]{};
    const char* reason="idle";
};
const char* WorldChannelRecordStartAt(uint32_t sourceStartMs);
const char* WorldChannelRecordStop();
bool WorldChannelRecordingSource(uint32_t& sourceStartMs);
bool WorldChannelSourceRetired();
const char* WorldChannelReplayPrepare();
const char* WorldChannelReplayRunAt(uint32_t timelineStartMs);
void WorldChannelReplayStop();
void WorldChannelLocalTick();
bool WorldChannelReplayRetireReady();
WorldChannelReplaySnapshot WorldChannelReplayRead();
std::string WorldChannelReplayJson();
// Internal explicit-offline admission used by production world channels. It
// pins the real player's already admitted native lifetime; it grants no input.
bool WorldChannelReplayLeaseCurrent(uint64_t peer,uint64_t remoteEpoch,uint64_t localEpoch,
    uint32_t generation,uint32_t sourceGeneration);
}
