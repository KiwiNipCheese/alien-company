#pragma once
#include <cstdint>
#include <string>
#include "net/pickup_wire.h"
namespace aimp {
struct PickupChannelSnapshot {bool prepared=false,ready=false,failed=false;uint32_t sent=0,received=0,rejected=0,granted=0;const char* reason="idle";};
bool PickupChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count);
bool PickupChannelGameplayOpen();
void PickupChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady);
bool PickupChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void PickupChannelReset();
bool PickupChannelRetireReady();
void PickupChannelConfigure(bool atOnce);   // [net] pickup_at_once
PickupChannelSnapshot PickupChannelRead();
std::string PickupChannelJson();
bool PickupChannelReplayBind(const pickup_wire::LoadKey&,const pickup_wire::Epoch& local,const pickup_wire::Epoch& remote,uint64_t peer);
bool PickupChannelReplayAdmitted(const pickup_wire::Packet&);
bool PickupChannelReplayCompleted(const pickup_wire::Packet&);
}
