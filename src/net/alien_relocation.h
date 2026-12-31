#pragma once
#include "net/npc_position_wire.h"
#include <cmath>
#include <cstring>

namespace aimp::alien_relocation {
// A completed explicit native transform followed by its physical controller
// reset. A position jump alone can never construct this event.
enum class Producer:uint8_t {Transform=1,Forced=2,Selector=3};
struct Event {
    uint64_t revision=0;
    uint32_t sourceMs=0,beganMs=0;
    Producer producer=Producer::Transform;
    float origin[3]{},target[3]{},yaw=0;
    bool yawValid=false;
};
constexpr size_t Bytes=64;
inline bool Valid(const Event& e){return e.revision&&unsigned(e.producer)>=1&&unsigned(e.producer)<=3&&
    uint32_t(e.sourceMs-e.beganMs)<=250&&npc_position::ValidVector(e.origin)&&npc_position::ValidVector(e.target)&&
    std::isfinite(e.yaw)&&(e.yawValid?std::fabs(e.yaw)<=6.283186f:e.yaw==0);}
inline bool Same(const Event& a,const Event& b){return a.revision==b.revision&&a.sourceMs==b.sourceMs&&a.beganMs==b.beganMs&&
    a.producer==b.producer&&a.yawValid==b.yawValid&&a.yaw==b.yaw&&!std::memcmp(a.origin,b.origin,12)&&!std::memcmp(a.target,b.target,12);}
inline size_t Encode(const Event& e,uint8_t* out,size_t capacity){
    if(!out||capacity<Bytes||!Valid(e))return 0;std::memset(out,0,Bytes);
    npc_position::Put(out,0x314C4552,4);out[4]=1;out[5]=uint8_t(e.producer);out[6]=e.yawValid;
    npc_position::Put(out+8,e.revision,8);npc_position::Put(out+16,e.sourceMs,4);npc_position::Put(out+20,e.beganMs,4);
    for(unsigned i=0;i<3;++i){npc_position::PutFloat(out+24+4*i,e.origin[i]);npc_position::PutFloat(out+36+4*i,e.target[i]);}
    npc_position::PutFloat(out+48,e.yaw);return Bytes;
}
inline bool Decode(const uint8_t* in,size_t size,Event& out){out={};
    if(!in||size!=Bytes||npc_position::Get(in,4)!=0x314C4552||in[4]!=1||in[6]>1||in[7]||
       npc_position::Get(in+52,4)||npc_position::Get(in+56,8))return false;
    Event e;e.producer=Producer(in[5]);e.yawValid=in[6]!=0;e.revision=npc_position::Get(in+8,8);
    e.sourceMs=uint32_t(npc_position::Get(in+16,4));e.beganMs=uint32_t(npc_position::Get(in+20,4));
    for(unsigned i=0;i<3;++i){e.origin[i]=npc_position::GetFloat(in+24+4*i);e.target[i]=npc_position::GetFloat(in+36+4*i);}e.yaw=npc_position::GetFloat(in+48);
    if(!Valid(e))return false;out=e;return true;
}
}
