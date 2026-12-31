#pragma once
#include "net/avatar_wire.h"
#include "net/crc32.h"
#include <array>
namespace aimp::npc_snapshot {
// Portable observed state. Receiving this is NOT permission to run callbacks,
// write health, transfer native request handles or replace engine objects.
struct Binding {
    uint64_t session=0,load=0,object=0,templateKey=0,rigKey=0;
    uint32_t incarnation=0;std::array<uint8_t,32> manifest{};
    bool operator==(const Binding&) const noexcept=default;
    bool Valid()const{bool hash=false;for(auto v:manifest)hash|=v!=0;
        return session&&load&&object&&templateKey&&rigKey&&incarnation&&hash;}
};
enum class Activity:uint32_t {Unknown,Idle,Locomotion,Attack,Interaction,Traversal,Dead};
struct Action {
    uint64_t revision=0,target=0;uint32_t targetIncarnation=0,phase=0,elapsedMs=0;
    Activity kind=Activity::Unknown;
    bool SameTransition(const Action& b)const{return revision==b.revision&&target==b.target&&
        targetIncarnation==b.targetIncarnation&&phase==b.phase&&kind==b.kind;}
};
struct Frame {
    Binding binding;uint64_t hostTick=0;avatar::Frame presentation;
    float velocity[3]={};uint32_t maxHealth=0;Action action;
};
constexpr size_t MetaBytes=152,MaxBytes=MetaBytes+avatar::MaxBytes;
constexpr size_t ChunkBytes=960,HeaderBytes=92,MaxPacket=HeaderBytes+ChunkBytes;
constexpr unsigned MaxChunks=unsigned((MaxBytes+ChunkBytes-1)/ChunkBytes);
static_assert(MaxChunks<32 && MaxPacket<=1200);
inline bool Valid(const Frame& f){
    if(!f.binding.Valid()||!avatar::Valid(f.presentation)||!f.maxHealth||f.maxHealth>65535||
       f.presentation.health>f.maxHealth||uint32_t(f.action.kind)>uint32_t(Activity::Dead)||
       f.action.phase>65535||f.action.elapsedMs>3600000||
       bool(f.action.target)!=bool(f.action.targetIncarnation))return false;
    for(auto v:f.velocity)if(!std::isfinite(v)||std::fabs(v)>1000)return false;
    if(f.action.kind==Activity::Unknown){if(f.action.revision||f.action.target||f.action.phase||f.action.elapsedMs)return false;}
    else if(!f.action.revision)return false;
    return (f.action.kind!=Activity::Dead || f.presentation.health==0);
}
inline size_t Encode(const Frame& f,uint8_t* out,size_t cap){
    if(!out||cap<MetaBytes||!Valid(f))return 0;
    auto n=avatar::Encode(f.presentation,out+MetaBytes,cap-MetaBytes);if(!n)return 0;
    memset(out,0,MetaBytes);bones::Put(out,0x3150434E);bones::Put(out+4,1);
    const auto& b=f.binding;
    avatar::Put64(out+8,b.session);avatar::Put64(out+16,b.load);avatar::Put64(out+24,b.object);
    bones::Put(out+32,b.incarnation);bones::Put(out+36,f.presentation.bones.sequence);avatar::Put64(out+40,f.hostTick);
    memcpy(out+48,b.manifest.data(),32);avatar::Put64(out+80,b.templateKey);avatar::Put64(out+88,b.rigKey);
    for(unsigned i=0;i<3;++i)bones::PutFloat(out+96+i*4,f.velocity[i]);bones::Put(out+108,f.maxHealth);
    avatar::Put64(out+112,f.action.revision);avatar::Put64(out+120,f.action.target);
    bones::Put(out+128,f.action.targetIncarnation);bones::Put(out+132,uint32_t(f.action.kind));
    bones::Put(out+136,f.action.phase);bones::Put(out+140,f.action.elapsedMs);
    return MetaBytes+n;
}
inline bool Decode(const uint8_t* in,size_t n,Frame& out) noexcept {
    out={};if(!in||n<MetaBytes||n>MaxBytes||bones::Get(in)!=0x3150434E||bones::Get(in+4)!=1||
       bones::Get(in+144)||bones::Get(in+148))return false;
    Frame f;auto& b=f.binding;
    b.session=avatar::Get64(in+8);b.load=avatar::Get64(in+16);b.object=avatar::Get64(in+24);
    b.incarnation=bones::Get(in+32);f.hostTick=avatar::Get64(in+40);memcpy(b.manifest.data(),in+48,32);
    b.templateKey=avatar::Get64(in+80);b.rigKey=avatar::Get64(in+88);
    for(unsigned i=0;i<3;++i)f.velocity[i]=bones::GetFloat(in+96+i*4);f.maxHealth=bones::Get(in+108);
    f.action.revision=avatar::Get64(in+112);f.action.target=avatar::Get64(in+120);
    f.action.targetIncarnation=bones::Get(in+128);f.action.kind=Activity(bones::Get(in+132));
    f.action.phase=bones::Get(in+136);f.action.elapsedMs=bones::Get(in+140);
    if(!avatar::Decode(in+MetaBytes,n-MetaBytes,f.presentation)||
       f.presentation.bones.sequence!=bones::Get(in+36)||!Valid(f))return false;
    out=f;return true;
}
// Content consistency only, not authentication. Transport authenticates sender.
inline uint32_t Checksum(const uint8_t* data,size_t n){
    return ~crc32::Update(~0u,data,n);
}
inline size_t Chunk(const Frame& f,const uint8_t* encoded,size_t total,unsigned index,uint8_t* out){
    if(!encoded||!out||!Valid(f)||total<MetaBytes+avatar::MetaBytes+bones::HeaderBytes||total>MaxBytes)return 0;
    const unsigned count=unsigned((total+ChunkBytes-1)/ChunkBytes);if(index>=count)return 0;
    const auto n=(std::min)(ChunkBytes,total-index*ChunkBytes);
    bones::Put(out,0x314B434E);bones::Put(out+4,1);avatar::Put64(out+8,f.binding.session);
    avatar::Put64(out+16,f.binding.load);avatar::Put64(out+24,f.binding.object);
    bones::Put(out+32,f.binding.incarnation);bones::Put(out+36,f.presentation.bones.sequence);
    memcpy(out+40,f.binding.manifest.data(),32);bones::Put(out+72,uint32_t(total));bones::Put(out+76,index);
    bones::Put(out+80,count);bones::Put(out+84,uint32_t(n));bones::Put(out+88,Checksum(encoded,total));
    memcpy(out+HeaderBytes,encoded+index*ChunkBytes,n);return HeaderBytes+n;
}
enum class Result {Rejected,Partial,Duplicate,Complete};
// One bounded receiver per explicitly admitted NPC. A roster/transport adapter
// must cap its actor count and authenticate host identity before invoking this.
class Receiver {
    Binding binding_;uint64_t host_=0,start_=0,completedAt_=0;
    uint32_t high_=0,seen_=0,total_=0,checksum_=0;bool pending_=false,hasFrame_=false,dead_=false;
    std::array<uint8_t,MaxBytes> bytes_{};Frame latest_;
public:
    bool Begin(uint64_t host,const Binding& binding){
        host_=0;pending_=hasFrame_=dead_=false;high_=seen_=0;completedAt_=start_=0;latest_={};
        if(!host||!binding.Valid())return false;host_=host;binding_=binding;return true;
    }
    bool Fresh(uint64_t now)const{return hasFrame_&&now>=completedAt_&&now-completedAt_<=250;}
    bool Read(uint64_t now,Frame& out)const{if(!Fresh(now))return false;out=latest_;return true;}
    Result Accept(uint64_t sender,const uint8_t* p,size_t n,uint64_t now){
        if(!host_||sender!=host_||!p||n<HeaderBytes||n>MaxPacket||bones::Get(p)!=0x314B434E||bones::Get(p+4)!=1||
           avatar::Get64(p+8)!=binding_.session||avatar::Get64(p+16)!=binding_.load||avatar::Get64(p+24)!=binding_.object||
           bones::Get(p+32)!=binding_.incarnation||memcmp(p+40,binding_.manifest.data(),32))return Result::Rejected;
        const auto seq=bones::Get(p+36),total=bones::Get(p+72),index=bones::Get(p+76),count=bones::Get(p+80),size=bones::Get(p+84);
        if(!seq||total<MetaBytes+avatar::MetaBytes+bones::HeaderBytes||total>MaxBytes||!count||count>MaxChunks||
           count!=(total+ChunkBytes-1)/ChunkBytes||index>=count||size!=(std::min)(ChunkBytes,size_t(total)-index*ChunkBytes)||n!=HeaderBytes+size)
            return Result::Rejected;
        if((hasFrame_&&now<completedAt_)||(pending_&&now<start_))return Result::Rejected;
        if(high_&&seq!=high_&&!avatar::Newer(seq,high_))return Result::Rejected;
        if(pending_&&now-start_>250){pending_=false;seen_=0;}
        if(seq==high_&&!pending_)return Result::Rejected;
        if(!pending_||seq!=high_){pending_=true;high_=seq;seen_=0;start_=now;total_=total;checksum_=bones::Get(p+88);}
        // count is already validated as ceil(total / ChunkBytes); total uniquely determines it.
        if(total!=total_||checksum_!=bones::Get(p+88)){pending_=false;return Result::Rejected;}
        auto dest=bytes_.data()+index*ChunkBytes;const auto bit=1u<<index;
        if(seen_&bit){if(memcmp(dest,p+HeaderBytes,size)){pending_=false;return Result::Rejected;}return Result::Duplicate;}
        memcpy(dest,p+HeaderBytes,size);seen_|=bit;if(seen_!=((1u<<count)-1))return Result::Partial;
        pending_=false;Frame decoded;
        if(Checksum(bytes_.data(),total)!=checksum_||!Decode(bytes_.data(),total,decoded)||!(decoded.binding==binding_)||decoded.presentation.bones.sequence!=seq||
           (dead_&&decoded.presentation.health)||
           (hasFrame_&&(decoded.hostTick<latest_.hostTick||decoded.action.revision<latest_.action.revision||
             (decoded.action.revision==latest_.action.revision&&(!decoded.action.SameTransition(latest_.action)||
                decoded.action.elapsedMs<latest_.action.elapsedMs)))))return Result::Rejected;
        latest_=decoded;hasFrame_=true;completedAt_=now;dead_|=decoded.presentation.health==0;return Result::Complete;
    }
};
}
