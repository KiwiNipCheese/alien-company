#pragma once
#include <cstdint>
#include <cstring>
namespace aimp::gameplay_admission {
constexpr uint32_t Magic=0x31504D47; // GMP1, independent of gameplay payloads.
constexpr unsigned Bytes=48;
enum class Kind:uint8_t {Ready=1,Commit=2,Ack=3,Active=4};
struct Key {
    uint64_t host=0,hostNonce=0,clientNonce=0;
    uint32_t sequence=0,generation=0;
    bool operator==(const Key&)const=default;
    bool Valid()const{return host&&hostNonce&&clientNonce&&sequence&&generation;}
};
struct Packet {Kind kind=Kind::Ready;Key key{};uint64_t playerEpoch=0;};
inline void Put(uint8_t* p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
inline uint64_t Get(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
inline bool Valid(const Packet& p){return p.key.Valid()&&p.playerEpoch&&p.kind>=Kind::Ready&&p.kind<=Kind::Active;}
inline bool Encode(const Packet& p,uint8_t* out,unsigned size){
    if(!out||size<Bytes||!Valid(p))return false;std::memset(out,0,Bytes);
    Put(out,Magic,4);out[4]=1;out[5]=uint8_t(p.kind);
    Put(out+8,p.key.hostNonce,8);Put(out+16,p.key.clientNonce,8);Put(out+24,p.key.sequence,4);
    Put(out+28,p.key.generation,4);Put(out+32,p.key.host,8);Put(out+40,p.playerEpoch,8);return true;
}
inline bool Decode(const uint8_t* in,unsigned size,Packet& out){
    out={};if(!in||size!=Bytes||Get(in,4)!=Magic||in[4]!=1||in[6]||in[7])return false;
    Packet p;p.kind=Kind(in[5]);p.key={Get(in+32,8),Get(in+8,8),Get(in+16,8),uint32_t(Get(in+24,4)),uint32_t(Get(in+28,4))};
    p.playerEpoch=Get(in+40,8);if(!Valid(p))return false;out=p;return true;
}
inline bool SameLoad(const Key& a,const Key& b){return a.host==b.host&&a.hostNonce==b.hostNonce&&a.clientNonce==b.clientNonce&&a.sequence==b.sequence;}
}
