#pragma once
#include <cstdint>
#include <string>
namespace aimp {
// Host-owned door access over the network: door switch
// and panel lock states host -> client, a friend's own unlock/power-on as a
// request, and the party's keycards/gating tools as a union both sides apply.
// Session/Present thread only.
void AccessChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady);
bool AccessChannelReceive(uint64_t sender,const uint8_t* data,unsigned size);
void AccessChannelReset();
std::string AccessChannelJson();
}
