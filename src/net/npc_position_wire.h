#pragma once
#include "game/entity_path.h"
#include "game/npc_kind.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aimp::npc_position {
// This codec transports authored identity and measurements, never native addresses.
// The caller authenticates the Steam peer and agrees both load generations first.
inline constexpr std::array<uint8_t,32> Manifest={
    0x42,0xfd,0x34,0xd7,0xfa,0xf7,0xea,0x9a,0x22,0xb9,0x61,0xd7,0xc6,0xa0,0xc1,0x27,
    0x00,0xfa,0x90,0x32,0x7c,0xa1,0xf7,0x96,0xf4,0x45,0xcc,0x95,0x8e,0xcb,0xdd,0x3a};
inline constexpr uint32_t ReadyMagic=0x3151524E,AckMagic=0x3141524E,
    StateMagic=0x3153504E,FeedbackMagic=0x3146504E;
// Lifecycle support is mandatory at admission; measured state bytes stay v2.
inline constexpr uint8_t WireVersion=2,HandshakeVersion=3;
inline constexpr size_t HandshakeBytes=72,HeaderBytes=112,
    MaxBytes=HeaderBytes+4*entity_path::Path::Capacity;
inline constexpr uint32_t FreshMs=500;
inline constexpr float CoordinateLimit=100000.0f;
inline constexpr float YawLimit=3.141592654f;
static_assert(MaxBytes<=1200);
struct Epoch {
    uint64_t hostNonce=0,clientNonce=0;
    uint32_t hostGeneration=0,clientGeneration=0;
    bool operator==(const Epoch&) const=default;
    bool Valid()const{return hostNonce&&clientNonce&&hostGeneration&&clientGeneration;}
};
struct Handshake {uint64_t challenge=0;Epoch epoch{};};
struct State {
    Epoch epoch{};uint32_t sequence=0,incarnation=0;entity_path::Path path{};
    float root[3]{},physics[3]{},yaw=0;uint32_t health=0,sampleTimeMs=0;bool paired=false,yawValid=false;
    // The body's native visibility (Character+2D9, setter 38B100): the Alien hides
    // its body during backstage travel. Byte 109 (reserved 0 ).
    bool hidden=false;
};
inline void Put(uint8_t* p,uint64_t n,unsigned bytes){for(unsigned i=0;i<bytes;++i)p[i]=uint8_t(n>>(8*i));}
inline uint64_t Get(const uint8_t* p,unsigned bytes){uint64_t n=0;for(unsigned i=0;i<bytes;++i)n|=uint64_t(p[i])<<(8*i);return n;}
inline void PutFloat(uint8_t* p,float f){static_assert(sizeof(float)==4);uint32_t n;std::memcpy(&n,&f,4);Put(p,n,4);}
inline float GetFloat(const uint8_t* p){const uint32_t n=uint32_t(Get(p,4));float f;std::memcpy(&f,&n,4);return f;}
inline bool ValidPath(const entity_path::Path& p){
    if(p.count<2||p.count>p.Capacity||p.ids[0]!=0x4AF05BFE)return false;
    for(unsigned i=0;i<p.count;++i)if(!p.ids[i])return false;return true;
}
inline bool SamePath(const entity_path::Path& a,const entity_path::Path& b){
    if(!ValidPath(a)||!ValidPath(b)||a.count!=b.count)return false;
    for(unsigned i=0;i<a.count;++i)if(a.ids[i]!=b.ids[i])return false;return true;
}
inline bool Newer(uint32_t a,uint32_t b){const uint32_t d=a-b;return d&&d<0x80000000u;}
inline bool ValidVector(const float p[3]){
    if(!p)return false;for(unsigned i=0;i<3;++i)if(!std::isfinite(p[i])||std::abs(p[i])>CoordinateLimit)return false;return true;
}
inline bool Valid(const State& s){
    return s.epoch.Valid()&&s.incarnation&&ValidPath(s.path)&&ValidVector(s.root)&&ValidVector(s.physics)&&
        std::isfinite(s.yaw)&&(s.yawValid?std::abs(s.yaw)<=YawLimit:s.yaw==0&&!std::signbit(s.yaw))&&s.health<=65535;
}
inline void PutEpoch(uint8_t* p,const Epoch& e){Put(p,e.hostNonce,8);Put(p+8,e.clientNonce,8);Put(p+16,e.hostGeneration,4);Put(p+20,e.clientGeneration,4);}
inline Epoch GetEpoch(const uint8_t* p){return {Get(p,8),Get(p+8,8),uint32_t(Get(p+16,4)),uint32_t(Get(p+20,4))};}
inline bool HashMatches(const uint8_t* p){for(unsigned i=0;i<Manifest.size();++i)if(p[i]!=Manifest[i])return false;return true;}
inline bool ValidHandshake(bool ack,const Handshake& h){
    return h.challenge&&(ack?h.epoch.Valid():!h.epoch.hostNonce&&!h.epoch.hostGeneration&&h.epoch.clientNonce&&h.epoch.clientGeneration);
}
inline size_t EncodeHandshake(bool ack,const Handshake& h,uint8_t* out,size_t capacity){
    if(!out||capacity<HandshakeBytes||!ValidHandshake(ack,h))return 0;
    std::memset(out,0,HandshakeBytes);Put(out,ack?AckMagic:ReadyMagic,4);out[4]=HandshakeVersion;
    Put(out+8,h.challenge,8);PutEpoch(out+16,h.epoch);
    std::memcpy(out+40,Manifest.data(),Manifest.size());return HandshakeBytes;
}
inline bool DecodeHandshake(bool ack,const uint8_t* in,size_t n,Handshake& out){
    out={};if(!in||n!=HandshakeBytes||Get(in,4)!=(ack?AckMagic:ReadyMagic)||in[4]!=HandshakeVersion||in[5]||in[6]||in[7]||!HashMatches(in+40))return false;
    Handshake h{Get(in+8,8),GetEpoch(in+16)};if(!ValidHandshake(ack,h))return false;out=h;return true;
}
inline size_t Encode(bool feedback,const State& s,uint8_t* out,size_t capacity){
    if(!out||!Valid(s))return 0;const size_t n=HeaderBytes+4*s.path.count;if(capacity<n)return 0;
    std::memset(out,0,n);Put(out,feedback?FeedbackMagic:StateMagic,4);out[4]=WireVersion;out[5]=uint8_t(s.path.count);out[6]=s.paired?1:0;
    PutEpoch(out+8,s.epoch);Put(out+32,s.sequence,4);Put(out+36,s.incarnation,4);std::memcpy(out+40,Manifest.data(),Manifest.size());
    for(unsigned i=0;i<3;++i){PutFloat(out+72+4*i,s.root[i]);PutFloat(out+84+4*i,s.physics[i]);}
    PutFloat(out+96,s.yaw);Put(out+100,s.health,4);
    Put(out+104,s.sampleTimeMs,4);out[108]=s.yawValid?1:0;out[109]=s.hidden?1:0;
    for(unsigned i=0;i<s.path.count;++i)Put(out+HeaderBytes+4*i,s.path.ids[i],4);return n;
}
inline bool Decode(bool feedback,const uint8_t* in,size_t n,State& out){
    out={};if(!in||n<HeaderBytes||n>MaxBytes||Get(in,4)!=(feedback?FeedbackMagic:StateMagic)||in[4]!=WireVersion||in[6]>1||in[7]||
        in[108]>1||in[109]>1||in[110]||in[111]||
        in[5]>entity_path::Path::Capacity||n!=HeaderBytes+4*size_t(in[5])||!HashMatches(in+40))return false;
    State s;s.epoch=GetEpoch(in+8);s.sequence=uint32_t(Get(in+32,4));s.incarnation=uint32_t(Get(in+36,4));s.path.count=in[5];s.paired=in[6]!=0;
    for(unsigned i=0;i<3;++i){s.root[i]=GetFloat(in+72+4*i);s.physics[i]=GetFloat(in+84+4*i);}
    s.yaw=GetFloat(in+96);s.health=uint32_t(Get(in+100,4));
    s.sampleTimeMs=uint32_t(Get(in+104,4));s.yawValid=in[108]!=0;s.hidden=in[109]!=0;
    for(unsigned i=0;i<s.path.count;++i)s.path.ids[i]=uint32_t(Get(in+HeaderBytes+4*i,4));
    if(!Valid(s))return false;out=s;return true;
}
class Receiver {
    struct Entry {State state{};uint32_t receivedAt=0;};
    std::array<Entry,32> entries_{};unsigned count_=0;uint64_t sender_=0;Epoch epoch_{};
    uint32_t lastReceipt_=0;bool haveReceipt_=false;
public:
    static constexpr unsigned Capacity=32;
    static constexpr uint32_t RetireMs=60000;
    void Clear(){entries_={};count_=0;sender_=0;epoch_={};lastReceipt_=0;haveReceipt_=false;}
    bool Begin(uint64_t authenticatedSender,const Epoch& epoch){Clear();if(!authenticatedSender||!epoch.Valid())return false;sender_=authenticatedSender;epoch_=epoch;return true;}
    bool Accept(uint64_t sender,const State& s,uint32_t localReceivedAt){
        if(!sender_||sender!=sender_||!Valid(s)||!(s.epoch==epoch_)||
            (haveReceipt_&&uint32_t(localReceivedAt-lastReceipt_)>=0x80000000u))return false;
        unsigned slot=0;for(;slot<count_;++slot)if(SamePath(entries_[slot].state.path,s.path))break;
        if(slot<count_){const auto& old=entries_[slot].state;
            if(s.incarnation<old.incarnation||(s.incarnation==old.incarnation&&(!Newer(s.sequence,old.sequence)||
                uint32_t(s.sampleTimeMs-old.sampleTimeMs)>=0x80000000u)))return false;
        }else if(count_==entries_.size()){
            // A long level streams more characters than there are entries: the one silent for longest makes room, once it has been
            // silent for so long that nothing of it can still be under way. Until 0.10.15 the 33rd character was never heard.
            slot=0;for(unsigned i=1;i<count_;++i)if(uint32_t(localReceivedAt-entries_[i].receivedAt)>uint32_t(localReceivedAt-entries_[slot].receivedAt))slot=i;
            if(uint32_t(localReceivedAt-entries_[slot].receivedAt)<RetireMs)return false;
        }
        // Retain expired entries as tombstones: delayed older incarnations must
        // never become current merely because their measurements timed out.
        entries_[slot]={s,localReceivedAt};if(slot==count_)++count_;
        lastReceipt_=localReceivedAt;haveReceipt_=true;return true;
    }
    bool Read(const entity_path::Path& path,uint32_t now,State& out,uint32_t* receivedAt=nullptr)const{
        out={};if(receivedAt)*receivedAt=0;if(!sender_||!ValidPath(path))return false;
        for(unsigned i=0;i<count_;++i){const auto& e=entries_[i];if(SamePath(e.state.path,path)){
            if(uint32_t(now-e.receivedAt)>=FreshMs)return false;out=e.state;if(receivedAt)*receivedAt=e.receivedAt;return true;
        }}return false;
    }
};
// Host -> client NPC roster, reliable, on change and every RosterPeriodMs.
// Every NPC the authority streams, by script pair (the shared identity), with
// its native incarnation (host numeric id) and species. A client binds local
// actors of the same pair, releases its load lease on local actors the host
// does not stream, and counts host actors it does not (yet) have. No pointers.
inline constexpr uint32_t RosterMagic=0x3152504E;
inline constexpr uint8_t RosterVersion=1;
inline constexpr unsigned RosterMaxEntries=18;
inline constexpr size_t RosterHeaderBytes=72,RosterEntryBytes=16,RosterMaxBytes=RosterHeaderBytes+RosterEntryBytes*RosterMaxEntries;
inline constexpr uint32_t RosterPeriodMs=1000;
static_assert(RosterMaxBytes<=1200);
struct RosterEntry {
    uint32_t leaf=0,parent=0,incarnation=0,kind=0;
    bool operator==(const RosterEntry&) const=default;
    bool SamePair(uint32_t l,uint32_t p)const{return leaf==l&&parent==p;}
};
struct Roster {
    Epoch epoch{};uint32_t revision=0;unsigned count=0;std::array<RosterEntry,RosterMaxEntries> entries{};
    int Find(uint32_t leaf,uint32_t parent)const{for(unsigned i=0;i<count&&i<RosterMaxEntries;++i)if(entries[i].SamePair(leaf,parent))return int(i);return -1;}
    bool SameEntries(const Roster& o)const{if(count!=o.count)return false;for(unsigned i=0;i<count;++i)if(!(entries[i]==o.entries[i]))return false;return true;}
};
inline bool ValidRoster(const Roster& r){
    if(!r.epoch.Valid()||!r.revision||r.count>RosterMaxEntries)return false;
    for(unsigned i=0;i<r.count;++i){const auto& e=r.entries[i];
        if(!e.leaf||!e.parent||!e.incarnation||!npc_kind::Generic(e.kind))return false;
        for(unsigned k=0;k<i;++k)if(r.entries[k].SamePair(e.leaf,e.parent))return false;
    }
    return true;
}
inline size_t EncodeRoster(const Roster& r,uint8_t* out,size_t capacity){
    if(!out||!ValidRoster(r))return 0;const size_t n=RosterHeaderBytes+RosterEntryBytes*r.count;if(capacity<n)return 0;
    std::memset(out,0,n);Put(out,RosterMagic,4);out[4]=RosterVersion;out[5]=uint8_t(r.count);
    PutEpoch(out+8,r.epoch);Put(out+32,r.revision,4);std::memcpy(out+40,Manifest.data(),Manifest.size());
    for(unsigned i=0;i<r.count;++i){auto* p=out+RosterHeaderBytes+RosterEntryBytes*i;const auto& e=r.entries[i];
        Put(p,e.leaf,4);Put(p+4,e.parent,4);Put(p+8,e.incarnation,4);p[12]=uint8_t(e.kind);}
    return n;
}
inline bool DecodeRoster(const uint8_t* in,size_t n,Roster& out){
    out={};if(!in||n<RosterHeaderBytes||Get(in,4)!=RosterMagic||in[4]!=RosterVersion||in[5]>RosterMaxEntries||in[6]||in[7]||
        n!=RosterHeaderBytes+RosterEntryBytes*size_t(in[5])||Get(in+36,4)||!HashMatches(in+40))return false;
    Roster r;r.epoch=GetEpoch(in+8);r.revision=uint32_t(Get(in+32,4));r.count=in[5];
    for(unsigned i=0;i<r.count;++i){const auto* p=in+RosterHeaderBytes+RosterEntryBytes*i;
        if(p[13]||p[14]||p[15])return false;
        r.entries[i]={uint32_t(Get(p,4)),uint32_t(Get(p+4,4)),uint32_t(Get(p+8,4)),p[12]};}
    if(!ValidRoster(r))return false;out=r;return true;
}
struct Drift {float horizontal=0,vertical=0,distance=0,rootPhysicsError=0;};
inline float Distance(const float a[3],const float b[3]){const float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return std::sqrt(x*x+y*y+z*z);}
inline bool Measure(const State& remote,const float localRoot[3],const float localPhysics[3],Drift& out){
    out={};if(!Valid(remote)||!ValidVector(localRoot)||!ValidVector(localPhysics))return false;
    const float x=remote.root[0]-localRoot[0],z=remote.root[2]-localRoot[2];
    out.horizontal=std::sqrt(x*x+z*z);out.vertical=std::abs(remote.root[1]-localRoot[1]);out.distance=Distance(remote.root,localRoot);
    const float a=Distance(localRoot,localPhysics),b=Distance(remote.root,remote.physics);out.rootPhysicsError=a>b?a:b;return true;
}
}
