#pragma once
#include <cstdint>
#include <cstring>

// SPC1: downed players (game/spectate.h, [net] spectate), reliable, both directions, on change, every
// 500 ms while anyone is down and every 5 s otherwise (the host downs nobody before it heard the client's). The host's notice says who is down (serial per player); each side reports
// its own player's phase and the last serial it came back from. Version 2: the host says when a downed player may stand up
// (the partner used a save station), the client which station its own player used last (a serial and the station's instance).
namespace aimp::spectate_wire {
constexpr uint32_t Magic=0x31435053;   // "SPC1"
constexpr uint8_t Version=2;
constexpr unsigned Bytes=48;
constexpr uint8_t HostDown=1,ClientDown=2,HostPaired=4,ClientPaired=8,HostShield=16,ClientShield=32,HostReleased=64,ClientReleased=128,AllFlags=255;
struct Notice {
    bool host=false;                   // sender's role
    uint8_t flags=0;                   // host's decision; 0 from a client
    uint8_t phase=0;                   // the sender's own player (spectate_policy.h Phase)
    uint64_t stream=0;uint32_t sequence=0;
    uint32_t serial[2]{};              // host's down serials: its own player, the client's
    uint32_t done=0;                   // last serial the sender's own player came back from
    uint32_t ms=0;
    uint32_t station=0,stationParent=0;   // client: its uses of a save station, and the last one's instance hash
    uint32_t gameOver=0;                  // client: the level's own game overs its script asked for (an innocent its player killed). Sent for 3 s only: a host
                                          // before 0.10.28 wants zeros there and refuses such a notice
};
inline void Put(uint8_t* p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
inline uint64_t Get(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
inline bool Valid(const Notice& n){
    if(!n.stream||!n.sequence||n.phase>3||(n.station&&!n.stationParent)||(n.host&&(n.station||n.gameOver)))return false;
    if(!n.host)return !n.flags&&!n.serial[0]&&!n.serial[1];
    if((n.flags&(HostDown|ClientDown))==(HostDown|ClientDown))return false;   // the second one is a death
    if((n.flags&HostReleased&&!(n.flags&HostDown))||(n.flags&ClientReleased&&!(n.flags&ClientDown)))return false;
    return (!(n.flags&HostDown)||n.serial[0])&&(!(n.flags&ClientDown)||n.serial[1]);
}
inline unsigned Encode(const Notice& n,uint8_t* out,unsigned capacity){
    if(!out||capacity<Bytes||!Valid(n))return 0;
    std::memset(out,0,Bytes);
    Put(out,Magic,4);out[4]=Version;out[5]=n.host?1:0;out[6]=n.flags;out[7]=n.phase;
    Put(out+8,n.stream,8);Put(out+16,n.sequence,4);Put(out+20,n.serial[0],4);Put(out+24,n.serial[1],4);
    Put(out+28,n.done,4);Put(out+32,n.ms,4);Put(out+36,n.station,4);Put(out+40,n.stationParent,4);Put(out+44,n.gameOver,4);return Bytes;
}
inline bool Decode(const uint8_t* in,unsigned size,Notice& out){
    out={};
    if(!in||size!=Bytes||Get(in,4)!=Magic||in[4]!=Version||in[5]>1)return false;
    Notice n;n.host=in[5]!=0;n.flags=in[6];n.phase=in[7];n.stream=Get(in+8,8);n.sequence=uint32_t(Get(in+16,4));
    n.serial[0]=uint32_t(Get(in+20,4));n.serial[1]=uint32_t(Get(in+24,4));n.done=uint32_t(Get(in+28,4));n.ms=uint32_t(Get(in+32,4));n.station=uint32_t(Get(in+36,4));n.stationParent=uint32_t(Get(in+40,4));n.gameOver=uint32_t(Get(in+44,4));
    if(!Valid(n))return false;
    out=n;return true;
}
// One peer stream at a time, strictly increasing sequence.
struct Receiver {
    uint64_t stream=0;uint32_t high=0;
    bool Admit(const Notice& n){
        if(n.stream!=stream){stream=n.stream;high=0;}
        if(high&&int32_t(n.sequence-high)<=0)return false;
        high=n.sequence;return true;
    }
};
}