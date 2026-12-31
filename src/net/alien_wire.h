#pragma once
#include "net/npc_position_wire.h"
#include "net/npc_snapshot.h"
#include "net/npc_pose_wire.h"
#include "net/npc_paired_wire.h"
#include "net/alien_traversal_wire.h"
#include "net/alien_drive.h"
#include "net/alien_relocation.h"
#include "net/alien_activity.h"
#include "game/authored_alien_policy.h"

namespace aimp::alien_wire {
// One explicit authored species contract. The envelope always pins both native
// generations, committed load sequence and the host's lifecycle incarnation.
constexpr uint32_t Magic=0x314E4C41;
constexpr size_t HeaderBytes=112,MaxBytes=1200;
constexpr uint8_t Version=5;
static_assert(HeaderBytes+npc_snapshot::MaxPacket<=MaxBytes);
enum class Kind:uint8_t {Lifecycle=1,LifecycleApplied=2,Motion=3,Pose=4,
    Health=5,HealthApplied=6,Pair=7,PairApplied=8,Abort=9,Ready=10,MotionApplied=11,
    Traversal=12,TraversalApplied=13,TraversalHeartbeat=14,Drive=15,Relocation=16,RelocationApplied=17};
struct Packet {
    Kind kind=Kind::Ready;npc_position::Epoch epoch;
    uint32_t loadSequence=0,incarnation=0,sourceMs=0,sourceMode=0;
    uint64_t revision=0,rig=0,relocationRevision=0;bool present=false;
    // Exact completed native command cursor observed with this raw motion.
    // Paired zero means unavailable, never an inferred birth anchor.
    uint32_t driveSequence=0,driveSegment=0;
    alien_activity::Sample activity;
    const uint8_t* payload=nullptr;size_t size=0;
};
inline bool Path(const entity_path::Path& path){return npc_position::SamePath(path,authored_alien::Candidate().path);}
inline bool Valid(const Packet& p){
    if(!p.epoch.Valid()||!p.loadSequence||uint8_t(p.kind)<1||uint8_t(p.kind)>17||
       p.size>MaxBytes-HeaderBytes||alien_activity::DescriptorBytes(p.activity)>MaxBytes-HeaderBytes-p.size||
       (p.size&&!p.payload)||(p.kind!=Kind::Pose&&p.rig)||
       ((p.kind!=Kind::Motion&&p.kind!=Kind::MotionApplied)&&p.sourceMode)||
       ((p.kind!=Kind::Motion&&p.kind!=Kind::MotionApplied)&&!alien_activity::Empty(p.activity))||
       (bool(p.driveSequence)!=bool(p.driveSegment))||
       ((p.kind!=Kind::Motion&&p.kind!=Kind::MotionApplied)&&(p.driveSequence||p.driveSegment))||
       ((p.kind!=Kind::Motion&&p.kind!=Kind::Drive&&p.kind!=Kind::Pose)&&p.relocationRevision))return false;
    if(p.kind==Kind::Ready)return !p.incarnation&&!p.revision&&!p.present&&!p.size;
    if(!p.revision)return false;
    if(p.present&&!p.incarnation)return false;
    switch(p.kind){
    case Kind::Lifecycle:case Kind::LifecycleApplied:case Kind::Abort:return !p.size;
    case Kind::Motion:case Kind::MotionApplied:case Kind::Health:case Kind::HealthApplied:{
        npc_position::State state;
        return p.present&&npc_position::Decode(false,p.payload,p.size,state)&&Path(state.path)&&
            state.epoch==p.epoch&&state.incarnation==p.incarnation&&
            ((p.kind!=Kind::Motion&&p.kind!=Kind::MotionApplied)||
             (alien_activity::Valid(p.activity)&&p.activity.sourceMs==state.sampleTimeMs));
    }
    case Kind::Pose:
        return p.present&&p.rig&&p.size>=npc_snapshot::HeaderBytes&&p.size<=npc_snapshot::MaxPacket&&
            bones::Get(p.payload)==0x314B434E&&bones::Get(p.payload+4)==1&&
            avatar::Get64(p.payload+8)==p.epoch.hostNonce&&avatar::Get64(p.payload+16)==p.epoch.hostGeneration&&
            avatar::Get64(p.payload+24)==npc_pose_wire::PathKey(authored_alien::Candidate().path)&&
            bones::Get(p.payload+32)==p.incarnation&&
            !memcmp(p.payload+40,npc_position::Manifest.data(),32);
    case Kind::Pair:case Kind::PairApplied:{
        npc_paired::Packet pair;
        return p.present&&npc_paired::Decode(p.payload,p.size,pair)&&pair.epoch==p.epoch&&
            Path(pair.event.path)&&pair.event.incarnation==p.incarnation&&
            pair.kind==(p.kind==Kind::Pair?npc_paired::Kind::State:npc_paired::Kind::Applied);
    }
    case Kind::Traversal:case Kind::TraversalApplied:case Kind::TraversalHeartbeat:{
        alien_traversal::Event event;
        return p.present&&alien_traversal::Decode(p.payload,p.size,event)&&
            (p.kind!=Kind::TraversalHeartbeat||event.phase==alien_traversal::Phase::Running);
    }
    case Kind::Drive:{alien_drive::Sample sample;return p.present&&alien_drive::Decode(p.payload,p.size,sample);}
    case Kind::Relocation:case Kind::RelocationApplied:{alien_relocation::Event event;return p.present&&alien_relocation::Decode(p.payload,p.size,event);}
    default:return false;
    }
}
inline size_t Encode(const Packet& p,uint8_t* out,size_t capacity){
    if(!out||!Valid(p))return 0;const auto header=HeaderBytes+alien_activity::DescriptorBytes(p.activity);
    if(capacity<header+p.size)return 0;
    memset(out,0,HeaderBytes);npc_position::Put(out,Magic,4);out[4]=Version;out[5]=uint8_t(p.kind);out[6]=p.present?1:0;
    npc_position::PutEpoch(out+8,p.epoch);npc_position::Put(out+32,p.loadSequence,4);
    npc_position::Put(out+36,p.incarnation,4);npc_position::Put(out+40,p.revision,8);
    npc_position::Put(out+48,p.size,4);npc_position::Put(out+52,p.sourceMs,4);npc_position::Put(out+56,p.rig,8);
    npc_position::Put(out+64,p.sourceMode,4);
    npc_position::Put(out+68,p.relocationRevision,8);
    alien_activity::Encode(p.activity,out+76);
    npc_position::Put(out+104,p.driveSequence,4);npc_position::Put(out+108,p.driveSegment,4);
    if(header!=HeaderBytes)alien_activity::EncodeDescriptor(p.activity,out+HeaderBytes);
    if(p.size)memcpy(out+header,p.payload,p.size);return header+p.size;
}
inline bool Decode(const uint8_t* data,size_t size,Packet& out){
    out={};if(!data||size<HeaderBytes||size>MaxBytes||npc_position::Get(data,4)!=Magic||
       data[4]!=Version||data[6]>1||data[7])return false;
    Packet p;p.kind=Kind(data[5]);p.present=data[6]!=0;p.epoch=npc_position::GetEpoch(data+8);
    p.loadSequence=uint32_t(npc_position::Get(data+32,4));p.incarnation=uint32_t(npc_position::Get(data+36,4));
    p.revision=npc_position::Get(data+40,8);p.sourceMs=uint32_t(npc_position::Get(data+52,4));p.rig=npc_position::Get(data+56,8);
    p.sourceMode=uint32_t(npc_position::Get(data+64,4));
    p.relocationRevision=npc_position::Get(data+68,8);
    p.driveSequence=uint32_t(npc_position::Get(data+104,4));p.driveSegment=uint32_t(npc_position::Get(data+108,4));
    if(!alien_activity::Decode(data+76,p.activity))return false;
    size_t extension=0;if(!alien_activity::DecodeDescriptor(data+HeaderBytes,size-HeaderBytes,p.activity,extension))return false;
    p.size=size-HeaderBytes-extension;if(npc_position::Get(data+48,4)!=p.size)return false;
    p.payload=p.size?data+HeaderBytes+extension:nullptr;
    if(!Valid(p))return false;out=p;return true;
}
}
