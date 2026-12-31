#pragma once
#include "game/entity_path.h"
#include <cstdint>
#include <cstring>
namespace aimp::pickup_wire {
constexpr uint32_t Magic=0x31504B50;
constexpr unsigned Header=100,MaxBytes=Header+4*entity_path::Path::Capacity;
struct LoadKey {
    uint64_t host=0,hostNonce=0,clientNonce=0;uint32_t sequence=0;
    bool Valid()const{return host&&hostNonce&&clientNonce&&sequence;}
    bool operator==(const LoadKey& k)const{return host==k.host&&hostNonce==k.hostNonce&&clientNonce==k.clientNonce&&sequence==k.sequence;}
};
struct Epoch {uint64_t session=0;uint32_t generation=0;bool Valid()const{return session&&generation;}
    bool operator==(const Epoch& e)const{return session==e.session&&generation==e.generation;}};
enum class Kind:uint8_t {Request=1,Permit=2,Deny=3,Result=4,Ack=5};
struct Packet {
    Kind kind=Kind::Request;LoadKey load;Epoch source,target;uint64_t transaction=0;
    uint32_t sourceMs=0,itemKey=0,requested=0,granted=0,remaining=0;uint16_t age=0;
    entity_path::Path path;
};
inline uint64_t Get(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
inline void Put(uint8_t* p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
inline bool SameRequest(const Packet& a,const Packet& b){return a.transaction==b.transaction&&a.load==b.load&&
    a.source==b.source&&a.target==b.target&&a.sourceMs==b.sourceMs&&a.itemKey==b.itemKey&&
    a.requested==b.requested&&a.path.count==b.path.count&&a.path.ids==b.path.ids;}
inline bool Valid(const Packet& p){
    if(unsigned(p.kind)<1||unsigned(p.kind)>5||!p.load.Valid()||!p.source.Valid()||!p.target.Valid()||
       !p.transaction||!p.itemKey||!p.requested||p.requested>32767||p.granted>p.requested||
       p.remaining>p.requested||p.path.count<2||p.path.count>entity_path::Path::Capacity||p.path.ids[0]!=0x4AF05BFE)return false;
    if(p.kind==Kind::Result||p.kind==Kind::Ack){if(p.granted+p.remaining!=p.requested)return false;}
    else if(p.granted||p.remaining)return false;
    for(unsigned i=0;i<p.path.count;++i)if(!p.path.ids[i])return false;
    for(unsigned i=p.path.count;i<entity_path::Path::Capacity;++i)if(p.path.ids[i])return false;
    return true;
}
inline unsigned Encode(const Packet& p,uint8_t* out,unsigned capacity){
    const auto n=Header+4*p.path.count;if(!out||capacity<n||!Valid(p))return 0;std::memset(out,0,n);
    Put(out,Magic,4);out[4]=1;out[5]=uint8_t(p.kind);out[6]=uint8_t(p.path.count);
    Put(out+8,p.load.host,8);Put(out+16,p.load.hostNonce,8);Put(out+24,p.load.clientNonce,8);Put(out+32,p.load.sequence,4);
    Put(out+36,p.source.session,8);Put(out+44,p.source.generation,4);Put(out+48,p.target.session,8);Put(out+56,p.target.generation,4);
    Put(out+60,p.transaction,8);Put(out+68,p.sourceMs,4);Put(out+72,p.age,2);Put(out+76,p.itemKey,4);
    Put(out+80,p.requested,4);Put(out+84,p.granted,4);Put(out+88,p.remaining,4);
    for(unsigned i=0;i<p.path.count;++i)Put(out+Header+4*i,p.path.ids[i],4);return n;
}
inline bool Decode(const uint8_t* b,unsigned n,Packet& p){
    p={};if(!b||n<Header||Get(b,4)!=Magic||b[4]!=1||b[7]||Get(b+74,2)||Get(b+92,8)||
       !b[6]||b[6]>entity_path::Path::Capacity||n!=Header+4*b[6])return false;
    p.kind=Kind(b[5]);p.path.count=b[6];p.load={Get(b+8,8),Get(b+16,8),Get(b+24,8),uint32_t(Get(b+32,4))};
    p.source={Get(b+36,8),uint32_t(Get(b+44,4))};p.target={Get(b+48,8),uint32_t(Get(b+56,4))};
    p.transaction=Get(b+60,8);p.sourceMs=uint32_t(Get(b+68,4));p.age=uint16_t(Get(b+72,2));
    p.itemKey=uint32_t(Get(b+76,4));p.requested=uint32_t(Get(b+80,4));p.granted=uint32_t(Get(b+84,4));p.remaining=uint32_t(Get(b+88,4));
    for(unsigned i=0;i<p.path.count;++i)p.path.ids[i]=uint32_t(Get(b+Header+4*i,4));return Valid(p);
}
}
