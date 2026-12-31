#pragma once
#include <cstdint>
#include <string>
#include "net/tool_wire.h"
namespace aimp {
struct ToolChannelSnapshot {bool prepared=false,ready=false,failed=false;uint32_t sent=0,received=0,rejected=0,completed=0,refused=0,twinRefused=0;
    const char* reason="idle";const char* lastRefusal="none";};
// [net] tool_refusal_recover: a refused completion refuses that one action and keeps the channel (off: the
// historic hard fail). refusals: twin [debug] tool_refusals (the host refuses the friend's first N per load).
void ToolChannelConfigure(bool recoverRefusals,unsigned twinRefusals);
bool ToolChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count);
bool ToolChannelGameplayOpen();
void ToolChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady);
bool ToolChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void ToolChannelReset();
bool ToolChannelRetireReady();
ToolChannelSnapshot ToolChannelRead();
std::string ToolChannelJson();
bool ToolChannelReplayBind(const tool_wire::LoadKey&,const tool_wire::Epoch& local,const tool_wire::Epoch& remote,uint64_t peer);
bool ToolChannelReplayApplied(const tool_wire::Packet&);
bool ToolChannelReplayAccepted(const tool_wire::Packet&);
}
