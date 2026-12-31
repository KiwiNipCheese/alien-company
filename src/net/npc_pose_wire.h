#pragma once
#include "net/npc_position_wire.h"
#include "net/npc_snapshot.h"
#include "net/pose_codec.h"

namespace aimp::npc_pose_wire {
// ANP2: one datagram per evaluated NPC pose (net/pose_codec.h bone stream).
// The NPC handshake admits both endpoints and both load generations. Every pose
// carries a 64-bit tag of that whole epoch (a host-only nonce is insufficient
// after a client reload) and of the build manifest, instead of repeating the
// epoch, the manifest and per-bone hashes. Object hashes index a
// collision-checked full roster; they never replace the native full-path
// binding check. The rig key names the authored rig both ends must hold.
// ANP1 (fragmented float TRS, 4-7 datagrams per pose) is retired: both ends run
// the same build (the load barrier refuses mismatched builds).
constexpr uint32_t Magic=0x32504E41;
constexpr uint8_t Version=1;
constexpr size_t HeaderBytes=72,SightBytes=28,VelocityBytes=12,ActionBytes=28,MaxPacket=1200;
// Steam's documented unreliable limit; the UDP twin link allows 1400.
static_assert(MaxPacket<=1200&&HeaderBytes+SightBytes+VelocityBytes+ActionBytes<MaxPacket);
constexpr uint64_t AndroidTemplate=2;
constexpr uint8_t FlagSight=1,FlagVelocity=2,FlagAction=4,FlagScale=8,LevelShift=4,LevelMask=0x30,ReservedMask=0xC0;
// The sender's promise for this actor's next pose, carried in 10 ms units.
constexpr uint32_t PeriodUnitMs=10,MinPeriodMs=10,MaxPeriodMs=1000,DefaultPeriodMs=50;
// Receiver windows. A missing period (local replay of a recording, legacy
// callers) is the historical 20 Hz stream: 250 ms freshness, 100 ms hold.
// One lost pose is tolerated at any period; the window never exceeds 1 s.
constexpr uint32_t FreshFloorMs=250,FreshCeilingMs=1000,HoldFloorMs=100;
constexpr uint32_t EffectivePeriodMs(uint32_t periodMs){return periodMs?(std::min)(periodMs,MaxPeriodMs):DefaultPeriodMs;}
constexpr uint32_t ReceiveWindowMs(uint32_t periodMs){
    return (std::min)(FreshCeilingMs,(std::max)(FreshFloorMs,2*EffectivePeriodMs(periodMs)+50));
}
constexpr uint32_t HoldWindowMs(uint32_t periodMs){
    const uint32_t p=EffectivePeriodMs(periodMs);return (std::max)(HoldFloorMs,2*p>50?2*p-50:0u);
}
static_assert(ReceiveWindowMs(0)==250&&ReceiveWindowMs(50)==250&&HoldWindowMs(50)==100&&ReceiveWindowMs(1000)==1000);

inline uint64_t PathKey(const entity_path::Path& path){
    if(!npc_position::ValidPath(path))return 0;
    uint64_t hash=14695981039346656037ULL;
    auto byte=[&](uint8_t value){hash=(hash^value)*1099511628211ULL;};
    byte(uint8_t(path.count));
    for(unsigned i=0;i<path.count;++i)for(unsigned j=0;j<4;++j)byte(uint8_t(path.ids[i]>>(8*j)));
    return hash?hash:1;
}
// The template key is the species (npc_kind::PoseTemplate): a Joe keeps 2, a
// human 3.., the Alien 1. Receivers require it to equal their own actor's kind.
inline npc_snapshot::Binding Binding(const npc_position::State& state,uint64_t rig,uint64_t templateKey=AndroidTemplate){
    return {state.epoch.hostNonce,state.epoch.hostGeneration,PathKey(state.path),templateKey,
        rig,state.incarnation,npc_position::Manifest};
}
// All four epoch fields and the manifest. Consistency, not authentication: the
// transport authenticates the sender.
inline uint64_t EpochTag(const npc_position::Epoch& e){
    uint8_t bytes[24+32];npc_position::PutEpoch(bytes,e);memcpy(bytes+24,npc_position::Manifest.data(),32);
    uint64_t h=14695981039346656037ULL;for(auto b:bytes)h=(h^b)*1099511628211ULL;return h?h:1;
}
struct Header {
    uint8_t flags=0;unsigned level=0;uint32_t periodMs=0;
    uint64_t templateKey=0,epochTag=0,object=0,rig=0;
    uint32_t incarnation=0,sequence=0,hostTick=0;unsigned count=0;size_t streamAt=0;
};
inline size_t BlocksBytes(uint8_t flags){
    return ((flags&FlagSight)?SightBytes:0)+((flags&FlagVelocity)?VelocityBytes:0)+((flags&FlagAction)?ActionBytes:0);
}
// Fixed header and optional block sizes only: no checksum, rig or epoch check.
inline bool Peek(const uint8_t* in,size_t n,Header& out){
    out={};namespace np=npc_position;
    if(!in||n<HeaderBytes||n>MaxPacket||np::Get(in,4)!=Magic||in[4]!=Version||(in[5]&ReservedMask)||
       !npc_kind::ValidPoseTemplate(in[6])||!in[7]||in[7]>MaxPeriodMs/PeriodUnitMs)return false;
    Header h;h.flags=in[5];h.level=(in[5]&LevelMask)>>LevelShift;h.templateKey=in[6];h.periodMs=in[7]*PeriodUnitMs;
    h.epochTag=np::Get(in+8,8);h.object=np::Get(in+16,8);h.rig=np::Get(in+24,8);
    h.incarnation=uint32_t(np::Get(in+32,4));h.sequence=uint32_t(np::Get(in+36,4));h.hostTick=uint32_t(np::Get(in+40,4));
    h.count=unsigned(np::Get(in+66,2));h.streamAt=HeaderBytes+BlocksBytes(h.flags);
    if(!h.epochTag||!h.object||!h.rig||!h.incarnation||!h.sequence||!h.count||h.count>pose_codec::MaxBones||h.streamAt>n)return false;
    out=h;return true;
}
inline uint32_t Checksum(const pose_codec::Rig& rig,const uint8_t* packet,size_t n){
    // The rig-derived widths are part of the checked content: a decoder that
    // derived different widths rejects instead of misparsing the stream.
    static constexpr uint8_t zero[4]{};
    auto crc=pose_codec::CrcUpdate(~0u,rig.bits,rig.count);
    crc=pose_codec::CrcUpdate(crc,packet,68);crc=pose_codec::CrcUpdate(crc,zero,4);
    return ~pose_codec::CrcUpdate(crc,packet+HeaderBytes,n-HeaderBytes);
}
inline bool BitsZero(float v){return pose_codec::FloatBits(v)==0;}
struct EncodeResult {size_t size=0;unsigned level=0;pose_codec::EncodeStats stats;};
// One precision level. frame must already be Valid and match epoch and rig.
inline size_t EncodeAt(const npc_position::Epoch& epoch,const npc_snapshot::Frame& frame,const pose_codec::Rig& rig,
        uint32_t units,unsigned level,bones::Trs* scratch,uint8_t* out,size_t cap,pose_codec::EncodeStats* stats){
    namespace np=npc_position;const auto& f=frame.presentation;
    const bool sight=f.sight.valid||!BitsZero(f.sight.upper.x)||!BitsZero(f.sight.upper.y)||!BitsZero(f.sight.upper.z)||
        !BitsZero(f.sight.lower.x)||!BitsZero(f.sight.lower.y)||!BitsZero(f.sight.lower.z);
    const bool velocity=!BitsZero(frame.velocity[0])||!BitsZero(frame.velocity[1])||!BitsZero(frame.velocity[2]);
    const bool action=frame.action.kind!=npc_snapshot::Activity::Unknown;
    const uint8_t flags=uint8_t((sight?FlagSight:0)|(velocity?FlagVelocity:0)|(action?FlagAction:0)|(level<<LevelShift));
    const size_t streamAt=HeaderBytes+BlocksBytes(flags);if(cap<streamAt)return 0;
    memset(out,0,streamAt);np::Put(out,Magic,4);out[4]=Version;out[5]=flags;
    out[6]=uint8_t(frame.binding.templateKey);out[7]=uint8_t(units);
    np::Put(out+8,EpochTag(epoch),8);np::Put(out+16,frame.binding.object,8);np::Put(out+24,frame.binding.rigKey,8);
    np::Put(out+32,frame.binding.incarnation,4);np::Put(out+36,f.bones.sequence,4);np::Put(out+40,uint32_t(frame.hostTick),4);
    for(unsigned j=0;j<3;++j)np::PutFloat(out+44+4*j,f.root[j]);
    np::PutFloat(out+56,f.yaw);np::Put(out+60,f.health,2);np::Put(out+62,frame.maxHealth,2);
    out[64]=uint8_t(f.mode);out[65]=uint8_t(f.posture);np::Put(out+66,rig.count,2);
    size_t at=HeaderBytes;
    if(sight){np::Put(out+at,f.sight.valid,4);
        const float points[]={f.sight.upper.x,f.sight.upper.y,f.sight.upper.z,f.sight.lower.x,f.sight.lower.y,f.sight.lower.z};
        for(unsigned i=0;i<6;++i)np::PutFloat(out+at+4+4*i,points[i]);at+=SightBytes;}
    if(velocity){for(unsigned j=0;j<3;++j)np::PutFloat(out+at+4*j,frame.velocity[j]);at+=VelocityBytes;}
    if(action){const auto& a=frame.action;np::Put(out+at,a.revision,8);np::Put(out+at+8,a.target,8);
        np::Put(out+at+16,a.targetIncarnation,4);np::Put(out+at+20,a.phase,2);out[at+22]=uint8_t(a.kind);
        np::Put(out+at+24,a.elapsedMs,4);at+=ActionBytes;}
    pose_codec::BitWriter w(out+at,cap-at);bool scale=false;
    if(!pose_codec::EncodeBones(rig,f.bones.model,level,w,scratch,scale,stats))return 0;
    if(scale)out[5]|=FlagScale;
    const size_t size=at+w.Bytes();if(size>MaxPacket)return 0;
    np::Put(out+68,Checksum(rig,out,size),4);return size;
}
// frame.binding must describe this epoch (session/load) and this rig, and the
// frame's bone hashes must be the rig's. periodMs is the sender's promise for
// this actor's next pose. Lowers precision (at most Levels-1 bits per
// rotation component) only when a pose would not fit one 1200-byte datagram.
inline size_t Encode(const npc_position::Epoch& epoch,const npc_snapshot::Frame& frame,const pose_codec::Rig& rig,
        uint32_t periodMs,bones::Trs* scratch,uint8_t* out,size_t cap,EncodeResult* result=nullptr){
    if(result)*result={};
    if(!out||!scratch||!epoch.Valid()||!npc_snapshot::Valid(frame)||
       frame.binding.session!=epoch.hostNonce||frame.binding.load!=epoch.hostGeneration||
       !npc_kind::ValidPoseTemplate(frame.binding.templateKey)||frame.binding.manifest!=npc_position::Manifest||
       frame.hostTick>UINT32_MAX||!rig.key||frame.binding.rigKey!=rig.key||frame.presentation.bones.count!=rig.count||
       memcmp(frame.presentation.bones.hash,rig.hashes,rig.count*4))return 0;
    const uint32_t units=(std::min)((std::max)((EffectivePeriodMs(periodMs)+PeriodUnitMs-1)/PeriodUnitMs,1u),MaxPeriodMs/PeriodUnitMs);
    const size_t limit=(std::min)(cap,MaxPacket);
    for(unsigned level=0;level<pose_codec::Levels;++level){
        pose_codec::EncodeStats stats;
        const auto n=EncodeAt(epoch,frame,rig,units,level,scratch,out,limit,result?&stats:nullptr);
        if(n){if(result){result->size=n;result->level=level;result->stats=stats;}return n;}
    }
    return 0;
}
// Decodes into out (bones written in place). The rig must be the receiver's
// own for h.rig; epoch the receiver's admitted epoch for the sender.
inline bool Decode(const npc_position::Epoch& epoch,const pose_codec::Rig& rig,const uint8_t* in,size_t n,
        npc_snapshot::Frame& out,Header& header){
    namespace np=npc_position;out={};Header h;
    if(!Peek(in,n,h)||!epoch.Valid()||h.epochTag!=EpochTag(epoch)||!rig.key||h.rig!=rig.key||h.count!=rig.count||
       np::Get(in+68,4)!=Checksum(rig,in,n))return false;
    auto& f=out;f.binding={epoch.hostNonce,epoch.hostGeneration,h.object,h.templateKey,h.rig,h.incarnation,np::Manifest};
    f.hostTick=h.hostTick;auto& p=f.presentation;
    for(unsigned j=0;j<3;++j)p.root[j]=np::GetFloat(in+44+4*j);
    p.yaw=np::GetFloat(in+56);p.health=uint32_t(np::Get(in+60,2));f.maxHealth=uint32_t(np::Get(in+62,2));
    p.mode=in[64];p.posture=in[65];p.bones.sequence=h.sequence;p.bones.count=rig.count;
    memcpy(p.bones.hash,rig.hashes,rig.count*4);
    size_t at=HeaderBytes;
    if(h.flags&FlagSight){p.sight.valid=uint32_t(np::Get(in+at,4));float v[6];
        for(unsigned i=0;i<6;++i)v[i]=np::GetFloat(in+at+4+4*i);
        p.sight.upper={v[0],v[1],v[2]};p.sight.lower={v[3],v[4],v[5]};at+=SightBytes;}
    if(h.flags&FlagVelocity){for(unsigned j=0;j<3;++j)f.velocity[j]=np::GetFloat(in+at+4*j);at+=VelocityBytes;}
    if(h.flags&FlagAction){auto& a=f.action;a.revision=np::Get(in+at,8);a.target=np::Get(in+at+8,8);
        a.targetIncarnation=uint32_t(np::Get(in+at+16,4));a.phase=uint32_t(np::Get(in+at+20,2));
        a.kind=npc_snapshot::Activity(in[at+22]);a.elapsedMs=uint32_t(np::Get(in+at+24,4));
        if(in[at+23]||a.kind==npc_snapshot::Activity::Unknown){out={};return false;}at+=ActionBytes;}
    pose_codec::BitReader r(in+at,n-at);
    if(!pose_codec::DecodeBones(rig,h.level,(h.flags&FlagScale)!=0,r,p.bones.model)||!r.Exhausted()||!npc_snapshot::Valid(f)){out={};return false;}
    header=h;return true;
}
enum class Result {Rejected,Complete};
// One bounded receiver per explicitly admitted NPC: the ordering, lifetime and
// death rules of npc_snapshot::Receiver's completion, for whole datagrams. A
// roster/transport adapter must cap its actor count and authenticate host
// identity before invoking this.
class Receiver {
    npc_snapshot::Binding binding_;uint64_t host_=0,completedAt_=0;
    uint32_t high_=0,periodMs_=0;bool hasFrame_=false,dead_=false;npc_snapshot::Frame latest_;
public:
    bool Begin(uint64_t host,const npc_snapshot::Binding& binding){
        host_=0;hasFrame_=dead_=false;high_=periodMs_=0;completedAt_=0;latest_={};
        if(!host||!binding.Valid())return false;host_=host;binding_=binding;return true;
    }
    const npc_snapshot::Binding& Bound()const{return binding_;}
    uint32_t PeriodMs()const{return periodMs_;}
    bool Fresh(uint64_t now)const{return hasFrame_&&now>=completedAt_&&now-completedAt_<=ReceiveWindowMs(periodMs_);}
    bool Read(uint64_t now,npc_snapshot::Frame& out)const{if(!Fresh(now))return false;out=latest_;return true;}
    Result Accept(uint64_t sender,const npc_snapshot::Frame& f,uint32_t periodMs,uint64_t now){
        const auto seq=f.presentation.bones.sequence;
        if(!host_||sender!=host_||!npc_snapshot::Valid(f)||!(f.binding==binding_)||(hasFrame_&&now<completedAt_))return Result::Rejected;
        // Only a strictly newer snapshot is useful; a consumed sequence can
        // never refresh freshness.
        if(high_&&(seq==high_||!avatar::Newer(seq,high_)))return Result::Rejected;
        if((dead_&&f.presentation.health)||
           (hasFrame_&&(f.hostTick<latest_.hostTick||f.action.revision<latest_.action.revision||
             (f.action.revision==latest_.action.revision&&(!f.action.SameTransition(latest_.action)||
                f.action.elapsedMs<latest_.action.elapsedMs)))))return Result::Rejected;
        latest_=f;hasFrame_=true;completedAt_=now;high_=seq;periodMs_=periodMs;dead_|=f.presentation.health==0;
        return Result::Complete;
    }
};
}
