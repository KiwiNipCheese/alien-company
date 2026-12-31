#pragma once
#include "net/pickup_wire.h"
#include "game/tool_catalog.h"
namespace aimp::tool_wire {
using LoadKey=pickup_wire::LoadKey;using Epoch=pickup_wire::Epoch;
using pickup_wire::Get;using pickup_wire::Put;
constexpr uint32_t Magic=0x314C4F54;constexpr unsigned Header=80,MaxBytes=Header+4*entity_path::Path::Capacity;
enum class Kind:uint8_t {Request=1,Commit=2,Ack=3,Reject=4};
// Why the host gives a won hack back (byte 74 of a Reject). A win is kept and tried again before that (tool_channel.cpp).
enum class Refusal:uint8_t {None=0,NoTime=1,TwinFault=2,Count=3};
inline const char* RefusalName(Refusal r){switch(r){case Refusal::None:return "no reason given";case Refusal::NoTime:return "the host could not apply it in time";case Refusal::TwinFault:return "twin fault";case Refusal::Count:break;}return "?";}
struct Packet {Kind kind=Kind::Request;Refusal refusal=Refusal::None;LoadKey load;Epoch source,target;uint64_t transaction=0;
    uint32_t sourceMs=0;uint16_t age=0;entity_path::Path path;};
inline bool Same(const Packet& a,const Packet& b){return a.load==b.load&&a.source==b.source&&a.target==b.target&&
    a.transaction==b.transaction&&a.sourceMs==b.sourceMs&&a.path.count==b.path.count&&a.path.ids==b.path.ids;}
inline bool Valid(const Packet& p){return unsigned(p.kind)>=1&&unsigned(p.kind)<=4&&p.load.Valid()&&p.source.Valid()&&
    p.target.Valid()&&p.transaction&&tool_catalog::Index(p.path,tool_catalog::Node::MechanismLock)>=0;}
inline unsigned Encode(const Packet& p,uint8_t* out,unsigned capacity){const unsigned n=Header+4*p.path.count;
    if(!out||capacity<n||!Valid(p))return 0;std::memset(out,0,n);Put(out,Magic,4);out[4]=1;out[5]=uint8_t(p.kind);out[6]=uint8_t(p.path.count);
    Put(out+8,p.load.host,8);Put(out+16,p.load.hostNonce,8);Put(out+24,p.load.clientNonce,8);Put(out+32,p.load.sequence,4);
    Put(out+36,p.source.session,8);Put(out+44,p.source.generation,4);Put(out+48,p.target.session,8);Put(out+56,p.target.generation,4);
    Put(out+60,p.transaction,8);Put(out+68,p.sourceMs,4);Put(out+72,p.age,2);out[74]=uint8_t(p.refusal);
    for(unsigned i=0;i<p.path.count;++i)Put(out+Header+i*4,p.path.ids[i],4);return n;}
inline bool Decode(const uint8_t* b,unsigned n,Packet& p){p={};if(!b||n<Header||Get(b,4)!=Magic||b[4]!=1||b[7]||
    b[74]>=uint8_t(Refusal::Count)||(b[74]&&b[5]!=uint8_t(Kind::Reject))||Get(b+75,5)||b[6]>entity_path::Path::Capacity||n!=Header+4*b[6])return false;
    p.kind=Kind(b[5]);p.refusal=Refusal(b[74]);p.path.count=b[6];p.load={Get(b+8,8),Get(b+16,8),Get(b+24,8),uint32_t(Get(b+32,4))};
    p.source={Get(b+36,8),uint32_t(Get(b+44,4))};p.target={Get(b+48,8),uint32_t(Get(b+56,4))};
    p.transaction=Get(b+60,8);p.sourceMs=uint32_t(Get(b+68,4));p.age=uint16_t(Get(b+72,2));
    for(unsigned i=0;i<p.path.count;++i)p.path.ids[i]=uint32_t(Get(b+Header+4*i,4));return Valid(p);}
}
