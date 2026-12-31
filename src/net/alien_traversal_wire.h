#pragma once
#include "net/npc_position_wire.h"
namespace aimp::alien_traversal {
// Pointer-free authored vent-path input. Epoch/path/incarnation live in the
// enclosing Alien packet; native request/control/graph addresses never travel.
enum class Phase:uint8_t {Running=1,Ended=2};
enum class Variant:uint8_t {Front=1,Back=2};
enum class End:uint8_t {None=0,Completed=1,Cancelled=2,Failed=3};
struct Event {
    uint64_t revision=0;uint32_t sequence=0,sourceMs=0,beganMs=0,speed=3;
    Phase phase=Phase::Running;Variant variant=Variant::Front;End end=End::None;
    float goal[3]{},origin[3]{},avoidance[3]{},parameters[4]{};
};
constexpr size_t Bytes=84;
inline bool SameAction(const Event& a,const Event& b){return a.revision&&a.revision==b.revision&&a.beganMs==b.beganMs&&a.variant==b.variant&&a.speed==b.speed&&
    !memcmp(a.goal,b.goal,sizeof(a.goal))&&!memcmp(a.origin,b.origin,sizeof(a.origin))&&!memcmp(a.avoidance,b.avoidance,sizeof(a.avoidance))&&!memcmp(a.parameters,b.parameters,sizeof(a.parameters));}
inline bool Valid(const Event& e){
    if(!e.revision||!e.sequence||e.speed!=3||(e.variant!=Variant::Front&&e.variant!=Variant::Back)||
       (e.phase!=Phase::Running&&e.phase!=Phase::Ended)||uint8_t(e.end)>3||
       ((e.phase==Phase::Running)!=(e.end==End::None))||
       !npc_position::ValidVector(e.goal)||!npc_position::ValidVector(e.origin)||!npc_position::ValidVector(e.avoidance))return false;
    for(float value:e.parameters)if(!std::isfinite(value)||value<0||value>10000)return false;
    if(e.variant==Variant::Front){for(float value:e.avoidance)if(value!=0)return false;for(float value:e.parameters)if(value!=0)return false;}
    return true;
}
inline size_t Encode(const Event& e,uint8_t* out,size_t capacity){
    if(!out||capacity<Bytes||!Valid(e))return 0;
    memset(out,0,Bytes);npc_position::Put(out,0x31545641,4);out[4]=1;out[5]=uint8_t(e.phase);out[6]=uint8_t(e.variant);out[7]=uint8_t(e.end);
    npc_position::Put(out+8,e.revision,8);npc_position::Put(out+16,e.sequence,4);npc_position::Put(out+20,e.sourceMs,4);
    npc_position::Put(out+24,e.beganMs,4);npc_position::Put(out+28,e.speed,4);
    memcpy(out+32,e.goal,12);memcpy(out+44,e.origin,12);memcpy(out+56,e.avoidance,12);memcpy(out+68,e.parameters,16);return Bytes;
}
inline bool Decode(const uint8_t* data,size_t size,Event& out){
    out={};if(!data||size!=Bytes||npc_position::Get(data,4)!=0x31545641||data[4]!=1)return false;
    Event e;e.phase=Phase(data[5]);e.variant=Variant(data[6]);e.end=End(data[7]);e.revision=npc_position::Get(data+8,8);
    e.sequence=uint32_t(npc_position::Get(data+16,4));e.sourceMs=uint32_t(npc_position::Get(data+20,4));e.beganMs=uint32_t(npc_position::Get(data+24,4));e.speed=uint32_t(npc_position::Get(data+28,4));
    memcpy(e.goal,data+32,12);memcpy(e.origin,data+44,12);memcpy(e.avoidance,data+56,12);memcpy(e.parameters,data+68,16);
    if(!Valid(e))return false;out=e;return true;
}
}
