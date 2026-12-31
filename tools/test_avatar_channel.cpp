#include "net/avatar_channel.cpp"
#include <cassert>
#include <cstdio>
namespace aimp {
bool streamEnabled=false;avatar::Frame localFrame;std::vector<std::vector<uint8_t>> packets;
SteamTransport& SteamTransport::Get(){static SteamTransport t;return t;}
bool SteamTransport::Send(uint64_t peer,const void* data,uint32_t size,P2PSend){
    assert(peer==77);auto p=static_cast<const uint8_t*>(data);packets.emplace_back(p,p+size);return true;}
void ClonePoseStreamEnable(bool on){streamEnabled=on;}
bool ClonePoseStreamRead(avatar::Frame& out,uint32_t& generation){if(!streamEnabled)return false;out=localFrame;generation=1;return true;}
void LogWrite(const char*,const char*,...){}
}
using namespace aimp;
int main(){
    localFrame.bones.count=69;localFrame.bones.sequence=1;localFrame.health=600;localFrame.mode=6;
    for(unsigned i=0;i<69;++i)localFrame.bones.hash[i]=i+1;
    localFrame.sight={1,{0,1.6f,0},{0,.24f,0}};
    uint64_t stream=0;uint32_t generation=0,at=0;avatar::Frame frame;
    uint64_t allowed[]={77};AvatarChannelTick(allowed,1);assert(streamEnabled&&packets.size()==5);
    for(const auto& p:packets)AvatarChannelReceive(88,p.data(),uint32_t(p.size()));
    assert(!AvatarChannelRead(88,frame,stream,generation));assert(!AvatarChannelRead(77,frame,stream,generation));
    for(const auto& p:packets)AvatarChannelReceive(77,p.data(),uint32_t(p.size()));
    assert(AvatarChannelRead(77,frame,stream,generation,&at)&&frame.health==600&&frame.bones.count==69&&generation==1);
    assert(frame.sight.valid&&frame.sight.upper.y==1.6f);
    sight::Points endpoints;assert(sight::Generate(frame.sight,{{10,2,20},0},{10,2.92f,22},endpoints));
    assert(std::fabs(endpoints.point[2].x-10.2f)<.0001f);
    AvatarChannelTick(allowed,1);assert(packets.size()==5); // Do not resend same frame per Present.
    const auto savedAt=at;
    for(size_t i=1;i<packets.size();++i)AvatarChannelReceive(77,packets[i].data(),uint32_t(packets[i].size()));
    assert(AvatarChannelRead(77,frame,stream,generation,&at)&&at==savedAt);
    AvatarChannelTick(nullptr,0);assert(!streamEnabled&&!AvatarChannelRead(77,frame,stream,generation));
    assert(!AvatarChannelRead(0,frame,stream,generation));
    AvatarChannelReset();assert(!streamEnabled);
    puts("avatar channel PASS: production send/receive bridge with mock Steam, explicit peer admission, packet-cache copies, duplicate freshness, membership removal/reset");
}
