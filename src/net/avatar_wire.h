#pragma once
#include "net/bone_pose.h"
#include "game/sight_points.h"
#include <algorithm>
namespace aimp::avatar {
// Observed presentation/state snapshot, NOT authority to inflict damage,
// execute interactions, grant inventory, or change a door.
struct Frame {bones::Frame bones;float root[3]={},yaw=0;uint32_t health=0,mode=0,posture=0;sight::Basis sight;};
constexpr uint32_t Format=2; // Explicitly incompatible with the old 32-byte metadata.
constexpr size_t MetaBytes=60,MaxBytes=MetaBytes+bones::MaxBytes;
constexpr size_t ChunkBytes=960,HeaderBytes=40,MaxPacket=HeaderBytes+ChunkBytes;
constexpr unsigned MaxChunks=unsigned((MaxBytes+ChunkBytes-1)/ChunkBytes);
static_assert(MaxChunks<=32 && MaxPacket<=1200);
constexpr uint8_t HelloType=4,ChunkType=5;
inline uint64_t Get64(const uint8_t* p){return uint64_t(bones::Get(p))|(uint64_t(bones::Get(p+4))<<32);}
inline void Put64(uint8_t* p,uint64_t n){bones::Put(p,uint32_t(n));bones::Put(p+4,uint32_t(n>>32));}
inline bool Newer(uint32_t a,uint32_t b){return a!=b && uint32_t(a-b)<0x80000000u;}
inline bool Valid(const Frame& f){
    for(float v:f.root)if(!std::isfinite(v)||std::fabs(v)>100000)return false;
    return std::isfinite(f.yaw)&&std::fabs(f.yaw)<10000 && f.health<=65535 && f.mode<=255 &&
        !(f.posture&~7u) && sight::Valid(f.sight) && f.bones.sequence && bones::Valid(f.bones);
}
inline size_t Encode(const Frame& f,uint8_t* out,size_t cap){
    if(!out || cap<MetaBytes || !Valid(f))return 0;
    auto n=bones::Encode(f.bones,out+MetaBytes,cap-MetaBytes);if(!n)return 0;
    for(unsigned i=0;i<3;++i)bones::PutFloat(out+i*4,f.root[i]);
    bones::PutFloat(out+12,f.yaw);bones::Put(out+16,f.health);bones::Put(out+20,f.mode);
    bones::Put(out+24,f.posture);bones::Put(out+28,0);bones::Put(out+32,f.sight.valid);
    const float points[]={f.sight.upper.x,f.sight.upper.y,f.sight.upper.z,f.sight.lower.x,f.sight.lower.y,f.sight.lower.z};
    for(unsigned i=0;i<6;++i)bones::PutFloat(out+36+i*4,points[i]);
    return MetaBytes+n;
}
inline bool Decode(const uint8_t* in,size_t size,Frame& out){
    if(!in||size<MetaBytes||bones::Get(in+28))return false;
    Frame f;if(!bones::Decode(in+MetaBytes,size-MetaBytes,f.bones))return false;
    for(unsigned i=0;i<3;++i)f.root[i]=bones::GetFloat(in+i*4);
    f.yaw=bones::GetFloat(in+12);f.health=bones::Get(in+16);f.mode=bones::Get(in+20);f.posture=bones::Get(in+24);
    f.sight.valid=bones::Get(in+32);
    f.sight.upper={bones::GetFloat(in+36),bones::GetFloat(in+40),bones::GetFloat(in+44)};
    f.sight.lower={bones::GetFloat(in+48),bones::GetFloat(in+52),bones::GetFloat(in+56)};
    if(!Valid(f))return false;out=f;return true;
}
inline void Header(uint8_t* p,uint8_t type){bones::Put(p,0x504D4941);p[4]=1;p[5]=0;p[6]=type;p[7]=0;}
inline bool HeaderValid(const uint8_t* p,size_t n,uint8_t type){return p&&n>=8&&bones::Get(p)==0x504D4941&&p[4]==1&&!p[5]&&p[6]==type&&!p[7];}
inline size_t Hello(uint64_t stream,uint32_t generation,uint8_t* out){
    if(!stream||!generation||!out)return 0;Header(out,HelloType);Put64(out+8,stream);
    bones::Put(out+16,generation);bones::Put(out+20,Format);return 24;
}
inline size_t Chunk(const uint8_t* frame,size_t total,uint64_t stream,uint32_t generation,
                    uint32_t sequence,unsigned index,uint8_t* out){
    if(!frame||!out||!stream||!generation||!sequence||total<MetaBytes+bones::HeaderBytes||total>MaxBytes)return 0;
    const unsigned count=unsigned((total+ChunkBytes-1)/ChunkBytes);if(index>=count)return 0;
    const size_t offset=index*ChunkBytes,n=std::min(ChunkBytes,total-offset);
    Header(out,ChunkType);Put64(out+8,stream);bones::Put(out+16,generation);bones::Put(out+20,sequence);
    bones::Put(out+24,uint32_t(total));bones::Put(out+28,index);bones::Put(out+32,count);bones::Put(out+36,uint32_t(n));
    memcpy(out+HeaderBytes,frame+offset,n);return HeaderBytes+n;
}
enum class Result {Rejected,Partial,Duplicate,Complete};
class Receiver {
public:
    uint64_t stream=0;uint32_t generation=0,completedAt=0;Frame latest;bool hasFrame=false;
    bool Announce(const uint8_t* p,size_t n){
        if(n!=24||!HeaderValid(p,n,HelloType)||bones::Get(p+20)!=Format)return false;
        const auto s=Get64(p+8);const auto g=bones::Get(p+16);if(!s||!g)return false;
        if(s==stream){if(g==generation)return true;if(!Newer(g,generation))return false;}
        Reset();stream=s;generation=g;return true;
    }
    void Reset(){stream=0;generation=0;hasFrame=false;completedAt=0;pending_=false;seen_=0;high_=0;}
    Result Accept(const uint8_t* p,size_t n,uint32_t now){
        if(!HeaderValid(p,n,ChunkType)||n<HeaderBytes||!stream||Get64(p+8)!=stream||bones::Get(p+16)!=generation)return Result::Rejected;
        const auto seq=bones::Get(p+20),total=bones::Get(p+24),index=bones::Get(p+28),count=bones::Get(p+32),size=bones::Get(p+36);
        if(!seq||total<MetaBytes+bones::HeaderBytes||total>MaxBytes||!count||count>MaxChunks||
           count!=(total+ChunkBytes-1)/ChunkBytes||index>=count||size!=std::min(ChunkBytes,size_t(total)-index*ChunkBytes)||
           n!=HeaderBytes+size)return Result::Rejected;
        if(high_ && !Newer(seq,high_) && seq!=high_)return Result::Rejected;
        if(pending_ && now-start_>250){pending_=false;seen_=0;}
        // Once consumed/expired/poisoned, the same sequence cannot restart or
        // refresh freshness. Only a strictly newer snapshot is useful.
        if(seq==high_ && !pending_)return Result::Rejected;
        if(!pending_||seq!=high_){pending_=true;high_=seq;seen_=0;start_=now;total_=total;count_=count;}
        if(total!=total_||count!=count_){pending_=false;return Result::Rejected;}
        const auto bit=1u<<index;auto destination=bytes_+index*ChunkBytes;
        if(seen_&bit){if(memcmp(destination,p+HeaderBytes,size)){pending_=false;return Result::Rejected;}return Result::Duplicate;}
        memcpy(destination,p+HeaderBytes,size);seen_|=bit;
        if(seen_!=((1u<<count)-1))return Result::Partial;
        pending_=false;Frame decoded;
        if(!Decode(bytes_,total,decoded)||decoded.bones.sequence!=seq)return Result::Rejected;
        latest=decoded;hasFrame=true;completedAt=now;return Result::Complete;
    }
    bool Fresh(uint32_t now)const{return hasFrame && now-completedAt<=250;}
private:
    uint8_t bytes_[MaxBytes]={};bool pending_=false;
    uint32_t high_=0,start_=0,seen_=0,total_=0,count_=0;
};
// Single-machine test uses the very same framing and reassembler as Steam.
// Reverse order intentionally exercises out-of-order completion; no traffic.
inline bool Loopback(const Frame& source,Frame& received){
    uint8_t bytes[MaxBytes],packet[MaxPacket];const auto n=Encode(source,bytes,sizeof(bytes));if(!n)return false;
    Receiver receiver;const auto hello=Hello(1,1,packet);if(!receiver.Announce(packet,hello))return false;
    const auto count=unsigned((n+ChunkBytes-1)/ChunkBytes);
    for(unsigned i=count;i>0;--i){const auto size=Chunk(bytes,n,1,1,source.bones.sequence,i-1,packet);
        const auto result=receiver.Accept(packet,size,1);
        if(result!=(i==1?Result::Complete:Result::Partial))return false;}
    received=receiver.latest;return receiver.Fresh(1);
}
}
