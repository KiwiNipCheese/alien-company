#pragma once
#include "net/tool_wire.h"
#include "net/pickup_wire.h"
#include "game/pickup_catalog.h"
#include <cstring>
namespace aimp::world_record {
constexpr uint32_t Magic=0x31524957,Seal=0xC105ED01,LimitMs=120000;
constexpr unsigned HeaderBytes=40,PrefixBytes=40,MaxRows=1024,MaxBytes=PrefixBytes+pickup_wire::MaxBytes;
enum class Kind:uint8_t {Tool=1,Pickup=2};
struct Header {uint32_t process=0,generation=0,start=0,duration=0,rows=0;uint64_t cookie=0;};
struct Row {
    uint32_t at=0,initial=0,before=0,after=0,completedAt=0,equipmentRevision=0,equipmentCount=0,equipmentAt=0;
    bool nativeExecuted=false;Kind kind=Kind::Tool;
    tool_wire::Packet tool;pickup_wire::Packet pickup;
};
inline bool ValidHeader(const Header& h,bool sealed){return h.process&&h.generation&&h.cookie&&h.rows<=MaxRows&&h.duration<=LimitMs&&(!sealed||h.duration);}
inline unsigned EncodeHeader(const Header& h,uint8_t* out,bool sealed){
    if(!out||!ValidHeader(h,sealed))return 0;std::memset(out,0,HeaderBytes);using pickup_wire::Put;
    Put(out,Magic,4);out[4]=1;Put(out+8,h.process,4);Put(out+12,h.generation,4);Put(out+16,h.start,4);
    Put(out+20,sealed?Seal:0,4);Put(out+24,h.duration,4);Put(out+28,h.rows,4);Put(out+32,h.cookie,8);return HeaderBytes;
}
inline bool DecodeHeader(const uint8_t* bytes,unsigned size,Header& out){
    out={};using pickup_wire::Get;if(!bytes||size!=HeaderBytes||Get(bytes,4)!=Magic||bytes[4]!=1||Get(bytes+5,3)||Get(bytes+20,4)!=Seal)return false;
    Header h;h.process=uint32_t(Get(bytes+8,4));h.generation=uint32_t(Get(bytes+12,4));h.start=uint32_t(Get(bytes+16,4));
    h.duration=uint32_t(Get(bytes+24,4));h.rows=uint32_t(Get(bytes+28,4));h.cookie=Get(bytes+32,8);if(!ValidHeader(h,true))return false;out=h;return true;
}
inline bool DecodeHeader(const uint8_t* bytes,Header& out){return DecodeHeader(bytes,HeaderBytes,out);}
inline bool ValidShape(const Row& r){
    if(r.at>LimitMs)return false;
    if(r.kind==Kind::Tool)return r.nativeExecuted&&tool_wire::Valid(r.tool)&&r.tool.kind==tool_wire::Kind::Commit&&
        !r.initial&&!r.before&&!r.after&&!r.completedAt&&!r.equipmentRevision&&!r.equipmentCount&&!r.equipmentAt;
    if(r.kind!=Kind::Pickup||!pickup_wire::Valid(r.pickup)||r.pickup.kind!=pickup_wire::Kind::Result||
       pickup_catalog::Index(r.pickup.path)<0||!r.initial||r.initial>32767||r.pickup.requested>r.initial||
       r.after<r.before||r.after-r.before!=r.pickup.granted||!r.equipmentRevision||r.equipmentCount>100000||
       r.completedAt>r.equipmentAt||r.equipmentAt>r.at)return false;
    return r.nativeExecuted||(!r.pickup.granted&&!r.before&&!r.after);
}
// Clocks in the prefix are offsets from the immutable source start. Packet
// sourceMs remains the original uint32 native tick, including wraparound.
inline bool ValidRow(const Row& r,uint32_t sourceStart,uint32_t generation){
    if(!generation||!ValidShape(r))return false;
    const auto source=r.kind==Kind::Tool?r.tool.source:r.pickup.source;
    const auto target=r.kind==Kind::Tool?r.tool.target:r.pickup.target;
    const uint32_t sourceAt=(r.kind==Kind::Tool?r.tool.sourceMs:r.pickup.sourceMs)-sourceStart;
    if(source.generation!=generation||target.generation!=generation||sourceAt>r.at)return false;
    if(r.kind==Kind::Tool)return r.at-sourceAt<=5000;
    return r.completedAt>=sourceAt&&r.completedAt-sourceAt<=5000;
}
inline unsigned EncodeRow(const Row& r,uint8_t* out,unsigned capacity){
    if(!out||capacity<PrefixBytes||!ValidShape(r))return 0;
    const auto size=r.kind==Kind::Tool?tool_wire::Encode(r.tool,out+PrefixBytes,capacity-PrefixBytes):pickup_wire::Encode(r.pickup,out+PrefixBytes,capacity-PrefixBytes);
    if(!size)return 0;std::memset(out,0,PrefixBytes);using pickup_wire::Put;
    Put(out,r.at,4);out[4]=uint8_t(r.kind);out[5]=r.nativeExecuted?1:0;Put(out+6,size,2);
    Put(out+8,r.initial,4);Put(out+12,r.before,4);Put(out+16,r.after,4);Put(out+20,r.completedAt,4);
    Put(out+24,r.equipmentRevision,4);Put(out+28,r.equipmentCount,4);Put(out+32,r.equipmentAt,4);return PrefixBytes+size;
}
inline bool DecodeRow(const uint8_t* bytes,unsigned size,Row& out){
    out={};using pickup_wire::Get;if(!bytes||size<PrefixBytes||size>MaxBytes||bytes[5]>1||Get(bytes+36,4)||size!=PrefixBytes+Get(bytes+6,2))return false;
    Row r;r.at=uint32_t(Get(bytes,4));r.kind=Kind(bytes[4]);r.nativeExecuted=bytes[5]!=0;r.initial=uint32_t(Get(bytes+8,4));
    r.before=uint32_t(Get(bytes+12,4));r.after=uint32_t(Get(bytes+16,4));r.completedAt=uint32_t(Get(bytes+20,4));
    r.equipmentRevision=uint32_t(Get(bytes+24,4));r.equipmentCount=uint32_t(Get(bytes+28,4));r.equipmentAt=uint32_t(Get(bytes+32,4));
    if(r.kind==Kind::Tool){if(!tool_wire::Decode(bytes+PrefixBytes,size-PrefixBytes,r.tool))return false;}
    else if(r.kind==Kind::Pickup){if(!pickup_wire::Decode(bytes+PrefixBytes,size-PrefixBytes,r.pickup))return false;}
    else return false;if(!ValidShape(r))return false;out=r;return true;
}
}
