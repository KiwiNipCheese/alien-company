#pragma once
// Production channel fixtures only. These doubles do not establish native
// game application; they isolate admission, retries and application receipts.
#include "net/load_channel.h"
#include "net/player_channel.h"
#include "net/transport.h"
#include <cassert>
#include <vector>
namespace world_channel_fixture {
inline uint32_t now=100;
inline uint64_t endpoint=1;
inline uint32_t interactionWindow=250; // the peer's movement lease (PlayerChannelInteractionWindowMs)
inline std::vector<std::vector<uint8_t>> packets;
inline aimp::LoadChannelSnapshot Load(){aimp::LoadChannelSnapshot s;s.enabled=s.gameplayReady=true;
    s.host=1;s.hostNonce=11;s.clientNonce=22;s.sequence=3;s.generation=31;return s;}
inline aimp::PlayerChannelAdmissionSnapshot Player(){aimp::PlayerChannelAdmissionSnapshot s;
    s.host=1;s.peer=endpoint==1?2:1;s.localEpoch=endpoint==1?101:202;s.peerEpoch=endpoint==1?202:101;
    s.generation=31;s.peerGeneration=41;s.bound=s.physical=s.ready=true;return s;}
}
namespace aimp {
bool WorldChannelReplayLeaseCurrent(uint64_t,uint64_t,uint64_t,uint32_t,uint32_t){return false;}
LoadChannelSnapshot LoadChannelRead(){return world_channel_fixture::Load();}
PlayerChannelAdmissionSnapshot PlayerChannelAdmissionRead(){return world_channel_fixture::Player();}
uint32_t CharacterSpawnGeneration(){return 31;}
uint32_t PlayerChannelInteractionWindowMs(){return world_channel_fixture::interactionWindow;}
bool PlayerChannelAdmitInteraction(uint64_t id,uint64_t epoch,uint32_t source,uint16_t age,uint32_t now,uint32_t* result,uint32_t windowMs){
    if(!windowMs)windowMs=PlayerChannelInteractionWindowMs();
    const auto p=world_channel_fixture::Player();const auto elapsed=(std::max)(uint32_t(age),now-source);
    if(result)*result=elapsed;return id==p.peer&&epoch==p.peerEpoch&&elapsed<=windowMs;
}
SteamTransport& SteamTransport::Get(){static SteamTransport transport;return transport;}
bool SteamTransport::Init(){m_selfId=world_channel_fixture::endpoint;return true;}
bool SteamTransport::Send(uint64_t to,const void* data,uint32_t size,P2PSend){
    assert(to==world_channel_fixture::Player().peer);const auto bytes=static_cast<const uint8_t*>(data);
    world_channel_fixture::packets.emplace_back(bytes,bytes+size);return true;
}
}
